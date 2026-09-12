#!/usr/bin/env python3
import importlib.util, pathlib
HERE=pathlib.Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('n',HERE/'normalize_cp0_status_im2_transition_probe.py'); n=importlib.util.module_from_spec(spec); spec.loader.exec_module(n)
def record(entry=0x88600, irq=1):
    clear=entry & ~0x200; values=[3,0,irq,entry,0,3,clear,clear,0,4,clear,0,5,entry,entry,0,6,entry,0,7,entry,0,8,irq,entry,0,9]
    return n.HEADER.pack(b'PSPC0I2T',1,1,b'a'*64,b'b'*64,0x4050000,*values)+n.TAIL.pack(264,0x54494D53)
def test_valid():
    x=n.parse(record())['observation']; assert all(x.values())
def test_tail_is_evidence():
    assert 'tail' in n.parse(record()[:-1]+b'X')['structural_errors']
def test_source_has_only_status_writes():
    source=(HERE/'status_im2_sequence.S').read_text()
    writes=[line for line in source.splitlines() if 'mtc0 ' in line]
    assert len(writes) == 3 and all('$12' in line for line in writes)
    assert '$11' not in source
if __name__ == '__main__': test_valid(); test_tail_is_evidence(); test_source_has_only_status_writes(); print('CP0 Status IM2 transition host tests passed')
