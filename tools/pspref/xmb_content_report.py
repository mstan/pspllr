# SPDX-License-Identifier: MIT
"""Validate bounded content observations without promoting desktop/FPS claims."""
import math


def distribution(values):
    if not values:return None
    ordered=sorted(values)
    return dict(count=len(values),minimum=ordered[0],maximum=ordered[-1],
                **{name:ordered[max(0,math.ceil(len(ordered)*p)-1)]
                   for name,p in [('p50',.50),('p95',.95),('p99',.99)]})


def summarize(report, *, resume_ns, exit_ns, warmup_us=8000000):
    if (report.get('schema')!='psprecomp.xmb-content-observations.v1' or
        report.get('capacity')!=4096 or report.get('overflow')!=0):
        raise ValueError('Incomplete or unsupported bounded content report')
    rows=report.get('rows')
    if not isinstance(rows,list) or not 100<=len(rows)<=4096:
        raise ValueError('Missing bounded content observations')
    for key in ('loopNs','housekeepingNs','loopCalls'):
        value=report.get(key)
        if type(value) not in (float,int) or not math.isfinite(value) or value<0 or value!=int(value):
            raise ValueError('Invalid run-loop timing or count')
    if report['loopCalls']<1 or report['loopNs']+report['housekeepingNs']>exit_ns-resume_ns:
        raise ValueError('Run-loop phase accounting exceeds causal process interval')
    previous=None
    for row in rows:
        for key in ('hostNs','guestUs','observeNs','clockHz','buttons','vblanks','flips','changedPixels'):
            value=row.get(key)
            if type(value) not in (float,int) or not math.isfinite(value) or value!=int(value):
                raise ValueError('Nonintegral content observation: '+key)
            if key!='changedPixels' and value<0:raise ValueError('Negative content observation: '+key)
        if row['clockHz']!=222000000 or not -2<=row['changedPixels']<=480*272:
            raise ValueError('Clock or changed-pixel range differs')
        if not resume_ns<=row['hostNs']<=row['hostNs']+row['observeNs']<=exit_ns:
            raise ValueError('Content observation outside causal process interval')
        fingerprint=row.get('rgbFingerprintFNV1a64')
        if (not isinstance(fingerprint,str) or len(fingerprint)!=16 or
            any(c not in '0123456789abcdef' for c in fingerprint)):
            raise ValueError('Malformed diagnostic RGB fingerprint')
        if previous:
            if (row['hostNs']<=previous['hostNs'] or row['guestUs']<=previous['guestUs'] or
                row['vblanks']<previous['vblanks'] or row['flips']<previous['flips']):
                raise ValueError('Content observation order regressed')
            # Exact comparator results and noncryptographic fingerprints must
            # agree for repeated RGB. A gap requires a new baseline.
            if previous['changedPixels']==-2 and row['changedPixels']>=0:
                raise ValueError('Missing image reused a stale comparison baseline')
            if row['changedPixels']==-1 and previous['changedPixels']!=-2:
                raise ValueError('Comparison baseline reset without a readback gap')
            if row['changedPixels']==0 and fingerprint!=previous['rgbFingerprintFNV1a64']:
                raise ValueError('Repeated image fingerprint differs')
        elif row['changedPixels'] not in (-2,-1):raise ValueError('First image lacks baseline marker')
        previous=row
    steady=[r for r in rows if r['guestUs']>=warmup_us]
    if len(steady)<100 or steady[-1]['guestUs']-steady[0]['guestUs']<10000000:
        raise ValueError('Insufficient post-warmup content coverage')
    if any(r['changedPixels']<0 for r in steady):raise ValueError('Post-warmup content readback gap')
    changed=[r for r in steady if r['changedPixels']>0]
    wall=(steady[-1]['hostNs']-steady[0]['hostNs'])/1e9
    guest=(steady[-1]['guestUs']-steady[0]['guestUs'])/1e6
    diffs=lambda field,scale:[(b[field]-a[field])/scale for a,b in zip(changed,changed[1:])]
    return dict(kind='Unpaced headless RGB-change throughput; not desktop presents, semantic input latency or hardware cadence',
        warmup_guest_us=warmup_us,rows=len(rows),post_warmup_rows=len(steady),
        post_warmup_changed_images=len(changed),post_warmup_repeated_images=len(steady)-len(changed),
        unavailable_before_warmup=sum(r['changedPixels']==-2 for r in rows if r['guestUs']<warmup_us),
        post_warmup_host_seconds=wall,post_warmup_guest_seconds=guest,
        guest_seconds_per_host_second=guest/wall,
        # The first selected image has no preceding interval in this window.
        changed_image_intervals_per_host_second=max(0,len(changed)-1)/wall,
        changed_image_host_intervals_ms=distribution(diffs('hostNs',1e6)),
        changed_image_guest_intervals_ms=distribution(diffs('guestUs',1e3)),
        observation_cost_ms=distribution([r['observeNs']/1e6 for r in rows]),
        observation_total_seconds=sum(r['observeNs'] for r in rows)/1e9,
        run_loop_wall_seconds=report['loopNs']/1e9,
        run_loop_phase_scope='After first render boundary, excluding initial debugger wait/startup; includes guest CPU, software GE and waits, not exclusive CPU attribution',
        frame_housekeeping_wall_seconds=report['housekeepingNs']/1e9,
        desktop_performance_audio_latency_lle_or_original_hardware_qualified=False)
