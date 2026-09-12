#!/usr/bin/env python3
"""Lossless decoder for the one-row Status | 0x200 hardware probe."""
import argparse, hashlib, json, pathlib, struct, sys
HEADER=struct.Struct('<8sII64s64si'+'I'*20); TAIL=struct.Struct('<II'); SIZE=236
def h(v): return f'0x{v:08X}'
def parse(data, manifest=None):
    errors=[]
    if len(data)!=SIZE: raise ValueError(f'record size {len(data)} does not match {SIZE}')
    magic,schema,payload,source,profile,uid,*values=HEADER.unpack_from(data)
    tail=TAIL.unpack_from(data,HEADER.size)
    if magic!=b'PSPC0I21': errors.append('magic')
    if schema!=1 or payload!=1: errors.append('version')
    if tail!=(SIZE,0x32494D53): errors.append('tail')
    names=['phase','fatal_stage','entry_irq','entry_status','entry_cause','entry_count','requested_status','observed_status_0nop','observed_cause_0nop','observed_count_0nop','observed_status_4nop','observed_cause_4nop','observed_count_4nop','restored_status','restored_cause','restored_count','final_irq','final_status','final_cause','final_count']
    out=dict(zip(names,values)); out.update({'schema':'psprecomp.cp0-status-im2-probe.normalized.v1','module_uid':h(uid),'raw_record_sha256':hashlib.sha256(data).hexdigest(),'raw_record_hex':data.hex(),'structural_errors':errors,'source_bundle_sha256':source.decode('ascii','replace'),'profile_sha256':profile.decode('ascii','replace')})
    for key in names:
        if key not in ('phase','fatal_stage','entry_irq','final_irq'): out[key]=h(out[key])
    out['observation']={'requested_is_entry_or_0x200': values[6] == (values[3]|0x200),'restored_status_matches_entry':values[13]==values[3],'final_status_matches_entry':values[17]==values[3],'final_irq_matches_entry':values[16]==values[2]}
    out['limits']=['one literal Main-kernel Status | 0x200 write','raw zero-NOP and four-NOP results are observations','no Count, Compare, SystemTime, INTC, or other device write','does not establish interrupt delivery or generic Status masks']
    return out
def main():
    p=argparse.ArgumentParser(); p.add_argument('record',type=pathlib.Path); p.add_argument('--output',type=pathlib.Path); a=p.parse_args()
    try:
        text=json.dumps(parse(a.record.read_bytes()),indent=2,sort_keys=True)+'\n'
        if a.output:a.output.write_text(text,newline='\n')
        else: print(text,end='')
    except (OSError,ValueError) as e: print('cp0-status-im2 normalize failed:',e,file=sys.stderr); return 2
    return 0
if __name__=='__main__': raise SystemExit(main())
