# SPDX-License-Identifier: GPL-3.0-or-later
"""Use the adopted memory system's initialized model for the kernel getter."""
import subprocess
from xmb_native_leaf import replace_once

TRACKED='Core/HLE/sceKernelHeap.cpp'
PROFILE='configured-kernel-model-v1'


def render(root):
    from xmb_build import GIT
    text=subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+TRACKED]).decode()
    text=replace_once(text,'#include "Core/MemMapHelpers.h"',
                     '#include "Core/MemMap.h"\n#include "Core/MemMapHelpers.h"')
    text=replace_once(text,'static int sceKernelGetModel() {\n\tconstexpr u32 model = 2;  // 2 = original slim.\n\treturn hleLogWarning(Log::sceKernel, model - 1);\n}',
                     'static int sceKernelGetModel() {\n\treturn hleLogDebug(Log::sceKernel, (int)Memory::g_PSPModel);\n}')
    return {TRACKED:text.encode()}
