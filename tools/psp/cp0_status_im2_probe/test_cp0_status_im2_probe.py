#!/usr/bin/env python3
import importlib.util, pathlib, struct
HERE=pathlib.Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('n',HERE/'normalize_cp0_status_im2_probe.py'); n=importlib.util.module_from_spec(spec); spec.loader.exec_module(n)
def record(entry=0x8400, irq=0):
    values=[3,0,irq,entry,0,3,entry|0x200,entry|0x200,0,4,entry|0x200,0,5,entry,0,6,irq,entry,0,7]
    header=n.HEADER.pack(b'PSPC0I21',1,1,b'a'*64,b'b'*64,0x4050000,*values)
    return header+n.TAIL.pack(236,0x32494D53)
def test_valid():
    x=n.parse(record()); assert x['observation']['requested_is_entry_or_0x200']; assert x['observation']['final_status_matches_entry']
def test_tail_rejected_losslessly():
    bad=record()[:-1]+b'X'; assert 'tail' in n.parse(bad)['structural_errors']
def test_source_forbids_device_writes():
    source=(HERE/'status_im2_sequence.S').read_text(); assert '$11' not in source and 'mtc0 $s3,$9' not in source and '0x1c' not in source.lower()
    assert source.count('mtc0 ') == 2
    assert 'mtc0 $s4,$12' in source and 'mtc0 $s1,$12' in source
    assert source.count('mtic ') == 2
if __name__=='__main__': test_valid(); test_tail_rejected_losslessly(); test_source_forbids_device_writes(); print('CP0 Status IM2 host tests passed')
