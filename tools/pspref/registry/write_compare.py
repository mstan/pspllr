# SPDX-License-Identifier: MIT
"""Compare actual adopted Registry caller observations with original witnesses."""
import struct

ARG_COUNTS={0x92e41280:3,0x1d8a762e:4,0xc5768d02:4,0x30be0259:4,
    0x17768e14:4,0x0d69bf40:1,0x39461b4d:1,0x0cae832b:1,0xfa8a5739:1}
NIDS=[0x92e41280,0x1d8a762e,0xc5768d02,0x30be0259,0x17768e14,0x30be0259,
      0x0d69bf40,0x39461b4d,0x30be0259,0x30be0259,0xc5768d02,0x30be0259,0x0cae832b,0xfa8a5739]


def file_commit_boundary(reference):
    """Derive the observed file commit call from the original provider trace.

    These bounded witnesses have either one successful 512-byte DREG write or
    none. Do not silently apply their phase expectation to another sequence.
    This checks the original I/O bridge trace; it does not qualify real flash
    power-loss durability or exact elapsed time.
    """
    calls=reference['registry_operations']
    writes=[c for c in reference['provider_calls'] if c.get('method')=='sceIoWrite']
    destructive={'sceIoRemove','sceIoRename','sceIoChstat','sceIoMkdir','sceIoRmdir'}
    if any(c.get('method') in destructive for c in reference['provider_calls']):
        raise ValueError('Unexpected original file mutation in bounded sequence')
    if len(calls)==9:
        if writes:raise ValueError('Read-only original unexpectedly writes files')
        return None
    if len(calls)!=14 or len(writes)!=2:
        raise ValueError('Require exactly one original DREG block write')
    enter,leave=writes
    cases=[i for i,c in enumerate(calls) if c['case']==enter.get('original_export')]
    if (len(cases)!=1 or enter.get('phase')!='enter' or
        leave.get('phase')!='return_before_postSyscall' or
        leave.get('original_export')!=enter.get('original_export') or
        int(calls[cases[0]]['nid'],16)!=0x0d69bf40 or
        int(enter.get('a2','0'),16)!=512 or int(leave.get('result','0'),16)!=512 or
        not leave.get('same_cpu_object_as_entry') or not leave.get('same_caller_thread_as_entry')):
        raise ValueError('Original file-write phase/result/context differs')
    return cases[0]+1


def compare(reference,rows,frame,guards):
    calls=reference.get('registry_operations',[])
    expected_nids=NIDS if len(calls)==14 else NIDS[:4]+NIDS[9:]
    if (reference.get('status')!='complete' or len(calls) not in (9,14) or
        [int(c['nid'],16) for c in calls]!=expected_nids):raise ValueError('Require complete original Registry sequence')
    for c in calls:
        w=c['witness']
        if (not c['complete'] or not w['callee_saved_preserved'] or not w['same_cpu_object'] or
            w['instruction_count']<=0 or w['trace_truncated'] or w['actual_resume_pc']!=w['continuation_pc']):
            raise ValueError('Missing original instruction/ABI/continuation witness')
    traces=reference['original_export_traces']
    if len(traces)!=len(calls)+1 or any(t['trace_truncated'] or t['instruction_count']!=len(t['instructions']) or
        any(i['opcode']!=i['memory_word'] for i in t['instructions']) for t in traces):
        raise ValueError('Original full instruction witness differs')
    diff=[]
    def check(case,field,expected,observed):
        if expected!=observed:diff.append(dict(case=case,field=field,expected=expected,observed=observed))
    check('report','count',len(calls),len(rows));check('report','guards',[0xa5a5a5a5]*16,guards)
    if len(rows)!=len(calls):return diff
    original_frame=int(calls[0]['args'][0],16)-0x10
    check('frame','user_ram',True,0x08800000<=frame<frame+2048<=0x0a000000)
    original_uid=int(calls[1]['output']['after_word'],16)
    native_uid=struct.unpack_from('<I',bytes.fromhex(rows[1]['after']),80)[0]
    check('category','positive_opaque_handle',True,0<native_uid<0x80000000 and native_uid!=0xa11ce001)
    caller=rows[0]['caller'];check('caller','positive_uid',True,0<caller<0x80000000)
    for index,(c,row) in enumerate(zip(calls,rows)):
        case=c['case'];nid=int(c['nid'],16)
        check(case,'nid',nid,row['nid']);check(case,'return',int(c['result'],16),row['result'])
        check(case,'saved_ABI_GP_K1',0,row['abi']);check(case,'caller',caller,row['caller'])
        check(case,'monotone_time',True,row['after_us']>=row['before_us'])
        if index:check(case,'ordered_time',True,row['before_us']>=rows[index-1]['after_us'])
        expected_args=[]
        for position,arg in enumerate(c['args'][:ARG_COUNTS[nid]]):
            value=int(arg,16)
            if position==0 and nid not in (0x92e41280,0x1d8a762e,0x39461b4d,0xfa8a5739):value=native_uid
            elif original_frame<=value<original_frame+2048:value=frame+value-original_frame
            expected_args.append(value)
        check(case,'semantic_arguments',expected_args,row['args'][:ARG_COUNTS[nid]])
        start=int(c['guards']['window_address'],16)-original_frame
        check(case,'window_offset',start,row['offset'])
        for phase in ('before','after'):
            expected=bytearray.fromhex(c['guards'][phase+'_hex'])
            if len(expected)!=328:raise ValueError('Original caller window incomplete')
            handle_offset=0x1c0-start
            if 0<=handle_offset<=324 and struct.unpack_from('<I',expected,handle_offset)[0]==original_uid:
                struct.pack_into('<I',expected,handle_offset,native_uid)
            check(case,phase+'_caller_bytes',expected.hex(),row[phase])
    return diff
