# SPDX-License-Identifier: GPL-3.0-or-later
"""Match the original fixed-address suffix allocation in the existing domain."""
import subprocess
from xmb_native_leaf import replace_once

TRACKED='Core/HLE/sceKernelMemory.cpp'
PROFILE='partition2-fixed-address-suffix-v1'


def render(root):
    from xmb_build import GIT
    text=subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+TRACKED]).decode()
    before='\t\t\t\talignment &= ~0xFF;\n\t\t\t\taddress = alloc->AllocAt(alignment, size, name);'
    after='''\t\t\t\talignment &= ~0xFF;
            // Original SysMem checks the requested size against the whole free
            // segment before splitting at this address. A request larger than
            // its remaining suffix consumes that suffix. Keep the same existing
            // allocator/UID ownership; never reserve the following owner's RAM.
            if (alloc == &userMemory && alloc->IsBlockFree(alignment)) {
                const u32 start = alloc->GetBlockStartFromAddress(alignment);
                const u32 span = alloc->GetBlockSizeFromAddress(alignment);
                const u64 rounded = (u64(size) + 255) & ~u64(255);
                const u32 offset = alignment - start;
                if (rounded < span && offset < span)
                    size = (u32)std::min<u64>(rounded, span - offset);
            }
\t\t\t\taddress = alloc->AllocAt(alignment, size, name);'''
    return {TRACKED:replace_once(text,before,after).encode()}
