#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Review real AOT callers, linked faults and instruction-work accounting."""
import argparse
import ast
import copy
import json
from pathlib import Path
import re

from xmb_aot import HEADER
from xmb_aot_compare import compare,validate_witness
from xmb_build import validate_build,validate_source
from xmb_foundation import checked,pin,write
from xmb_route_profile import delta,validate_profile


def run(args):
    root=args.evidence_root.resolve(strict=True);out=args.output.resolve()
    if out.exists() or root==out or out in root.parents:raise ValueError('Use fresh separate review output')
    out.mkdir(parents=True);checks=[];comparisons=[]
    def require(name,condition):
        if not condition:raise ValueError('Failed review: '+name)
        checks.append({'name':name,'status':'passed'})
    def reject(name,fn):
        try:fn()
        except (ValueError,KeyError,IndexError):
            checks.append({'name':name,'status':'rejected'});return
        raise ValueError('Invalid evidence accepted: '+name)
    def read(label):return json.loads((root/label/'receipt.json').read_bytes())
    for n,ref in [('06','04'),('07','05')]:
        a=read('aot-calls-reference-'+ref);b=read('aot-calls-native-'+n)
        c=compare(a,b);write(out/('callers-'+n+'.json'),c)
        require('fresh caller pair '+n,c['status']=='matched' and c['calls']==34)
        comparisons.append(pin(out/('callers-'+n+'.json')))
    reference=read('aot-fault-reference-02')
    for label,domain in [('aot-register-fault-call-02','registers'),('aot-store-fault-call-02','memory')]:
        c=compare(reference,read(label),domain);write(out/(label+'.json'),c)
        require('actual linked '+domain+' fault rejected from equal inputs',c['status']=='linked_mismatch_detected' and c['calls']==1)
        comparisons.append(pin(out/(label+'.json')))
    builds={}
    for name in ['aot-reference-04','aot-headless-06','aot-register-fault-02','aot-store-fault-02']:
        builds[name]=validate_build(root/'source-build'/name/'receipt.json')
        require(name+' frozen provenance',True)
    require('four distinct linked implementations',len({b['executable']['sha256'] for b in builds.values()})==4)
    build=builds['aot-headless-06'];overlay=json.loads(Path(build['overlay']['path']).read_bytes())
    header=(root/'source-build/aot-headless-06/sources'/HEADER).read_text(encoding='utf-8')
    pcs={int(x) for x in re.findall(r'case (\d+)u:',header)}
    require('actual compiled PC inventory',len(pcs)==overlay['summary']['compiled_instructions']==4197)
    require('unpaired routine remains interpreted',overlay['excluded']==[0x0894a7ac] and
            not any(0x0894a7ac<=pc<0x0894a7ac+720 for pc in pcs))
    require('native bodies do not call instruction semantic interpreter',all(token not in header for token in
        ['MIPSInterpret(', 'ExecInstruction(', 'InterpretInstruction(', 'MIPSInt::Int_']))
    require('existing IR boundaries and code/delay identity retained',
        'StepIRBlock(block,mips,MIPSOpcode(word),pc)' in header and
        'ReadUnchecked_U32(pc) != word' in header and 'ReadUnchecked_U32(pc+4)!=' in header)
    require('cycle/type cache derives from existing core metadata',
        'cycleCache[i]=MIPSGetInstructionCycleEstimate(MIPSOpcode(words[i]))' in header and
        'linearCache[i]=GetIRBlockEnd(MIPSOpcode(words[i]))==IRBlockEnd::NONE' in header)
    require('merge stores preserve aligned reference word transactions',
        'W32(m,a&~3u,(old & (0xffffff00u<<(8*n)))' in header and
        'W32(m,a&~3u,(old & (0x00ffffffu>>(24-8*n)))' in header)
    coverage=[]
    for label in ['aot-profile-08','aot-profile-09','aot-profile-10']:
        r=read(label)
        require(label+' complete actual route',r['status']=='captured' and r['observed_through_us']>=23000000 and len(r['images'])==5)
        for p in r['profiles']:
            validate_profile(p,True)
            require(label+' native PC accounting '+str(p['observationUs']),
                sum(n for pc,n in p['pcs'] if pc in pcs)==p['nativeInstructions'] and
                p['nativeUnsupportedData']==p['nativeCodeMisses']==0)
        late=delta(r['profiles'][-1],r['profiles'][2])
        native=r['profiles'][-1]['nativeInstructions']-r['profiles'][2]['nativeInstructions']
        fraction=native/late['instructions']
        require(label+' majority native in frozen 14..23s route',fraction>=0.5)
        for f in r['images']:checked(Path(f['path']),f['sha256'])
        coverage.append({'profile':pin(root/label/'receipt.json'),'native_instructions':native,
            'all_instructions':late['instructions'],'native_fraction_of_all_instructions':fraction,
            'wall_seconds':r['wall_seconds'],'process_cpu':r['process_cpu']})
    control=read('aot-profile-reference-01')
    require('fresh interpreted route has zero native retirements',control['status']=='captured' and
        all(p['nativeInstructions']==0 for p in control['profiles']))
    w=reference['calls'][0]['witness']
    for name,mutate in [
        ('dropped writes',lambda w:w.__setitem__('droppedWindows',1)),
        ('unobserved memory',lambda w:w.__setitem__('outsideMemory',1)),
        ('negative events',lambda w:w.__setitem__('memoryEvents',-1)),
        ('invalid FPU control bits',lambda w:w.__setitem__('fcr31',-1)),
        ('invalid digest',lambda w:w.__setitem__('sha256','0')),
        ('unaligned write',lambda w:w['writeWindows'].append(0x08800001)),
        ('write outside RAM',lambda w:w['writeWindows'].append(0x04000000)),
    ]:
        bad=copy.deepcopy(w);mutate(bad);reject(name,lambda:validate_witness(bad))
    reject('ordinary build cannot impersonate linked fault',lambda:compare(read('aot-calls-reference-04'),read('aot-calls-native-06'),'memory'))
    bad=copy.deepcopy(read('aot-calls-native-06'));bad['calls'][0]['after']['fpu_control']['fcr31']^=1
    c=compare(read('aot-calls-reference-04'),bad)
    require('changed FPU-control artifact rejected',c['status']=='failed' and
            any(d['domain']=='fpu_control' for d in c['output_differences']))
    validate_source(args.source_root)
    require('pinned source restored',not (args.source_root/HEADER).exists())
    focus=json.loads(Path('docs/reference-results/NATIVE-XMB-FOCUS-20261023.json').read_bytes())
    for f in focus['parked_gow']['uncommitted_tools']+focus['preserved_prior_wip']:checked(Path(f['path']),f['sha256'])
    require('eight parked files preserved',True)
    sources=[]
    for name in ['xmb_aot.py','xmb_aot_observe.py','xmb_aot_compare.py','xmb_aot_review.py','xmb_build.py','xmb_leaf_observe.py']:
        f=Path(__file__).with_name(name);ast.parse(f.read_text(encoding='utf-8'));sources.append(pin(f))
    result={'schema':'psprecomp.xmb-aot-root-review.v1','status':'passed','checks':checks,'check_count':len(checks),
        'comparisons':comparisons,'coverage':coverage,'sources':sources,
        'emulator_or_gui_started':False,'hle_or_product_or_performance_qualified':False}
    write(out/'receipt.json',result);return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['evidence-root','source-root','output']:p.add_argument('--'+n,type=Path,required=True)
    r=run(p.parse_args());print(json.dumps({'status':r['status'],'checks':r['check_count'],'coverage':r['coverage']}));return 0


if __name__=='__main__':raise SystemExit(main())
