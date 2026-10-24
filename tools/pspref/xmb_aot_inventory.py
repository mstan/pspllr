#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Account for remaining actual interpreted instruction work without new runs."""
import argparse
import base64
from collections import Counter
import json
from pathlib import Path
import re
import struct

from xmb_aot import HEADER,donor,extended_expression
from xmb_build import validate_build
from xmb_foundation import checked,pin,write
from xmb_route_profile import delta,validate_profile


def run(profile):
    record=json.loads(profile.read_bytes())
    if record.get('status')!='captured' or record.get('schema')!='psprecomp.xmb-route-profile.v1':raise ValueError('Require captured profile')
    build=validate_build(checked(Path(record['build']['path']),record['build']['sha256']))
    overlay=json.loads(checked(Path(build['overlay']['path']),build['overlay']['sha256']).read_bytes())
    if overlay.get('reference') or overlay.get('scope')!='whole':raise ValueError('Require native whole-route build')
    header=Path(record['build']['path']).parent/'sources'/HEADER
    pcs={int(v) for v in re.findall(r'case (\d+)u:',header.read_text(encoding='utf-8'))}
    if len(pcs)!=overlay['summary']['compiled_instructions']:raise ValueError('Compiled inventory differs')
    discovery=json.loads(checked(Path(overlay['discovery']['path']),overlay['discovery']['sha256']).read_bytes())
    module=overlay['summary']['module']
    raw=next(base64.b64decode(m['base64'],validate=True) for m in discovery['messages']
        if m.get('event')=='memory.read' and len(m.get('base64',''))>1000000)
    if len(raw)!=module['size']:raise ValueError('Incomplete original code capture')
    decoder,emitter,_=donor(Path(overlay['compiler_donor']))
    modules=record['snapshots'][-1]['modules']['modules']
    captures={module['name']:(module,raw)}
    if overlay.get('module_capture'):
        c=overlay['module_capture'];capture=json.loads(checked(Path(c['path']),c['sha256']).read_bytes())
        for item in capture['module_captures']:
            captures[item['module']['name']]=(item['module'],checked(Path(item['file']['path']),item['file']['sha256']).read_bytes())
    output={}
    for label,p in [('whole',record['profiles'][-1]),('navigation',delta(record['profiles'][-1],record['profiles'][2]))]:
        counts=Counter();remaining=[]
        for pc,n in p['pcs']:
            if pc in pcs:continue
            owner=next((m for m in modules if m['address']<=pc<m['address']+m['size']),None)
            captured=captures.get(owner['name']) if owner else None;op=None
            if captured and not captured[0]['isActive']:
                category='unloaded_before_capture:'+owner['name']
            elif captured:
                source,data=captured;offset=pc-source['address']
                i=decoder.decode(struct.unpack_from('<I',data,offset)[0],pc);op=i.op
                try:
                    if not i.has_delay_slot:extended_expression(i,emitter)
                    category='captured_supported_uncompiled:'+owner['name']
                except (ValueError,KeyError,emitter.Untranslatable):category='captured_'+op+':'+owner['name']
            else:category='uncaptured:'+(owner['name'] if owner else 'unmapped')
            counts[category]+=n;remaining.append({'pc':pc,'instructions':n,'family':category,'op':op})
        actual_native=record['profiles'][-1]['nativeInstructions']
        if label=='navigation':actual_native-=record['profiles'][2]['nativeInstructions']
        potential=sum(n for pc,n in p['pcs'] if pc in pcs)
        guard_fallback=potential-actual_native
        if guard_fallback<0:raise ValueError('Impossible native count')
        # Guard attempts can repeat after a partly executed group. Attribute
        # actual interpreted retirements, never the number of attempted guards.
        counts['compiled_guard_fallback']+=guard_fallback
        interpreted=p['outsideRam']+sum(counts.values())
        output[label]={'all_instructions':p['instructions'],'interpreted_instructions':interpreted,
            'native_fraction':1-interpreted/p['instructions'],'outside_ram':p['outsideRam'],
            'families':dict(counts.most_common()),'leading_remaining_pcs':sorted(remaining,key=lambda v:(-v['instructions'],v['pc']))[:40]}
    validate_profile(record['profiles'][-1],True)
    p=record['profiles'][-1]
    if p['instructions']-p['nativeInstructions']!=output['whole']['interpreted_instructions']:
        raise ValueError('Residual partition does not reconcile with actual native count')
    return {'schema':'psprecomp.xmb-aot-residual.v1','status':'accounted','profile':pin(profile),
        'inventory':output,'compiled_instructions':len(pcs),'product_or_performance_qualified':False}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--profile',type=Path,required=True);p.add_argument('--output',type=Path,required=True);args=p.parse_args()
    if args.output.exists():raise ValueError('Preserve inventory')
    result=run(args.profile);result['producer']=pin(Path(__file__));write(args.output,result)
    print(json.dumps({label:{k:v for k,v in value.items() if k!='leading_remaining_pcs'} for label,value in result['inventory'].items()}));return 0


if __name__=='__main__':raise SystemExit(main())
