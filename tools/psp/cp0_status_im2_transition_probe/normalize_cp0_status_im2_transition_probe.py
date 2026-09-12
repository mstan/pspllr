#!/usr/bin/env python3
"""Lossless decoder for the IM2 clear-to-set transition capture."""
import argparse, hashlib, json, pathlib, struct, sys
HEADER = struct.Struct('<8sII64s64si' + 'I' * 27); TAIL = struct.Struct('<II'); SIZE = 264
NAMES = ['phase','fatal_stage','entry_irq','entry_status','entry_cause','entry_count','clear_requested','clear_status_0nop','clear_cause_0nop','clear_count_0nop','clear_status_4nop','clear_cause_4nop','clear_count_4nop','set_requested','set_status_0nop','set_cause_0nop','set_count_0nop','set_status_4nop','set_cause_4nop','set_count_4nop','restored_status','restored_cause','restored_count','final_irq','final_status','final_cause','final_count']
def h(value): return f'0x{value:08X}'
def parse(data):
    if len(data) != SIZE: raise ValueError(f'record size {len(data)} does not match {SIZE}')
    magic,schema,payload,source,profile,uid,*values = HEADER.unpack_from(data)
    errors=[]
    if magic != b'PSPC0I2T': errors.append('magic')
    if (schema,payload) != (1,1): errors.append('version')
    if TAIL.unpack_from(data, HEADER.size) != (SIZE, 0x54494D53): errors.append('tail')
    raw = dict(zip(NAMES, values)); out = {key: raw[key] if key in ('phase','fatal_stage','entry_irq','final_irq') else h(raw[key]) for key in NAMES}
    out.update({'schema':'psprecomp.cp0-status-im2-transition-probe.normalized.v1','module_uid':h(uid),'source_bundle_sha256':source.decode('ascii','replace'),'profile_sha256':profile.decode('ascii','replace'),'raw_record_sha256':hashlib.sha256(data).hexdigest(),'raw_record_hex':data.hex(),'structural_errors':errors})
    out['observation']={'clear_request_clears_only_im2':raw['clear_requested'] == (raw['entry_status'] & ~0x200),'set_request_is_clear_or_im2':raw['set_requested'] == (raw['clear_requested'] | 0x200),'set_request_matches_entry':raw['set_requested'] == raw['entry_status'],'clear_readback_has_im2_clear':not bool(raw['clear_status_4nop'] & 0x200),'set_readback_has_im2_set':bool(raw['set_status_4nop'] & 0x200),'restored_status_matches_entry':raw['restored_status'] == raw['entry_status'],'final_irq_matches_entry':raw['final_irq'] == raw['entry_irq']}
    out['limits']=['temporary IM2 clear then exact IM2 set only','zero-NOP and four-NOP samples are raw observations','no Count, Compare, SystemTime, INTC, or other device write','does not establish interrupt delivery or general Status masks']
    return out
def main():
    parser=argparse.ArgumentParser(); parser.add_argument('record',type=pathlib.Path); parser.add_argument('--output',type=pathlib.Path); args=parser.parse_args()
    try:
        text=json.dumps(parse(args.record.read_bytes()),indent=2,sort_keys=True)+'\n'
        if args.output: args.output.write_text(text,newline='\n')
        else: print(text,end='')
    except (OSError,ValueError) as error: print('cp0-status-im2-transition normalize failed:',error,file=sys.stderr); return 2
    return 0
if __name__ == '__main__': raise SystemExit(main())
