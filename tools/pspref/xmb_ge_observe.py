# SPDX-License-Identifier: MIT
"""Observe reached XMB GE costs and caller ordering without a desktop window."""
import base64
from collections import Counter
from pathlib import Path
import shutil

from xmb_foundation import SHOTS, pin, write

KINDS = {1:'serviceEnter', 2:'serviceExit', 3:'syncScheduled', 4:'interruptScheduled',
         5:'guestWait', 6:'resumeAttempt', 7:'resumeResult', 8:'syncDispatched',
         9:'interruptDispatched', 10:'callbackEntered'}
COSTS = {'queue', 'runQueue', 'softwareFlush', 'softwareWait', 'softwareTiles',
         'softwareSplit', 'hardwareFlush', 'depthWait'}


def validate_ge(p, enabled):
    if p['enabled'] is not enabled or p['droppedEvents']:
        raise ValueError('Wrong observation selection or truncated GE events')
    if len(p['costs']) != len(COSTS) or {c['name'] for c in p['costs']} != COSTS:
        raise ValueError('Incomplete or duplicated GE cost domains')
    for c in p['costs']:
        if any(not isinstance(c[k], int) or c[k] < 0 for k in ['calls', 'inclusiveHostNs', 'activeScopes']):
            raise ValueError('Invalid GE cost accounting')
    if len(p['events']) > 262144:
        raise ValueError('GE event capacity exceeded')
    for row in p['events']:
        if (len(row) != 10 or row[0] not in KINDS or not isinstance(row[1], int) or row[1] < 0 or
                any(not isinstance(v,int) or not 0 <= v <= 0xffffffff for v in row[2:])):
            raise ValueError('Invalid GE event representation')
    if not enabled and (p['events'] or any(c['calls'] or c['inclusiveHostNs'] or c['activeScopes'] for c in p['costs'])):
        raise ValueError('Disabled GE observation recorded work')
    if 'commandState' not in p or len(p['commandState']) != 256:
        raise ValueError('Missing actual GPU command state')


def observe_ge(record, request, stopped, args):
    record.update(schema='psprecomp.xmb-ge-observation.v1', graphics=args.graphics,
        ge_counters_enabled=not args.ge_control, snapshots=[], route=args.route,
        guest_state_writes=False, graphics_backend_substitution=True,
        observation_readbacks_may_flush_host_render_work=True,
        whole_system_or_lle_or_performance_or_product_qualified=False)
    for name in ['xmb_ge_overlay.py', 'xmb_ge_observe.py', 'xmb_build.py']:
        shutil.copyfile(Path(__file__).with_name(name), args.output/name)
    record['ge_producers'] = [pin(args.output/n) for n in ['xmb_ge_overlay.py','xmb_ge_observe.py','xmb_build.py']]
    if not request('cpu.status')['stepping']: raise ValueError('Expected initial paused CPU')
    if not args.ge_control:
        request('native.xmb.ge.start')
        try: request('native.xmb.ge.start')
        except RuntimeError as exc:
            if 'already started' not in str(exc): raise
            record['second_start_rejected'] = True
        else: raise ValueError('Repeated GE start was accepted')
    previous = []
    for us in [6000000,10000000,14000000,18000000,22000000,23000000]:
        request('cpu.runUntilTime',us=us); status=stopped()
        if status['us'] < us: raise ValueError('Early XMB observation')
        ge = request('native.xmb.ge.read')
        validate_ge(ge, not args.ge_control)
        events = ge.pop('events')
        if events[:len(previous)] != previous: raise ValueError('GE event prefix changed')
        previous = events
        snapshot = {'status':status, 'registers':request('cpu.getAllRegs'),
                    'threads':request('hle.thread.list'), 'ge':ge, 'event_count':len(events)}
        snapshot['event_counts'] = dict(Counter(KINDS[r[0]] for r in events))
        # Read ordinary guest VRAM before the debugger requests a host framebuffer.
        # Hardware framebuffer storage may legitimately be host-owned: unequal raw
        # VRAM is reported, never automatically accepted as an ownership contract.
        vram = base64.b64decode(request('memory.read',address=0x04000000,size=0x200000)['base64'],validate=True)
        if len(vram) != 0x200000: raise ValueError('Incomplete guest VRAM read')
        path = args.output/('vram-'+str(us)+'.raw'); path.write_bytes(vram)
        snapshot['guest_vram_before_readback'] = pin(path)
        image = request('native.xmb.ge.framebuffer',alpha=True)
        prefix = 'data:image/png;base64,'
        if not image['uri'].startswith(prefix): raise ValueError('Expected actual framebuffer PNG')
        data = base64.b64decode(image['uri'][len(prefix):],validate=True)
        path = args.output/('framebuffer-'+str(us)+'.png'); path.write_bytes(data)
        snapshot['framebuffer'] = dict(file=pin(path),width=image['width'],height=image['height'])
        record['snapshots'].append(snapshot)
    path = args.output/'ge-events.json'
    write(path, {'schema':'psprecomp.xmb-ge-events.v1', 'kinds':KINDS, 'events':previous})
    record['event_trace'] = pin(path)
    record['images'] = [pin(args.output/n) for n in SHOTS.values() if (args.output/n).is_file()]
    if len(record['images']) != 5: raise ValueError('Incomplete actual XMB route images')
    record['observed_through_us'] = record['snapshots'][-1]['status']['us']
