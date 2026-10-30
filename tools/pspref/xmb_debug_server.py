#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bounded localhost newline-JSON access to an identified XMB debugger.

The PSXRecomp request/response convention is reused, not its runtime. This
transport does not qualify CPU, HLE, graphics or performance. Running-PC reads
are approximate; coherent architectural observations still require their
documented CPU boundary. No guest memory/register writes or implicit pauses.
"""
from __future__ import annotations

import argparse
from collections import deque
from concurrent.futures import Future, TimeoutError as FutureTimeout
import json
import os
from pathlib import Path
import queue
import socket
import socketserver
import sys
import threading
import time

from xmb_foundation import checked, pin, write

BUTTONS = ('up','down','left','right','cross','circle','triangle','square',
           'start','select','ltrigger','rtrigger')
MAX_REQUEST = 65536
MAX_RESPONSE = 4 * 1024 * 1024
WHEEL_SHA = 'af248a825037ef591efbf6ed20cc5faa03d3b47b9e5a2230a529eeee1c1fc3ef'


class DebuggerError(ValueError):
    """An acknowledged rejection is not a broken transport connection."""


def integer(value, minimum, maximum, name):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ValueError(f'{name} must be an integer in {minimum}..{maximum}')
    return value


class Ring:
    def __init__(self, capacity):
        self.rows = deque(maxlen=capacity)
        self.sequence = 0
        self.lock = threading.Lock()

    def add(self, **data):
        with self.lock:
            self.sequence += 1
            self.rows.append(dict(seq=self.sequence, host_monotonic_ns=time.perf_counter_ns(), **data))

    def read(self, count=64, after=0):
        integer(count, 1, 256, 'count'); integer(after, 0, 2**63-1, 'after')
        with self.lock:
            oldest = self.rows[0]['seq'] if self.rows else self.sequence + 1
            rows = [r for r in self.rows if r['seq'] > after]
            return {'rows': rows[:count] if after else rows[-count:],
                    'oldest_seq': oldest, 'newest_seq': self.sequence,
                    'evicted': max(0, oldest-1), 'gap': bool(after and after < oldest-1)}


class WebSocketBackend:
    """One worker owns this connection. Every round trip has a deadline."""
    def __init__(self, port, pid, vsh, websocket_module, events):
        self.port, self.pid, self.vsh = port, pid, vsh
        self.module, self.events = websocket_module, events
        self.ws = None
        self.ticket = 0
        self.identity = None

    def close(self):
        ws, self.ws = self.ws, None
        self.identity = None
        if ws is not None:
            try: ws.close(timeout=0.1)
            except Exception: pass

    def raw(self, event, params):
        self.ticket += 1
        ticket = self.ticket
        self.ws.send(json.dumps(dict(params, event=event, ticket=ticket), allow_nan=False))
        deadline = time.perf_counter() + 1.0
        for _ in range(256):
            remaining = deadline - time.perf_counter()
            if remaining <= 0: raise TimeoutError('Debugger response deadline')
            self.ws.settimeout(remaining)
            raw = self.ws.recv()
            if not raw or len(raw) > MAX_RESPONSE: raise ValueError('Invalid debugger response size')
            value = json.loads(raw)
            if value.get('ticket') == ticket and value.get('event') != 'deferred':
                if value.get('event') == 'error':
                    raise DebuggerError(value.get('message', 'Debugger rejected request'))
                if value.get('event') != event: raise ValueError('Debugger response event differs')
                return {k:v for k,v in value.items() if k not in ('event','ticket')}
            # Retain bounded state changes, never binary/image replies or a log stream.
            if value.get('event') in ('input.buttons','cpu.stepping','cpu.resume'):
                self.events.add(kind='backend_event', value=value)
        raise ValueError('Debugger event budget exceeded')

    def request(self, event, **params):
        try:
            if self.ws is None:
                self.ws = self.module.create_connection(
                    f'ws://127.0.0.1:{self.port}/debugger',
                    subprotocols=['debugger.ppsspp.org'], timeout=1.0,
                    http_no_proxy=['127.0.0.1','localhost'])
                identity = self.raw('version', {'name':'PSPRecomp XMB TCP','version':'1'})
                actual = os.path.normcase(os.path.normpath(identity.get('path') or ''))
                expected = os.path.normcase(os.path.normpath(str(self.vsh)))
                if identity.get('pid') != self.pid or actual != expected:
                    raise ValueError('Debugger PID or owned VSH path differs; refusing attachment')
                self.identity = identity
                # Reconnect must clear any outstanding override before accepting input.
                self.raw('input.buttons.send', {'buttons':dict.fromkeys(BUTTONS, False)})
                self.events.add(kind='backend_connected', pid=self.pid)
            return self.raw(event, params)
        except DebuggerError:
            raise
        except Exception:
            self.close()
            raise


class Bridge:
    def __init__(self, backend, identity, sample_interval=0.5):
        self.backend, self.identity = backend, identity
        self.history, self.events = Ring(4096), Ring(2048)
        self.services = Ring(2048)
        self.service_state = dict(enabled=False,native_cursor=0,native_newest=0,native_evicted=0,
                                  native_gap_events=0,native_dropped=0,last_poll_host_ns=None,error=None,
                                  filter_epoch=0,exclusions=[],calls_in_filter_epoch=0)
        self.jobs = queue.PriorityQueue(maxsize=32)
        self.counter = 0
        self.lock = threading.RLock()
        self.input_lock = threading.RLock()
        self.stop = threading.Event()
        self.latest = None
        self.last_error = None
        self.lease = None
        self.input_fault = None
        self.sample_interval = sample_interval
        self.workers = []

    def start(self):
        for target in (self.worker, self.sample, self.expire):
            thread = threading.Thread(target=target, daemon=True)
            self.workers.append(thread); thread.start()

    def call(self, event, priority=2, **params):
        if self.stop.is_set(): raise ValueError('Debugger server is stopping')
        future = Future()
        with self.lock:
            self.counter += 1
            item = (priority, self.counter, time.perf_counter()+3.5, future, event, params)
        try: self.jobs.put_nowait(item)
        except queue.Full: raise ValueError('Debugger request queue is full') from None
        try: return future.result(timeout=4.0)
        except FutureTimeout:
            if future.done(): raise  # Preserve an upstream TimeoutError's actual domain.
            future.cancel()
            raise TimeoutError('Debugger queue deadline') from None

    def worker(self):
        while not self.stop.is_set():
            try: _, _, deadline, future, event, params = self.jobs.get(timeout=0.1)
            except queue.Empty: continue
            try:
                if not future.set_running_or_notify_cancel(): continue
                if time.perf_counter() > deadline: raise TimeoutError('Queued debugger request expired')
                value = self.backend.request(event, **params)
                if not future.cancelled(): future.set_result(value)
            except Exception as exc:
                with self.lock: self.last_error = {'message':str(exc), 'host_monotonic_ns':time.perf_counter_ns()}
                self.events.add(kind='backend_error', request=event, error=str(exc))
                if not future.cancelled(): future.set_exception(exc)
            finally: self.jobs.task_done()

    def sample(self):
        while not self.stop.is_set():
            try:
                status = self.call('cpu.status', priority=4)
                row = {'status':status, 'pc_accuracy':'coherent only when stepping; approximate while running'}
                if self.identity.get('live_debug'):
                    try:
                        frames=self.call('native.xmb.live.read',priority=4,count=1,after=0)
                        row['render_boundary']=frames['rows'][-1] if frames['rows'] else None
                        row['render_history_enabled']=frames['enabled']
                    except Exception as exc:row['render_boundary_error']=str(exc)
                with self.lock:
                    self.latest = dict(row, host_monotonic_ns=time.perf_counter_ns())
                self.history.add(**row)
                if self.identity.get('service_history') and self.service_state['enabled']:
                    self.collect_services()
            except Exception: pass  # Failure is retained by the worker; health stays available.
            self.stop.wait(self.sample_interval)

    def health(self):
        with self.lock:
            latest = self.latest
            lease = self.lease
            return {'identity':self.identity, 'latest':latest, 'last_backend_error':self.last_error,
                    'sample_age_ms':None if latest is None else (time.perf_counter_ns()-latest['host_monotonic_ns'])/1e6,
                    'pending_requests':self.jobs.qsize(), 'input_lease':dict(lease) if lease else None,
                    'input_fault':self.input_fault,
                    'upstream_connected':self.backend.ws is not None,
                    'upstream_verified':getattr(self.backend,'identity',None) is not None,
                    'instruction_profiler_started_by_server':False,
                    'service_history':dict(self.service_state),
                    'performance_or_lle_qualified':False}

    def collect_services(self):
        """Bounded cursor drain, retaining explicit gaps and context after loss."""
        try:
            for _ in range(4):
                with self.lock:after=self.service_state['native_cursor']
                result=self.call('native.xmb.services.read',priority=4,count=256,after=after)
                rows=result['rows']
                if not isinstance(rows,list) or len(rows)>256:raise ValueError('Invalid bounded service reply')
                newest=integer(result['newestSeq'],0,2**32-1,'native newest')
                cursor=after
                for row in rows:
                    seq=integer(row['seq'],cursor+1,newest,'native service sequence')
                    if row.get('phase') not in ('dispatch_entry','dispatch_exit'):
                        raise ValueError('Invalid service phase')
                    if not isinstance(row.get('name'),str) or len(row['name'])>63:
                        raise ValueError('Invalid bounded service name')
                    if not isinstance(row.get('entryArgs'),list) or len(row['entryArgs'])!=8:
                        raise ValueError('Invalid bounded service arguments')
                    cursor=seq
                # Validate the complete batch before retaining any row or
                # advancing its cursor; a rejected reply cannot duplicate rows.
                for row in rows:self.services.add(service=row)
                with self.lock:
                    self.service_state.update(native_cursor=cursor,native_newest=newest,
                        native_evicted=result['evicted'],native_dropped=result['dropped'],
                        last_poll_host_ns=time.perf_counter_ns(),error=None)
                    # A higher-priority configuration acknowledgement may land
                    # before the sampler consumes an earlier native reply.
                    if result['filterEpoch']>=self.service_state['filter_epoch']:
                        self.service_state.update(filter_epoch=result['filterEpoch'],exclusions=result['exclusions'],
                                                  calls_in_filter_epoch=result['callsInFilterEpoch'])
                    if result['gap']:self.service_state['native_gap_events']+=1
                if result['gap']:self.events.add(kind='native_service_gap',after=after,oldest=result['oldestSeq'])
                if not rows or cursor>=newest:break
        except Exception as exc:
            with self.lock:self.service_state['error']=str(exc)

    def service_history(self,count=64,after=0):
        result=self.services.read(count,after)
        with self.lock:result['sampling']=dict(self.service_state)
        result['kind']='retained HLE host dispatch boundaries; not guest completion/qualified ABI returns'
        return result

    def set_input(self, owner, buttons, duration):
        if not isinstance(buttons, list) or len(buttons) > len(BUTTONS) or any(b not in BUTTONS for b in buttons):
            raise ValueError('buttons must be a list of supported button names')
        integer(duration, 20, 2000, 'duration_ms')
        with self.input_lock:
            if self.stop.is_set(): raise ValueError('Debugger server is stopping')
            if self.input_fault: raise ValueError('Uncertain guest-frame press; start a fresh isolated core')
            if self.lease and self.lease['owner'] != owner: raise ValueError('Input belongs to another client')
            if self.lease and self.lease.get('release_pending'): raise ValueError('Previous input release is pending')
            self.lease = {'owner':owner, 'buttons':sorted(set(buttons)),
                          'expires_monotonic':time.perf_counter()+duration/1000, 'release_pending':True}
            self.call('input.buttons.send', priority=1, buttons={b:b in buttons for b in BUTTONS})
            self.lease['release_pending'] = False
            self.lease['expires_monotonic'] = time.perf_counter()+duration/1000
            self.events.add(kind='input_set', owner=owner, buttons=self.lease['buttons'], duration_ms=duration)
            return {'accepted':True, 'duration_ms':duration, 'release':'expiry, disconnect or clear_input; acknowledged separately'}

    def press_input(self, owner, button, frames):
        if button not in BUTTONS:raise ValueError('button must be a supported button name')
        integer(frames,1,4,'frames')
        with self.input_lock:
            if self.stop.is_set():raise ValueError('Debugger server is stopping')
            if self.input_fault:raise ValueError('Uncertain guest-frame press; start a fresh isolated core')
            if self.lease:raise ValueError('Clear the current input lease before a guest-frame press')
            status=self.call('cpu.status',priority=1)
            if status.get('stepping') or status.get('paused') or not status.get('clockHz'):
                raise ValueError('Resume a running core before a guest-frame press')
            self.lease={'owner':owner,'buttons':[button],'expires_monotonic':time.perf_counter()+2,
                        'release_pending':True,'basis':'guest vblank samples'}
            try:
                # The adopted controller counts samples and acknowledges only
                # after release. Host polling cannot preserve this duration
                # when an unpaced core is faster than real time.
                result=self.call('input.buttons.press',priority=1,button=button,duration=frames)
            except Exception as exc:
                # Raw release is retried normally. Do not let another lease
                # overlap an uncertain, still scheduled timed-press completion.
                self.input_fault={'kind':'uncertain_guest_press','error':str(exc)}
                self.events.add(kind='input_fault',error=str(exc))
                raise
            self.events.add(kind='guest_press_completed',owner=owner,button=button,frames=frames)
            self.lease=None
            return {'released':True,'frames':frames,'basis':'guest vblank samples','backend':result}

    def release(self, owner=None):
        with self.input_lock:
            if self.lease is None: return {'released':True}
            if owner is not None and self.lease['owner'] != owner: return {'released':False, 'other_client':True}
            self.lease['release_pending'] = True
            self.call('input.buttons.send', priority=0, buttons=dict.fromkeys(BUTTONS, False))
            self.events.add(kind='input_released', owner=self.lease['owner'])
            self.lease = None
            return {'released':True}

    def expire(self):
        while not self.stop.wait(0.02):
            with self.input_lock:
                due = self.lease and (self.lease['release_pending'] or time.perf_counter() >= self.lease['expires_monotonic'])
            if due:
                try: self.release()
                except Exception: self.stop.wait(0.1)

    def close(self):
        with self.input_lock:
            try: self.release()
            except Exception as exc: self.events.add(kind='shutdown_release_pending', error=str(exc))
            self.stop.set()
        for thread in self.workers: thread.join(timeout=4.5)
        self.backend.close()

    def command(self, owner, request):
        if not isinstance(request, dict): raise ValueError('Expected JSON object')
        ident = request.get('id')
        if (type(ident) is not int and type(ident) is not str) or (isinstance(ident,str) and len(ident)>64):
            raise ValueError('id must be an integer or string of at most 64 characters')
        cmd = request.get('cmd')
        if cmd=='server.stop': return {'stopping':True, 'emulator_shutdown_requested':False}
        if cmd in ('ping','status','build'): return self.health() if cmd != 'build' else self.identity
        if cmd=='frame':
            health=self.health()
            return {'render_boundary':health['latest'].get('render_boundary') if health['latest'] else None,
                    'sample_age_ms':health['sample_age_ms'],'source':'retained boundary; not current CPU or distinct-content proof'}
        if cmd in ('history','events'):
            return (self.history if cmd=='history' else self.events).read(request.get('count',64),request.get('after',0))
        if cmd=='live_frames':
            return self.call('native.xmb.live.read',count=integer(request.get('count',64),1,256,'count'),
                             after=integer(request.get('after',0),0,2**32-1,'after'))
        if cmd=='live_config':
            value=request.get('enabled')
            if type(value) is not bool:raise ValueError('enabled must be boolean')
            return self.call('native.xmb.live.configure',enabled=value)
        if cmd=='services':return self.service_history(request.get('count',64),request.get('after',0))
        if cmd=='services_config':
            if not self.identity.get('service_history'):raise ValueError('Build has no service-history capability')
            value=request.get('enabled')
            if type(value) is not bool:raise ValueError('enabled must be boolean')
            excluded=request.get('exclude_nids',[])
            if not isinstance(excluded,list) or len(excluded)>32:
                raise ValueError('exclude_nids must contain at most 32 integer NIDs')
            for nid in excluded:integer(nid,0,2**32-1,'excluded NID')
            if len(set(excluded))!=len(excluded):raise ValueError('Duplicate excluded NID')
            result=self.call('native.xmb.services.configure',enabled=value,exclude=','.join(f'{n:08x}' for n in excluded))
            if result.get('enabled') is not value or result.get('excludedNids')!=excluded:
                raise ValueError('Service configuration was not acknowledged')
            with self.lock:
                if self.service_state['filter_epoch']!=result['filterEpoch']:
                    self.service_state.update(exclusions=[dict(nid=n,omittedCalls=0) for n in excluded],calls_in_filter_epoch=0)
                self.service_state.update(enabled=value,filter_epoch=result['filterEpoch'])
            return result
        if cmd=='set_input': return self.set_input(owner,request.get('buttons'),request.get('duration_ms',150))
        if cmd=='press_input': return self.press_input(owner,request.get('button'),request.get('frames',2))
        if cmd=='clear_input': return self.release(owner)
        methods = {'get_registers':'cpu.getAllRegs','threads':'hle.thread.list',
                   'modules':'hle.module.list','gpu_stats':'gpu.stats.get',
                   'native_profile':'native.xmb.profile.read'}
        if cmd in methods: return self.call(methods[cmd])
        if cmd=='screenshot':
            if not self.identity.get('live_debug'):return self.call('gpu.buffer.screenshot',type='uri',alpha=False)
            capture=self.call('native.xmb.live.capture')
            deadline=time.perf_counter()+3.0
            while time.perf_counter()<deadline:
                result=self.call('native.xmb.live.capture.read',captureId=capture['captureId'])
                if result.get('captureId')!=capture['captureId']:raise ValueError('Framebuffer capture identity differs')
                if result['done']:
                    if result.get('error'):raise ValueError(result['error'])
                    return result
                time.sleep(0.02)
            raise TimeoutError('Running framebuffer capture deadline')
        if cmd=='read_ram':
            addr=integer(request.get('addr'),0x08000000,0x09ffffff,'addr')
            size=integer(request.get('len'),1,65536,'len')
            if addr+size>0x0a000000: raise ValueError('Read extends beyond main RAM')
            return self.call('memory.read',address=addr,size=size)
        raise ValueError('Unsupported command')


class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        bridge = self.server.bridge
        owner = self.server.next_owner()
        buffer = bytearray()
        line_start = None
        last_data = time.perf_counter()
        self.request.settimeout(0.2)
        try:
            while not self.server.stopping.is_set():
                now = time.perf_counter()
                if now-last_data > 15 or (line_start is not None and now-line_start > 2): return
                if b'\n' not in buffer:
                    try: data = self.request.recv(4096)
                    except socket.timeout: continue
                    if not data: return
                    if line_start is None: line_start = now
                    last_data = now; buffer.extend(data)
                    if len(buffer) > MAX_REQUEST: raise ValueError('Request exceeds byte limit')
                    if b'\n' not in buffer: continue
                line, _, rest = buffer.partition(b'\n')
                buffer = bytearray(rest); line_start = time.perf_counter() if buffer else None
                ident = None
                try:
                    def invalid_constant(value): raise ValueError('Non-finite JSON number')
                    request = json.loads(line,parse_constant=invalid_constant)
                    if isinstance(request,dict):
                        candidate=request.get('id')
                        if type(candidate) is int or (type(candidate) is str and len(candidate)<=64): ident=candidate
                    value = bridge.command(owner, request)
                    response = dict(value,id=ident,ok=True)
                except Exception as exc:
                    response = {'id':ident,'ok':False,'error':str(exc)}
                encoded = (json.dumps(response,allow_nan=False,separators=(',',':'))+'\n').encode('utf-8')
                if len(encoded)>MAX_RESPONSE: encoded=json.dumps({'id':ident,'ok':False,'error':'Response exceeds byte limit'}).encode()+b'\n'
                self.request.settimeout(1.0)
                self.request.sendall(encoded)
                self.request.settimeout(0.2)
                if response['ok'] and request.get('cmd')=='server.stop':
                    threading.Thread(target=self.server.shutdown,daemon=True).start()
                    return
        except (OSError,ValueError) as exc:
            bridge.events.add(kind='client_closed', error=str(exc))
        finally:
            try: bridge.release(owner)
            except Exception: pass  # Lease stays marked pending; expiry worker retries.


class Server(socketserver.ThreadingMixIn, socketserver.TCPServer):
    daemon_threads = True
    block_on_close = False
    allow_reuse_address = False

    def __init__(self, port, bridge):
        self.bridge = bridge
        self.slots = threading.BoundedSemaphore(8)
        self.owner_lock = threading.Lock()
        self.owners = 0
        self.stopping = threading.Event()
        super().__init__(('127.0.0.1',port),Handler)

    def next_owner(self):
        with self.owner_lock:
            self.owners += 1
            return self.owners

    def process_request(self, request, address):
        if not self.slots.acquire(blocking=False):
            request.settimeout(0.1)
            try: request.sendall(b'{"id":null,"ok":false,"error":"Client limit"}\n')
            except OSError: pass
            self.shutdown_request(request)
            return
        try: super().process_request(request,address)
        except Exception:
            self.slots.release(); raise

    def process_request_thread(self, request, address):
        try: super().process_request_thread(request,address)
        finally: self.slots.release()

    def handle_error(self, request, address):
        self.bridge.events.add(kind='handler_error')


def run(args):
    from xmb_build import validate_build
    if args.output.exists(): raise ValueError('Use fresh server output')
    build = validate_build(args.build_receipt,json.loads(args.build_receipt.read_bytes())['frontend'])
    if build['kind'] not in ('xmb-aot','xmb-live') or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Expected a non-fault static XMB build')
    wheel=checked(args.websocket_wheel,WHEEL_SHA);sys.path.insert(0,str(wheel))
    import websocket
    overlay=json.loads(Path(build['overlay']['path']).read_bytes())
    selection=overlay
    if overlay['schema']=='pspllr.xmb-owned-overlay.v1':
        # Build validation has regenerated the owned composition and its pinned
        # base. The compiled-site inventory belongs to that unchanged CPU base.
        base=overlay['base_overlay']
        selection=json.loads(checked(Path(base['path']),base['sha256']).read_bytes())
    identity={'build':pin(args.build_receipt),'executable':build['executable'],
              'native_selected':not overlay['reference'],'compiled_instruction_sites':selection['summary']['compiled_instructions'],
              'expected_pid':args.expected_pid,'expected_vsh':str(args.expected_vsh.resolve(strict=True)),
              'live_debug':build['kind']=='xmb-live',
              'service_history':overlay.get('service_history',False),
              'live_native_instruction_counts':'not collected; instruction profiler remains disabled'}
    args.output.mkdir(parents=True)
    events=Ring(2048)
    backend=WebSocketBackend(args.upstream_port,args.expected_pid,args.expected_vsh.resolve(strict=True),websocket,events)
    bridge=Bridge(backend,identity)
    # The same bounded ring receives transport and upstream input-state events.
    bridge.events=events
    server=Server(args.port,bridge)
    ready={'schema':'psprecomp.xmb-tcp-debug.v1','status':'listening','host':'127.0.0.1',
           'port':server.server_address[1],'pid':os.getpid(),'identity':identity,'producer':pin(Path(__file__)),
           'websocket_wheel':pin(wheel),'max_clients':8,'max_request_bytes':MAX_REQUEST,
           'max_response_bytes':MAX_RESPONSE,'history_capacity':4096,'events_capacity':2048,'services_capacity':2048,
           'host_clock':'Python perf_counter_ns; compare native steady_clock timestamps only after causal bracket validation',
           'emulator_launched_by_server':False,'performance_or_lle_qualified':False}
    write(args.output/'ready.json',ready)
    print(json.dumps({'status':'listening','port':ready['port']}),flush=True)
    bridge.start()
    timer=None
    if args.wall_limit:
        timer=threading.Timer(args.wall_limit,server.shutdown);timer.daemon=True;timer.start()
    try: server.serve_forever(poll_interval=0.1)
    except KeyboardInterrupt: pass
    finally:
        server.stopping.set();server.server_close();bridge.close()
        if timer: timer.cancel()
        write(args.output/'receipt.json',dict(ready,status='closed',final=bridge.health(),
              history=bridge.history.read(256),events=bridge.events.read(256),services=bridge.service_history(256)))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build-receipt','websocket-wheel','expected-vsh','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--expected-pid',type=int,required=True)
    p.add_argument('--upstream-port',type=int,required=True)
    p.add_argument('--port',type=int,default=4390)
    p.add_argument('--wall-limit',type=int,choices=range(5,3601))
    args=p.parse_args()
    for name in ('port','upstream_port'):integer(getattr(args,name),0 if name=='port' else 1,65535,name)
    integer(args.expected_pid,1,2**32-1,'expected_pid')
    run(args)


if __name__=='__main__':main()
