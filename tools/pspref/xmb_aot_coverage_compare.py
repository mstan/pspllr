#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare an original and native XMB route, including every main-RAM page."""
import argparse
import json
from pathlib import Path
import re

from xmb_aot import HEADER
from xmb_build import validate_build
from xmb_foundation import checked,pin,write
from xmb_route_profile import delta,validate_profile


def state(value):
    result={k:v for k,v in value.items() if k not in ('event','ticket')}
    pages=result['ramPages'];size=result['ramBytes']
    if size!=0x2000000 or len(pages)!=size//4096 or any(not re.fullmatch('[0-9a-f]{64}',p) for p in pages):
        raise ValueError('Incomplete 32 MiB main-RAM observation')
    for key in ['fcr31','fpcond','lo','hi','nextPC']:
        if type(result[key]) is not int or not 0<=result[key]<=0xffffffff:raise ValueError('Invalid CPU control')
    for key,length in [('vfpuControl',16),('cop0',32),('cop0Control',32)]:
        if len(result[key])!=length or any(type(v) is not int or not 0<=v<=0xffffffff for v in result[key]):
            raise ValueError('Incomplete CPU control bank')
    return result


def registers(value):
    return [(c['id'],c['registerNames'],c['uintValues']) for c in value['categories']]


def compare(a,b,threshold=0.99):
    builds=[];overlays=[]
    for record in [a,b]:
        if (record.get('schema')!='psprecomp.xmb-route-profile.v1' or record.get('status')!='captured' or
                record.get('guest_state_writes') or record.get('route')!='navigate' or not record.get('counters_enabled') or
                record['observed_through_us']<23000000 or len(record['snapshots'])!=6 or len(record['profiles'])!=6):
            raise ValueError('Require complete fresh navigation profiles')
        build=validate_build(checked(Path(record['build']['path']),record['build']['sha256']))
        if build['kind'] not in ('xmb-aot','xmb-live') or build['injected_wrong_return'] or build['injected_wrong_store']:
            raise ValueError('Require non-fault static native/original builds')
        overlay=json.loads(checked(Path(build['overlay']['path']),build['overlay']['sha256']).read_bytes())
        if overlay.get('scope')!='whole':raise ValueError('Require whole-route scalar selection')
        builds.append(build);overlays.append(overlay)
        for snapshot in record['snapshots']:state(snapshot['cpu_state'])
        for p in record['profiles']:validate_profile(p,True)
    if not overlays[0]['reference'] or overlays[1]['reference']:raise ValueError('Original/native selection reversed')
    for key in ['profile','discovery','compiler_sources','function_limit','excluded','summary','scope']:
        if overlays[0][key]!=overlays[1][key]:raise ValueError('Different original/native code selections')
    if overlays[0].get('module_capture')!=overlays[1].get('module_capture'):raise ValueError('Different additional module code inputs')
    if overlays[0].get('reached_blocks',False)!=overlays[1].get('reached_blocks',False):raise ValueError('Different reached block selections')
    if a['foundation']!=b['foundation']:raise ValueError('Different owned inputs')
    if not a.get('rtc_input') or not b.get('rtc_input') or a['rtc_input']['effective']['value']!=b['rtc_input']['effective']['value']:
        raise ValueError('Compare the same observed external RTC input')
    metadata=[]
    for record in [a,b]:
        m=record.get('filesystem_input_metadata')
        if not m:raise ValueError('Require paired observed file timestamps')
        metadata.append(json.loads(checked(Path(m['path']),m['sha256']).read_bytes()))
    if metadata[0]!=metadata[1]:raise ValueError('Different filesystem metadata inputs')
    # Sources are retained beside the build receipt, independently of current checkout.
    header=Path(b['build']['path']).parent/'sources'/HEADER
    pcs={int(v) for v in re.findall(r'case (\d+)u:',header.read_text(encoding='utf-8'))}
    if len(pcs)!=overlays[1]['summary']['compiled_instructions']:raise ValueError('Compiled inventory does not reconcile')
    differences=[];accounting=[]
    for i,(x,y) in enumerate(zip(a['snapshots'],b['snapshots'])):
        us=x['status']['us']
        domains={
            'time':({k:x['status'][k] for k in ['stepping','paused','pc','ticks','us','clockHz']},
                    {k:y['status'][k] for k in ['stepping','paused','pc','ticks','us','clockHz']}),
            'registers':(registers(x['registers']),registers(y['registers'])),
            'threads':(x['threads']['threads'],y['threads']['threads']),
            'modules':(x['modules']['modules'],y['modules']['modules']),
        }
        sx,sy=state(x['cpu_state']),state(y['cpu_state'])
        domains['cpu_control']=({k:v for k,v in sx.items() if k!='ramPages'},{k:v for k,v in sy.items() if k!='ramPages'})
        pages=[0x08000000+4096*n for n,(px,py) in enumerate(zip(sx['ramPages'],sy['ramPages'])) if px!=py]
        if pages:differences.append({'observation_us':us,'domain':'main_ram','different_pages':len(pages),'first_pages':pages[:32]})
        for domain,(left,right) in domains.items():
            if left!=right:differences.append({'observation_us':us,'domain':domain})
        px,py=a['profiles'][i],b['profiles'][i]
        for p in [px,py]:
            if any(type(p[k]) is not int or p[k]<0 for k in ['nativeInstructions','nativeUnsupportedData','nativeCodeMisses']):
                raise ValueError('Invalid native retirement/guard counters')
        if px['pcs']!=py['pcs'] or px['instructions']!=py['instructions']:
            differences.append({'observation_us':us,'domain':'executed_instruction_counts'})
        services=lambda p:sorted((r['slot'],r['nid'],r['name'],r['calls']) for r in p['services'])
        if services(px)!=services(py):differences.append({'observation_us':us,'domain':'service_calls'})
        if sorted(px['indirectEdges'])!=sorted(py['indirectEdges']):differences.append({'observation_us':us,'domain':'indirect_calls'})
        if px['nativeInstructions']!=0:raise ValueError('Original route retired native instructions')
        potential=sum(n for pc,n in py['pcs'] if pc in pcs)
        if py['nativeInstructions']>potential or py['nativeInstructions']<0:raise ValueError('Impossible native count')
        # With no code/data fallback, this is an independent exact reconciliation.
        if not py['nativeUnsupportedData'] and not py['nativeCodeMisses'] and py['nativeInstructions']!=potential:
            raise ValueError('Compiled-PC counts differ from native retirements')
        if potential-py['nativeInstructions']>py['nativeUnsupportedData']+py['nativeCodeMisses']:
            raise ValueError('Unexplained native retirement deficit')
        accounting.append({'observation_us':y['status']['us'],'all_instructions':py['instructions'],
            'native_instructions':py['nativeInstructions'],'fraction':py['nativeInstructions']/py['instructions'],
            'data_fallback_attempts':py['nativeUnsupportedData'],'code_fallback_attempts':py['nativeCodeMisses']})
    late=delta(b['profiles'][-1],b['profiles'][2]);native=b['profiles'][-1]['nativeInstructions']-b['profiles'][2]['nativeInstructions']
    whole=accounting[-1]['fraction'];late_fraction=native/late['instructions']
    return {'schema':'psprecomp.xmb-aot-route-comparison.v1','status':'matched' if not differences else 'failed',
        'differences':differences,'checkpoints':len(accounting),'main_ram_bytes_per_checkpoint':0x2000000,
        'accounting':accounting,'whole_route_native_fraction':whole,'navigation_native_fraction':late_fraction,
        'coverage_target':threshold,'coverage_target_met':whole>=threshold and late_fraction>=threshold,
        'compiled_functions':overlays[1]['summary']['functions'],'compiled_instructions':len(pcs),
        'hle_or_product_or_performance_qualified':False}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['reference','candidate','output']:p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args()
    if args.output.exists():raise ValueError('Preserve prior comparisons')
    result=compare(json.loads(args.reference.read_bytes()),json.loads(args.candidate.read_bytes()))
    result.update(reference=pin(args.reference),candidate=pin(args.candidate),comparator=pin(Path(__file__)))
    write(args.output,result)
    print(json.dumps({k:v for k,v in result.items() if k not in ('accounting','comparator','reference','candidate')}))
    return 0 if result['status']=='matched' and result['coverage_target_met'] else 1


if __name__=='__main__':raise SystemExit(main())
