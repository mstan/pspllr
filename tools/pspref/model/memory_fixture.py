# SPDX-License-Identifier: GPL-3.0-or-later
"""Original partition-2 edge/lifetime calls after the declared initialization."""


def extend(source,replace,memory_free_bytes=0):
    # The initialized 6.61 kernel publishes the 6.60 kernel NIDs; the later
    # compatibility user library is not yet registered at this boundary.
    for old,new in [('0x237DBD4F','0x7158CE7E'),('0x9D9A5BA1','0xF12A62F7'),
                    ('0xB6D61D02','0xC1A26C6F'),('0xF919F628','0x0115B0F8'),('0xA291F107','0x13F4A0DE')]:
        source=replace(source,'= '+old+';','= '+new+';')
    for suffix,constant in [('total','TOTAL'),('largest','LARGEST')]:
        source=replace(source,'call(label + ".'+suffix+'", '+constant+');',
                       'call(label + ".'+suffix+'", '+constant+', 2);')
    source=replace(source,'0x864EBFD7, 0xC4EEAF20 };',
                   '0x864EBFD7, 0xC4EEAF20, ALLOC, HEAD, FREE, TOTAL, LARGEST };')
    source=replace(source,'            if (nid == 0xC4EEAF20) continue;',
                   '            if (nid == 0xC4EEAF20 || nid == ALLOC || nid == HEAD || nid == FREE || nid == TOTAL || nid == LARGEST) continue;')
    source=replace(source,'        observePartitions();','        observePartitions();\n        observeMemoryEdges();')
    source=replace(source,'                partitionQueries.add(',
                   '                if (partition == 2) userEnd = memory.read32(info+4) + memory.read32(info+8);\n                partitionQueries.add(')
    method=r'''
    private static int userEnd;
    private static final int requestedFreeBytes = REQUESTED_FREE_BYTES;
    private static int startFreeBytes;
    private static final List<String> memorySetup = new ArrayList<String>();
    private static final List<String> memoryCalls = new ArrayList<String>();
    private static void edgePayload(int address) {
        Memory memory = Memory.getInstance();
        if (address != userEnd - 4096) throw new IllegalStateException("Top page unavailable in original starting state");
        for (int offset : new int[] {0,4092}) {
            int value = 0x715A390C ^ offset;
            memory.write32(address+offset,value);
            memoryChecks.add("{\"after_call\":"+(calls.size()-2)+",\"address\":\""+hex(address+offset)
                +"\",\"expected\":\""+hex(value)+"\",\"observed\":\""+hex(memory.read32(address+offset))+"\"}");
        }
    }
    private static void observeMemoryEdges() throws Exception {
        Processor processor=Emulator.getProcessor(); Memory memory=Memory.getInstance();
        CpuState saved=new CpuState(processor.cpu);
        int scratch=saved._sp-128;
        byte[] original=new byte[32];
        for(int i=0;i<32;i++)original[i]=(byte)memory.read8(scratch+i);
        int firstIndex=calls.size();
        if(firstIndex!=2 || userEnd!= (jpcsp.hardware.Model.getModel()==0 ? 0x0A000000 : 0x0B800000))
            throw new IllegalStateException("Original model/partition input differs");
        try {
            nameAddress=scratch;
            byte[] name="PSPRecomp-edge\0".getBytes("US-ASCII");
            for(int i=0;i<name.length;i++)memory.write8(scratch+i,name[i]);
            processor.cpu._sp-=256;
            int fullSpan=userEnd-0x08800000;
            startFreeBytes=requestedFreeBytes==0 ? fullSpan : requestedFreeBytes;
            if(startFreeBytes<8192 || startFreeBytes>fullSpan || (startFreeBytes&255)!=0)
                throw new IllegalStateException("Invalid declared public free extent");
            if(startFreeBytes!=fullSpan) {
                int reservation=call("setup.reserve_prefix",ALLOC,2,nameAddress,0,fullSpan-startFreeBytes,0);
                if(reservation<=0 || call("setup.reserve_head",HEAD,reservation)!=0x08800000)
                    throw new IllegalStateException("Legal original prefix reservation failed");
                int total=call("setup.total",TOTAL,2),largest=call("setup.largest",LARGEST,2);
                if(total!=startFreeBytes || largest!=startFreeBytes)
                    throw new IllegalStateException("Original public free extent not established");
                while(calls.size()>firstIndex)memorySetup.add(calls.remove(firstIndex));
            }
            query("before");
            int first=call("top.allocate",ALLOC,2,nameAddress,2,4096,userEnd-4096);
            if(first<=0)throw new IllegalStateException("Original top page allocation failed");
            edgePayload(call("top.head",HEAD,first));
            query("live");
            call("overlap.allocate",ALLOC,2,nameAddress,2,4096,userEnd-4096);
            call("top.free",FREE,first);call("top.stale_head",HEAD,first);call("top.double_free",FREE,first);
            query("restored");
            int second=call("reused.allocate",ALLOC,2,nameAddress,2,4096,userEnd-4096);
            if(second<=0 || second==first)throw new IllegalStateException("Original top page lifetime did not change");
            edgePayload(call("reused.head",HEAD,second));
            call("reused.stale_head",HEAD,first);call("reused.free",FREE,second);
            call("cross.allocate",ALLOC,2,nameAddress,2,8192,userEnd-4096);
            call("edge.allocate",ALLOC,2,nameAddress,2,4096,userEnd);
            call("rounded.allocate",ALLOC,2,nameAddress,2,257,userEnd-256);
            call("beyond.allocate",ALLOC,2,nameAddress,2,4096,0x0C000000);
            query("after");call("invalid.head",HEAD,0x12345678);call("invalid.free",FREE,0x12345678);
        } finally {
            processor.cpu.copy(saved);
            for(int i=0;i<32;i++)memory.write8(scratch+i,original[i]);
            while(calls.size()>firstIndex)memoryCalls.add(calls.remove(firstIndex));
        }
    }
'''
    method=method.replace('REQUESTED_FREE_BYTES',str(memory_free_bytes))
    source=replace(source,'    private static void run() throws Exception {',method+'\n    private static void run() throws Exception {')
    source=replace(source,'            writer.print("],\\\"partition_queries\\\":[" + String.join(",", partitionQueries));',
                   '            writer.print("],\\\"memory_calls\\\":[" + String.join(",", memoryCalls));\n'
                   '            writer.print("],\\\"memory_start_free\\\":\\\"" + hex(startFreeBytes) + "\\\",\\\"memory_setup\\\":[" + String.join(",", memorySetup));\n'
                   '            writer.print("],\\\"user_end\\\":\\\"" + hex(userEnd) + "\\\",\\\"partition_queries\\\":[" + String.join(",", partitionQueries));')
    return source
