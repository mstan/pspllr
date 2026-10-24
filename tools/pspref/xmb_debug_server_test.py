#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Adversarial transport/lifetime checks; these are not emulator/LLE evidence."""
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest

from xmb_debug_client import Client
from xmb_debug_server import Bridge, Ring, Server, WebSocketBackend


def until(predicate, timeout=2):
    deadline=time.monotonic()+timeout
    while not predicate():
        if time.monotonic()>deadline:raise AssertionError('Condition did not become true')
        time.sleep(0.01)


class Backend:
    def __init__(self):
        self.ws=object();self.buttons={};self.sent=[];self.stall=None
        self.entered=threading.Event();self.fail_release=False
        self.fail_press=False
        self.paused=False
        self.service_rows=[];self.service_enabled=False;self.fail_services=False

    def request(self,event,**params):
        self.sent.append((event,params))
        if event==self.stall:
            self.entered.set();time.sleep(0.35)
        if event=='cpu.status':return {'us':time.monotonic_ns()//1000,'stepping':self.paused,'paused':False,'clockHz':222000000}
        if event=='input.buttons.send':
            if self.fail_release and not any(params['buttons'].values()):raise TimeoutError('Injected release failure')
            self.buttons=dict(params['buttons']);return {}
        if event=='input.buttons.press':
            if self.fail_press:raise TimeoutError('Injected uncertain guest-frame press')
            self.buttons={params['button']:False};return {}
        if event=='gpu.stats.get':return {'fps':{'actual':1}}
        if event=='native.xmb.live.read':return {'enabled':True,'rows':[{'seq':1,'gpr':[0]*32,'transport_test_only':True}]}
        if event=='native.xmb.services.configure':
            self.service_enabled=params['enabled']
            return {'enabled':self.service_enabled,'filterEpoch':1,
                    'excludedNids':[int(n,16) for n in params.get('exclude','').split(',') if n]}
        if event=='native.xmb.services.read':
            if self.fail_services:raise TimeoutError('Injected service observation loss')
            after=params['after'];oldest=self.service_rows[0]['seq'] if self.service_rows else 1
            newest=self.service_rows[-1]['seq'] if self.service_rows else 0
            return {'rows':[r for r in self.service_rows if r['seq']>after][:params['count']],
                'enabled':self.service_enabled,'oldestSeq':oldest,'newestSeq':newest,
                'filterEpoch':1,'exclusions':[],'callsInFilterEpoch':len(self.service_rows)//2,
                'evicted':oldest-1,'gap':after+1<oldest,'dropped':0}
        raise ValueError('Injected unavailable observation')

    def close(self):self.ws=None


class RunningServer(unittest.TestCase):
    def setUp(self):
        self.backend=Backend();self.bridge=Bridge(self.backend,{'transport_test_only':True},sample_interval=0.05)
        self.bridge.start();self.server=Server(0,self.bridge)
        self.thread=threading.Thread(target=self.server.serve_forever,kwargs={'poll_interval':0.01},daemon=True)
        self.thread.start();self.port=self.server.server_address[1]

    def tearDown(self):
        self.backend.fail_release=False
        self.server.stopping.set();self.server.shutdown();self.server.server_close();self.bridge.close()
        self.thread.join(timeout=2)


class Transport(RunningServer):
    @staticmethod
    def service(seq):
        return {'seq':seq,'callId':1,'phase':'dispatch_entry' if seq%2 else 'dispatch_exit',
                'name':'authored_transport_only','entryArgs':[0]*8}

    def test_service_history_requires_capability_and_explicit_enable(self):
        with Client(self.port) as c:
            with self.assertRaisesRegex(ValueError,'no service-history capability'):
                c.call('services_config',enabled=True)
            self.bridge.identity['service_history']=True
            time.sleep(.1)
            self.assertFalse(any(e=='native.xmb.services.read' for e,_ in self.backend.sent))
            for value in (1,'true',None):
                with self.assertRaisesRegex(ValueError,'enabled must be boolean'):
                    c.call('services_config',enabled=value)
            self.assertTrue(c.call('services_config',enabled=True)['enabled'])
            until(lambda:any(e=='native.xmb.services.read' for e,_ in self.backend.sent))

    def test_services_remain_cached_after_observation_loss(self):
        self.bridge.identity['service_history']=True
        self.backend.service_rows=[self.service(i) for i in (1,2)]
        with Client(self.port) as c:
            c.call('services_config',enabled=True)
            until(lambda:self.bridge.services.sequence==2)
            self.backend.fail_services=True
            until(lambda:self.bridge.service_state['error'] is not None)
            rows=c.call('services')['rows']
            self.assertEqual([x['service']['seq'] for x in rows],[1,2])
            self.assertIn('not guest completion',c.call('services')['kind'])
            self.assertTrue(c.call('ping')['ok'])

    def test_service_native_gap_and_cache_eviction_are_explicit(self):
        self.backend.service_rows=[self.service(i) for i in range(100,2200)]
        for _ in range(3):self.bridge.collect_services()
        with Client(self.port) as c:
            data=c.call('services',after=1,count=256)
            self.assertTrue(data['gap']);self.assertEqual(data['evicted'],52)
            self.assertEqual(data['sampling']['native_gap_events'],1)
            self.assertEqual(data['sampling']['native_cursor'],2199)
            self.assertEqual(len(data['rows']),256)

    def test_service_drain_is_bounded_to_four_pages(self):
        self.backend.service_rows=[self.service(i) for i in range(1,1200)]
        self.bridge.collect_services()
        self.assertEqual(self.bridge.service_state['native_cursor'],1024)
        self.assertEqual(sum(e=='native.xmb.services.read' for e,_ in self.backend.sent),4)

    def test_malformed_service_batch_is_transactionally_rejected(self):
        self.backend.service_rows=[self.service(1),self.service(1)]
        self.bridge.collect_services()
        self.assertIsNotNone(self.bridge.service_state['error'])
        self.assertEqual(self.bridge.services.sequence,0)
        self.assertEqual(self.bridge.service_state['native_cursor'],0)

    def test_service_request_bounds(self):
        with Client(self.port) as c:
            for count in (0,257,True):
                with self.assertRaises(ValueError):c.call('services',count=count)
            for after in (-1,True,2**63):
                with self.assertRaises(ValueError):c.call('services',after=after)

    def test_service_filter_bounds_and_acknowledgement(self):
        self.bridge.identity['service_history']=True
        with Client(self.port) as c:
            for excluded in ([True],[-1],[2**32],[1,1],list(range(33)),'00000001'):
                with self.assertRaises(ValueError):c.call('services_config',enabled=True,exclude_nids=excluded)
            r=c.call('services_config',enabled=True,exclude_nids=[1,0xffffffff])
            self.assertEqual(r['excludedNids'],[1,0xffffffff])
            self.assertIn(('native.xmb.services.configure',{'enabled':True,'exclude':'00000001,ffffffff'}),self.backend.sent)

    def test_older_sample_does_not_roll_back_acknowledged_filter_epoch(self):
        self.bridge.service_state.update(filter_epoch=2,exclusions=[{'nid':42,'omittedCalls':0}])
        self.backend.service_rows=[self.service(1),self.service(2)]
        self.bridge.collect_services()
        self.assertEqual(self.bridge.service_state['native_cursor'],2)
        self.assertEqual(self.bridge.service_state['filter_epoch'],2)
        self.assertEqual(self.bridge.service_state['exclusions'],[{'nid':42,'omittedCalls':0}])

    def test_guest_frame_press_rejects_paused_core_before_injection(self):
        self.backend.paused=True
        with Client(self.port) as c:
            with self.assertRaisesRegex(ValueError,'Resume a running core'):
                c.call('press_input',button='left',frames=2)
            self.assertIsNone(c.call('ping')['input_fault'])
            self.assertFalse(any(event=='input.buttons.press' for event,_ in self.backend.sent))

    def test_guest_frame_press_uses_backend_completion(self):
        with Client(self.port) as c:
            r=c.call('press_input',button='left',frames=2)
            self.assertTrue(r['released']);self.assertEqual(r['frames'],2)
            self.assertIn(('input.buttons.press',{'button':'left','duration':2}),self.backend.sent)
            self.assertIsNone(c.call('status')['input_lease'])

    def test_guest_frame_press_rejects_invalid_or_overlapping_input(self):
        with Client(self.port) as c:
            for frames in (0,5,True,1.5):
                with self.assertRaises(ValueError):c.call('press_input',button='left',frames=frames)
            with self.assertRaises(ValueError):c.call('press_input',button='invalid')
            c.call('set_input',buttons=['right'],duration_ms=2000)
            with self.assertRaisesRegex(ValueError,'Clear the current input lease'):
                c.call('press_input',button='left')
            self.assertTrue(self.backend.buttons['right'])

    def test_uncertain_guest_press_quarantines_input_after_raw_release(self):
        self.backend.fail_press=True
        with Client(self.port) as c:
            with self.assertRaisesRegex(ValueError,'uncertain guest-frame press'):
                c.call('press_input',button='left')
            until(lambda:self.bridge.lease is None)
            self.assertEqual(c.call('ping')['input_fault']['kind'],'uncertain_guest_press')
            with self.assertRaisesRegex(ValueError,'fresh isolated core'):
                c.call('set_input',buttons=['right'])
            with self.assertRaisesRegex(ValueError,'fresh isolated core'):
                c.call('press_input',button='right')

    def test_history_is_recorded_without_client(self):
        until(lambda:self.bridge.history.sequence>=2)
        with Client(self.port) as c:
            r=c.call('history');self.assertGreaterEqual(len(r['rows']),2)

    def test_expiring_input(self):
        with Client(self.port) as c:
            c.call('set_input',buttons=['left'],duration_ms=40)
            self.assertTrue(self.backend.buttons['left'])
            until(lambda:not self.backend.buttons.get('left'))
            self.assertIsNone(c.call('status')['input_lease'])

    def test_disconnect_releases_input(self):
        with Client(self.port) as c:c.call('set_input',buttons=['cross'],duration_ms=2000)
        until(lambda:self.bridge.lease is None and not self.backend.buttons.get('cross'))
        self.assertTrue(any(r['kind']=='input_released' for r in self.bridge.events.read()['rows']))

    def test_input_owned_by_one_client(self):
        with Client(self.port) as a,Client(self.port) as b:
            a.call('set_input',buttons=['up'],duration_ms=2000)
            with self.assertRaisesRegex(ValueError,'another client'):b.call('set_input',buttons=['down'])
            self.assertFalse(b.call('clear_input')['released'])
            self.assertTrue(self.backend.buttons['up'])

    def test_failed_release_is_not_reported_as_success(self):
        with Client(self.port) as c:
            c.call('set_input',buttons=['right'],duration_ms=2000)
            self.backend.fail_release=True
            with self.assertRaisesRegex(ValueError,'release failure'):c.call('clear_input')
            self.assertTrue(c.call('status')['input_lease']['release_pending'])
            self.backend.fail_release=False
            until(lambda:self.bridge.lease is None)

    def test_health_during_blocked_query(self):
        self.backend.stall='gpu.stats.get'
        def query():
            with Client(self.port) as c:c.call('gpu_stats')
        t=threading.Thread(target=query);t.start();self.assertTrue(self.backend.entered.wait(1))
        started=time.monotonic()
        with Client(self.port) as c:c.call('ping')
        self.assertLess(time.monotonic()-started,0.2);t.join()

    def test_health_during_blocked_input(self):
        self.backend.stall='input.buttons.send'
        def press():
            with Client(self.port) as c:c.call('set_input',buttons=['left'])
        t=threading.Thread(target=press);t.start();self.assertTrue(self.backend.entered.wait(1))
        started=time.monotonic()
        with Client(self.port) as c:c.call('ping')
        self.assertLess(time.monotonic()-started,0.2);t.join()

    def test_malformed_request_does_not_poison_connection(self):
        with socket.create_connection(('127.0.0.1',self.port),timeout=2) as s:
            stream=s.makefile('rb');s.sendall(b'bad\n{"id":5,"cmd":"ping"}\n')
            self.assertFalse(json.loads(stream.readline())['ok'])
            self.assertEqual(json.loads(stream.readline())['id'],5);stream.close()

    def test_nonfinite_and_invalid_id_rejected(self):
        with socket.create_connection(('127.0.0.1',self.port),timeout=2) as s:
            stream=s.makefile('rb')
            for raw in (b'{"id":NaN,"cmd":"ping"}\n',b'{"id":true,"cmd":"ping"}\n',b'[]\n'):
                s.sendall(raw);self.assertFalse(json.loads(stream.readline())['ok'])
            stream.close()

    def test_client_limit(self):
        clients=[Client(self.port) for _ in range(8)]
        try:
            for c in clients:c.call('ping')
            with socket.create_connection(('127.0.0.1',self.port),timeout=2) as ninth:
                self.assertIn(b'Client limit',ninth.recv(512))
        finally:
            for c in clients:c.close()

    def test_oversize_client_cannot_block_health(self):
        with socket.create_connection(('127.0.0.1',self.port),timeout=2) as s:
            try:s.sendall(b'x'*70000)
            except OSError:pass
        with Client(self.port) as c:self.assertTrue(c.call('ping')['ok'])

    def test_partial_line_has_absolute_deadline(self):
        with socket.create_connection(('127.0.0.1',self.port),timeout=3) as s:
            s.sendall(b'{');started=time.monotonic()
            self.assertEqual(s.recv(1),b'');self.assertLess(time.monotonic()-started,2.8)

    def test_memory_bounds_and_no_write_command(self):
        with Client(self.port) as c:
            for cmd,params in [('read_ram',{'addr':0x09ffffff,'len':2}),('read_ram',{'addr':True,'len':1}),
                               ('write_ram',{'addr':0x08800000,'val':0})]:
                with self.assertRaises(ValueError):c.call(cmd,**params)
        self.assertFalse(any('memory.' in e for e,_ in self.backend.sent))

    def test_invalid_input_does_not_inject(self):
        with Client(self.port) as c:
            for buttons,duration in [(['disc'],100),(['cross'],2001),('up',100),(['up'],True)]:
                with self.assertRaises(ValueError):c.call('set_input',buttons=buttons,duration_ms=duration)
        self.assertFalse(any(e=='input.buttons.send' for e,_ in self.backend.sent))


class WebSocketIdentity(unittest.TestCase):
    def backend(self,pid=7,path='owned/vshmain.prx'):
        class WS:
            def __init__(self):self.last={};self.sent=[]
            def send(self,raw):self.last=json.loads(raw);self.sent.append(self.last)
            def recv(self):
                r={'event':self.last['event'],'ticket':self.last['ticket']}
                if r['event']=='version':r.update(pid=pid,path=path)
                return json.dumps(r)
            def settimeout(self,_):pass
            def close(self,**_):pass
        ws=WS();module=types.SimpleNamespace(create_connection=lambda *a,**kw:ws)
        return WebSocketBackend(1,7,Path('owned/vshmain.prx'),module,Ring(10)),ws

    def test_wrong_pid_never_controls_input(self):
        b,ws=self.backend(pid=8)
        with self.assertRaisesRegex(ValueError,'PID'):b.request('cpu.status')
        self.assertEqual([r['event'] for r in ws.sent],['version'])

    def test_wrong_vsh_never_controls_input(self):
        b,ws=self.backend(path='other/vshmain.prx')
        with self.assertRaisesRegex(ValueError,'VSH'):b.request('cpu.status')
        self.assertEqual([r['event'] for r in ws.sent],['version'])

    def test_reconnect_clears_input_after_identity(self):
        b,ws=self.backend();b.request('cpu.status')
        self.assertEqual([r['event'] for r in ws.sent],['version','input.buttons.send','cpu.status'])
        self.assertFalse(any(ws.sent[1]['buttons'].values()))

    def test_ring_eviction_reports_gap(self):
        ring=Ring(3)
        for n in range(8):ring.add(value=n)
        r=ring.read(after=2)
        self.assertTrue(r['gap']);self.assertEqual(r['evicted'],5)
        self.assertEqual([row['value'] for row in r['rows']],[5,6,7])


class LiveCapture(RunningServer):
    def test_cached_frame_is_available_during_backend_stall(self):
        self.bridge.identity['live_debug']=True
        until(lambda:self.bridge.latest and self.bridge.latest.get('render_boundary'))
        self.backend.stall='gpu.stats.get'
        def query():
            with Client(self.port) as c:c.call('gpu_stats')
        t=threading.Thread(target=query);t.start();self.assertTrue(self.backend.entered.wait(1))
        started=time.perf_counter()
        with Client(self.port) as c:r=c.call('frame')
        self.assertEqual(len(r['render_boundary']['gpr']),32)
        self.assertLess(time.perf_counter()-started,0.2);t.join()

    def test_pending_live_capture_completes_without_pause(self):
        self.bridge.identity['live_debug']=True
        original=self.backend.request;reads=[]
        def request(event,**params):
            if event=='native.xmb.live.capture':return {'captureId':7}
            if event=='native.xmb.live.capture.read':
                reads.append(params)
                return {'captureId':7,'done':len(reads)>1,'uri':'data:image/png;base64,test','error':''}
            return original(event,**params)
        self.backend.request=request
        with Client(self.port) as c:self.assertTrue(c.call('screenshot')['done'])
        self.assertEqual(len(reads),2)
        self.assertFalse(any(e=='cpu.stepping' for e,_ in self.backend.sent))

    def test_mismatched_capture_identity_rejected(self):
        self.bridge.identity['live_debug']=True
        original=self.backend.request
        def request(event,**params):
            if event=='native.xmb.live.capture':return {'captureId':7}
            if event=='native.xmb.live.capture.read':return {'captureId':8,'done':True}
            return original(event,**params)
        self.backend.request=request
        with Client(self.port) as c:
            with self.assertRaisesRegex(ValueError,'identity differs'):c.call('screenshot')

    def test_request_file_cli_avoids_shell_json_quoting(self):
        with tempfile.TemporaryDirectory(prefix='psprecomp-tcp-test-') as directory:
            path=Path(directory)/'request.json'
            path.write_text(json.dumps({'cmd':'set_input','buttons':['left'],'duration_ms':25}),encoding='utf-8')
            result=subprocess.run([sys.executable,'-X','utf8','-B',str(Path(__file__).with_name('xmb_debug_client.py')),
                '--port',str(self.port),'--request-file',str(path)],capture_output=True,
                creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0),timeout=8)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertTrue(json.loads(result.stdout)['accepted'])
            self.assertFalse(self.backend.buttons.get('left'))


if __name__=='__main__':unittest.main(verbosity=2)
