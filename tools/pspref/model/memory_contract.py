# SPDX-License-Identifier: MIT
"""Compare edge calls with declared NID/UID and initial-budget normalization."""
import struct

REPORT_BYTES=1416
CASES=['before.total','before.largest','top.allocate','top.head','live.total','live.largest',
       'overlap.allocate','top.free','top.stale_head','top.double_free','restored.total','restored.largest',
       'reused.allocate','reused.head','reused.stale_head','reused.free','cross.allocate','edge.allocate',
       'rounded.allocate','beyond.allocate','after.total','after.largest','invalid.head','invalid.free']
# Actual published original 6.61 kernel aliases -> adopted legacy kernel NIDs.
NIDS={0x7158ce7e:0x237dbd4f,0xc1a26c6f:0xb6d61d02,0xf12a62f7:0x9d9a5ba1,
      0x0115b0f8:0x9697cd32,0x13f4a0de:0xe6581468}


def compare(reference,raw,model):
    calls=reference.get('memory_calls',[])
    end=0x0a000000 if model==0 else 0x0b800000
    if (reference.get('status')!='complete' or reference.get('bootstrap_model')!=model or
        reference.get('user_end')!=f'0x{end:08x}' or [c['case'] for c in calls]!=CASES):
        raise ValueError('Require complete original model-specific memory edge calls')
    setup=reference.get('memory_setup',[])
    for c in calls+setup:
        if (int(c['nid'],16) not in NIDS or not c['callee_saved_preserved'] or not c['interrupt_state_preserved'] or
            c['continuation']!='0x0badf00c' or c['instructions']<=0 or len(c['trace'])!=c['instructions'] or
            sum(c['pages'].values())!=c['instructions'] or any(t['opcode']!=t['memory_word'] for t in c['trace'])):
            raise ValueError('Original allocation instruction/ABI witness differs')
    checks=reference.get('memory_checks',[])
    if len(checks)!=4 or [c['after_call'] for c in checks]!=[4,4,14,14] or any(c['expected']!=c['observed'] for c in checks):
        raise ValueError('Original owned-page payload observations differ')
    if len(raw)!=REPORT_BYTES:raise ValueError('Memory edge report extent differs')
    words=list(struct.unpack('<354I',raw))
    if words[:8]!=[0x4d454447,1,1,24,4,0,REPORT_BYTES,model] or words[8]!=end:
        raise ValueError('Incomplete authored model memory report')
    if words[10:18]+words[346:354]!=[0xa5a5a5a5]*16:raise ValueError('Memory caller report guards changed')
    rows=[words[18+i*13:18+(i+1)*13] for i in range(24)]
    observed_checks=[words[330+i*4:330+(i+1)*4] for i in range(4)]
    differences=[]
    def check(case,field,expected,observed):
        if expected!=observed:differences.append(dict(case=case,field=field,expected=expected,observed=observed))
    ids={};previous_after=0
    check('starting_state','original_single_free_extent',True,calls[0]['result']==calls[1]['result'])
    check('starting_state','adopted_single_free_extent',True,rows[0][1]==rows[1][1])
    check('starting_state','free_budget_within_partition',True,0x2000<=rows[0][1]<=end-0x08800000)
    for i,(original,row) in enumerate(zip(calls,rows)):
        case=CASES[i];nid=NIDS[int(original['nid'],16)];expected=int(original['result'],16)
        check(case,'nid',nid,row[0]);check(case,'ABI_saved_GP_K1',0,row[2])
        check(case,'stable_live_caller',True,0<row[3]<0x80000000 and row[3]==rows[0][3])
        before=row[4]+(row[5]<<32);after=row[6]+(row[7]<<32)
        check(case,'ordered_guest_time',True,after>=before>=previous_after);previous_after=after
        args=[int(v,16) for v in original['args']]
        if nid==0x237dbd4f:args[1]=words[9]
        if nid in (0x9d9a5ba1,0xb6d61d02) and args[0] in ids:args[0]=ids[args[0]]
        check(case,'arguments',args+[0]*(5-len(args)),row[8:13])
        if nid==0x237dbd4f and 0<expected<0x80000000:
            check(case,'positive_uid',True,0<row[1]<0x80000000)
            check(case,'distinct_lifetime_uid',True,row[1] not in ids.values());ids[expected]=row[1]
        elif nid in (0x9697cd32,0xe6581468) and 'memory_start_free' not in reference:
            # Original initialization and SDK runtime own different pre-existing
            # blocks. Match changes to each starting budget, not their totals.
            baseline=0 if nid==0x9697cd32 else 1
            expected-=int(calls[baseline]['result'],16)
            check(case,'free_budget_delta',expected,row[1]-rows[baseline][1])
        else:check(case,'return',expected,row[1])
    if 'memory_start_free' in reference:
        start=int(reference['memory_start_free'],16)
        if not 8192<=start<=end-0x08800000 or any(int(calls[i]['result'],16)!=start for i in (0,1)):
            raise ValueError('Original exact public starting extent differs')
        if start<end-0x08800000:
            if [c['case'] for c in setup]!=['setup.reserve_prefix','setup.reserve_head','setup.total','setup.largest']:
                raise ValueError('Missing original public allocation prelude')
            uid=int(setup[0]['result'],16)
            if ([int(c['nid'],16) for c in setup]!=[0x7158ce7e,0xf12a62f7,0x0115b0f8,0x13f4a0de] or
                not 0<uid<0x80000000 or [int(v,16) for v in setup[0]['args']]!=[2,int(calls[2]['args'][1],16),0,end-0x08800000-start,0] or
                int(setup[1]['result'],16)!=0x08800000 or [int(v,16) for v in setup[1]['args']]!=[uid] or
                any(int(c['result'],16)!=start or c['args']!=['0x00000002'] for c in setup[2:])):
                raise ValueError('Original legal public prelude effects differ')
        elif setup:raise ValueError('Unexpected original public allocation prelude')
    for i,(original,observed) in enumerate(zip(checks,observed_checks)):
        check('payload.'+str(i),'complete_effect',
              [original['after_call']]+[int(original[k],16) for k in ('address','expected','observed')],observed)
    return rows,differences
