# SPDX-License-Identifier: MIT
"""Adversarial report/reference controls using authored data, not firmware."""
import copy
import struct
import unittest
from memory_contract import compare


def fixture():
    end=0x0a000000;span=0x01800000;name=0x88200000;native_name=0x08804400
    alloc,head,free,total,largest=0x7158ce7e,0xf12a62f7,0xc1a26c6f,0x0115b0f8,0x13f4a0de
    sequence=[
        ('before.total',total,[2],span),('before.largest',largest,[2],span),
        ('top.allocate',alloc,[2,name,2,4096,end-4096],11),('top.head',head,[11],end-4096),
        ('live.total',total,[2],span-4096),('live.largest',largest,[2],span-4096),
        ('overlap.allocate',alloc,[2,name,2,4096,end-4096],0x800200d9),('top.free',free,[11],0),
        ('top.stale_head',head,[11],0),('top.double_free',free,[11],0x800200cb),
        ('restored.total',total,[2],span),('restored.largest',largest,[2],span),
        ('reused.allocate',alloc,[2,name,2,4096,end-4096],12),('reused.head',head,[12],end-4096),
        ('reused.stale_head',head,[11],0),('reused.free',free,[12],0),
        ('cross.allocate',alloc,[2,name,2,8192,end-4096],13),
        ('edge.allocate',alloc,[2,name,2,4096,end],0x800200d9),
        ('rounded.allocate',alloc,[2,name,2,257,end-256],0x800200d9),
        ('beyond.allocate',alloc,[2,name,2,4096,0x0c000000],0x800200d9),
        ('after.total',total,[2],span-4096),('after.largest',largest,[2],span-4096),
        ('invalid.head',head,[0x12345678],0),('invalid.free',free,[0x12345678],0x800200cb)]
    aliases={alloc:0x237dbd4f,head:0x9d9a5ba1,free:0xb6d61d02,total:0x9697cd32,largest:0xe6581468}
    ids={11:101,12:102,13:103};calls=[];rows=[]
    for i,(case,nid,args,result) in enumerate(sequence):
        calls.append(dict(case=case,nid=f'0x{nid:08x}',args=[f'0x{a:08x}' for a in args],result=f'0x{result:08x}',
                          callee_saved_preserved=True,interrupt_state_preserved=True,continuation='0x0badf00c',
                          instructions=1,pages={'0x88000000':1},trace=[dict(opcode='0x00000000',memory_word='0x00000000')]))
        native_args=list(args)
        if nid==alloc:native_args[1]=native_name
        if nid in (head,free):native_args[0]=ids.get(args[0],args[0])
        native_result=ids[result] if nid==alloc and result in ids else result
        if nid in (total,largest):native_result-=65536
        rows += [aliases[nid],native_result,0,7,i*20,0,i*20+1,0]+native_args+[0]*(5-len(native_args))
    checks=[];memory=[]
    for after in (4,14):
        for offset in (0,4092):
            value=0x715a390c^offset;address=end-4096+offset
            checks.append(dict(after_call=after,address=f'0x{address:08x}',expected=f'0x{value:08x}',observed=f'0x{value:08x}'))
            memory += [after,address,value,value]
    words=[0x4d454447,1,1,24,4,0,1416,0,end,native_name]+[0xa5a5a5a5]*8+rows+memory+[0xa5a5a5a5]*8
    return dict(status='complete',bootstrap_model=0,user_end='0x0a000000',memory_calls=calls,memory_checks=checks),words


class MemoryComparisonTests(unittest.TestCase):
    def setUp(self):self.reference,self.words=fixture()
    def check(self,words=None,reference=None):
        return compare(reference or self.reference,struct.pack('<354I',*(words or self.words)),0)
    def test_legal_normalization(self):
        rows,diff=self.check();self.assertEqual(len(rows),24);self.assertEqual(diff,[])
    def test_exact_public_start_and_free_returns(self):
        reference=copy.deepcopy(self.reference);reference['memory_start_free']='0x017f0000'
        for row in reference['memory_calls']:
            if row['nid'] in ('0x0115b0f8','0x13f4a0de'):row['result']=f"0x{int(row['result'],16)-65536:08x}"
        setup=[]
        for case,nid,args,result in [('setup.reserve_prefix',0x7158ce7e,[2,0x88200000,0,65536,0],99),
                                     ('setup.reserve_head',0xf12a62f7,[99],0x08800000),
                                     ('setup.total',0x0115b0f8,[2],0x017f0000),('setup.largest',0x13f4a0de,[2],0x017f0000)]:
            row=copy.deepcopy(reference['memory_calls'][0]);row.update(case=case,nid=f'0x{nid:08x}',args=[f'0x{v:08x}' for v in args],result=f'0x{result:08x}');setup.append(row)
        reference['memory_setup']=setup
        self.assertEqual(self.check(reference=reference)[1],[])
        words=self.words.copy()
        for i in (0,1,4,5,10,11,20,21):words[18+i*13+1]-=256
        self.assertEqual(len([d for d in self.check(words,reference)[1] if d['field']=='return']),8)
        for index,key,value in [(0,'nid','0xf12a62f7'),(1,'result','0x08800100'),(2,'args',[]),(3,'result','0x00000000')]:
            changed=copy.deepcopy(reference);changed['memory_setup'][index][key]=value
            with self.subTest(index=index,key=key),self.assertRaises(ValueError):self.check(reference=changed)
    def test_incomplete_extent_and_headers(self):
        with self.assertRaises(ValueError):compare(self.reference,b'',0)
        for index in (0,1,2,3,4,5,6,7,8,10,353):
            words=self.words.copy();words[index]^=1
            with self.subTest(index=index),self.assertRaises(ValueError):self.check(words)
    def test_wrong_returns_uid_lifetime_and_inputs(self):
        for index in (18+6*13+1,18+12*13+1,18+16*13+1,18+3*13+8,18+2*13+12,18+3*13):
            words=self.words.copy();words[index]^=1
            with self.subTest(index=index):self.assertTrue(self.check(words)[1])
        words=self.words.copy();words[18+12*13+1]=words[18+2*13+1]
        self.assertTrue(self.check(words)[1])
    def test_abi_thread_and_time(self):
        for index,value in [(18+2,1),(18+13+3,0),(18+13+3,8),(18+13+4,0),(18+13+6,0)]:
            words=self.words.copy();words[index]=value
            with self.subTest(index=index,value=value):self.assertTrue(self.check(words)[1])
    def test_wrong_memory_effects_and_budget(self):
        for index in (330,331,333,18+4*13+1,18+20*13+1):
            words=self.words.copy();words[index]^=1
            with self.subTest(index=index):self.assertTrue(self.check(words)[1])
        words=self.words.copy();words[19]=words[32]=0x02000000
        self.assertTrue(any(d['field']=='free_budget_within_partition' for d in self.check(words)[1]))
    def test_incomplete_original_witness(self):
        for key,value in [('callee_saved_preserved',False),('interrupt_state_preserved',False),('instructions',2),('pages',{})]:
            reference=copy.deepcopy(self.reference);reference['memory_calls'][0][key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):self.check(reference=reference)
        reference=copy.deepcopy(self.reference);reference['memory_calls'][0]['trace'][0]['memory_word']='0x00000001'
        with self.assertRaises(ValueError):self.check(reference=reference)
    def test_wrong_original_profile_order_and_effect(self):
        for key,value in [('bootstrap_model',1),('user_end','0x0b800000'),('memory_checks',[])]:
            reference=copy.deepcopy(self.reference);reference[key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):self.check(reference=reference)
        reference=copy.deepcopy(self.reference);reference['memory_calls'].reverse()
        with self.assertRaises(ValueError):self.check(reference=reference)


if __name__=='__main__':unittest.main()
