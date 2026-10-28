# SPDX-License-Identifier: GPL-3.0-only
"""Build-select the existing native graphics service with the static XMB CPU.

The selected service owns command processing, host resources, visibility and
presentation together. This composition does not independently qualify those
inherited contracts. Software remains a separate portable build selection.
"""
from xmb_native_leaf import replace_once

PROFILE = 'native-frame-service-v1'
HEADER = 'Core/MIPS/NativeXmbFrame.h'
BACKENDS = ('software', 'd3d11')


def render(files, backend):
    if backend not in BACKENDS:
        raise ValueError('Unknown native frame service backend')
    files = dict(files)
    software = backend == 'software'
    files[HEADER] = ('''// PSPRecomp build-selected native frame service; GPL-3.0-only.
#pragma once
#include "Core/Config.h"
#include "Core/ConfigValues.h"
namespace NativeXmbFrame {
inline constexpr const char *profile = "native-frame-service-v1";
inline constexpr const char *backend = "%s";
inline constexpr bool software = %s;
inline void Apply() {
    g_Config.iCpuCore = (int)CPUCore::INTERPRETER;
    g_Config.bSoftwareRendering = software;
#if PPSSPP_PLATFORM(WINDOWS)
    // Software rendering still needs a host presentation API in the desktop app.
    g_Config.iGPUBackend = (int)GPUBackend::DIRECT3D11;
#endif
}
}
''' % (backend, 'true' if software else 'false')).encode()

    name = 'headless/Headless.cpp'
    text = files[name].decode()
    text = replace_once(text, '#include "GPU/GPUCommon.h"',
                        '#include "GPU/GPUCommon.h"\n#include "' + HEADER + '"')
    text = replace_once(text, '\tcmdLineOptions.ApplyToConfig();', '''\tcmdLineOptions.ApplyToConfig();
    // A diagnostic CLI cannot silently select a different implementation.
    if (g_Config.bSoftwareRendering != NativeXmbFrame::software ||
        (!NativeXmbFrame::software && g_Config.iGPUBackend != (int)GPUBackend::DIRECT3D11) ||
        cmdLineOptions.nullGraphics.value_or(false) ||
        (cmdLineOptions.cpuCore.has_value() && cmdLineOptions.cpuCore.value() != CPUCore::INTERPRETER)) {
        return 2;
    }
    NativeXmbFrame::Apply();''')
    text = replace_once(text, '\tGPUCore gpuCore = GPUCORE_SOFTWARE;',
                        '\tcpuCore = CPUCore::INTERPRETER;\n\tGPUCore gpuCore = GPUCORE_SOFTWARE;')
    files[name] = text.encode()

    name = 'Windows/main.cpp'
    text = files[name].decode()
    text = replace_once(text, '#include "Core/Config.h"',
                        '#include "Core/Config.h"\n#include "' + HEADER + '"')
    text = replace_once(text,
        '\tNativeInit((int)args.size(), args.data(), cmdLineOptions, "", "", nullptr);',
        '\tNativeInit((int)args.size(), args.data(), cmdLineOptions, "", "", nullptr);\n'
        '\tNativeXmbFrame::Apply();')
    text = replace_once(text,
        'static GraphicsContext *CreateGraphicsContext(GPUBackend backend, std::string **deviceName) {',
        'static GraphicsContext *CreateGraphicsContext(GPUBackend backend, std::string **deviceName) {\n'
        '\tNativeXmbFrame::Apply();\n\tbackend = GPUBackend::DIRECT3D11;')
    files[name] = text.encode()

    name = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    text = files[name].decode()
    text = replace_once(text, '#include "Core/Reporting.h"',
                        '#include "Core/Reporting.h"\n#include "GPU/GPUCommon.h"\n#include "' + HEADER + '"\n' + QUERY)
    text = replace_once(text, '\tmap["cpu.status"] = &WebSocketCPUStatus;',
                        '\tmap["native.xmb.frame.profile"] = &NativeXmbFrameProfile;\n'
                        '\tmap["cpu.status"] = &WebSocketCPUStatus;')
    files[name] = text.encode()
    return files


QUERY = '''
static void NativeXmbFrameProfile(DebuggerRequest &req) {
    auto &j = req.Respond();
    j.writeString("profile", NativeXmbFrame::profile);
    j.writeString("backend", NativeXmbFrame::backend);
    j.writeBool("software", g_Config.bSoftwareRendering);
    j.writeInt("configuredGpuBackend", g_Config.iGPUBackend);
    j.writeInt("configuredCpuCore", g_Config.iCpuCore);
    j.writeInt("actualCpuCore", (int)PSP_CoreParameter().cpuCore);
    std::string primary, full;
    if (gpu) gpu->GetReportingInfo(primary, full);
    j.writeString("device", primary);
    j.writeString("deviceDetails", full);
    j.writeBool("buildSelected", true);
}
'''
