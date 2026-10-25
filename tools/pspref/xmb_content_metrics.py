# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in, bounded headless framebuffer-content and run-loop observations.

Host diagnostics only. A changed displayed RGB image does not establish a
host present, semantic UI response, original hardware cadence or audio timing.
"""
from xmb_native_leaf import replace_once

PROFILE='headless-content-observation-v1'
HEADER='Core/MIPS/NativeXmbContent.h'

TRACKER=r'''// PSPRecomp host-only diagnostic; GPL-3.0-only.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
namespace NativeXmbContent {
// Keep the comparator independent of renderer, pixel format and host ABI.
// All RGB bytes participate; alpha and stride padding are not displayed RGB.
struct Tracker {
    std::vector<uint8_t> previous;
    bool valid=false;
    void Missing() { valid=false; }
    int Compare(const uint8_t *rgb, size_t stride, uint64_t &fingerprint) {
        if (previous.empty()) previous.resize(480*272*3);
        int changed=valid ? 0 : -1;
        fingerprint=14695981039346656037ull;
        for (size_t y=0;y<272;++y) {
            const uint8_t *row=rgb+y*stride;
            uint8_t *old=previous.data()+y*480*3;
            for (size_t x=0;x<480;++x) {
                if (valid && std::memcmp(old+x*3,row+x*3,3)!=0) ++changed;
                for (size_t c=0;c<3;++c) {
                    uint8_t v=row[x*3+c];
                    fingerprint=(fingerprint^v)*1099511628211ull;
                    old[x*3+c]=v;
                }
            }
        }
        valid=true;
        return changed;
    }
};
}
'''

HEADER_TEXT=TRACKER+r'''
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "Common/Data/Format/JSONWriter.h"
#include "Common/File/FileUtil.h"
#include "Core/CoreTiming.h"
#include "Core/HW/Display.h"
#include "Core/HLE/sceCtrl.h"
#include "Core/Screenshot.h"
#include "GPU/GPUCommon.h"
namespace NativeXmbContent {
inline uint64_t Ns() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Row {
    uint64_t hostNs=0, guestUs=0, observeNs=0, fingerprint=0;
    uint32_t vblanks=0, flips=0, buttons=0, clockHz=0;
    int changed=-2;  // -2 unavailable; -1 first image after startup or a gap.
};
struct Report {
    std::string path;
    std::vector<Row> rows;
    Tracker tracker;
    uint64_t loopNs=0, housekeepingNs=0, loopCalls=0, overflow=0;
    Report() {
        const char *value=std::getenv("PSPRECOMP_XMB_CONTENT_REPORT");
        if (value && *value) { path=value; rows.reserve(4096); }
    }
    bool Enabled() const { return !path.empty(); }
    void Boundary() {
        if (!Enabled()) return;
        if (rows.size()==4096) { ++overflow; return; }
        Row r; r.hostNs=Ns(); r.guestUs=(uint64_t)CoreTiming::PeekGlobalTimeUs();
        r.clockHz=CoreTiming::GetClockFrequencyHz(); r.buttons=__CtrlPeekButtons();
        r.vblanks=__DisplayGetNumVblanks(); r.flips=__DisplayGetFlipCount();
        GPUDebugBuffer buffer;
        if (gpu && gpu->GetCurrentFramebuffer(buffer,GPU_DBG_FRAMEBUF_DISPLAY,1) &&
            buffer.GetStride()>=480 && buffer.GetStride()<=2048 &&
            buffer.GetHeight()>=272 && buffer.GetHeight()<=2048) {
            uint32_t w=buffer.GetStride(),h=buffer.GetHeight(); uint8_t *temporary=nullptr;
            const uint8_t *rgb=ConvertBufferToScreenshot(buffer,false,temporary,w,h);
            if (rgb && w>=480 && h>=272) r.changed=tracker.Compare(rgb,(size_t)w*3,r.fingerprint);
            else tracker.Missing();
            delete[] temporary;
        } else tracker.Missing();
        r.observeNs=Ns()-r.hostNs; rows.push_back(r);
    }
    bool Write() const {
        if (!Enabled()) return true;
        json::JsonWriter j;
        j.begin(); j.writeString("schema","psprecomp.xmb-content-observations.v1");
        j.writeString("kind","Headless displayed RGB changes; not host presents or semantic input latency");
        j.writeString("phaseScope","Run-loop wall time after the first render boundary; excludes initial debugger wait/startup");
        j.writeUint("capacity",4096); j.writeFloat("overflow",(double)overflow);
        j.writeFloat("loopNs",(double)loopNs); j.writeFloat("loopCalls",(double)loopCalls);
        j.writeFloat("housekeepingNs",(double)housekeepingNs); j.pushArray("rows");
        for (const auto &r:rows) {
            j.pushDict(); j.writeFloat("hostNs",(double)r.hostNs); j.writeFloat("guestUs",(double)r.guestUs);
            j.writeFloat("observeNs",(double)r.observeNs); j.writeUint("clockHz",r.clockHz);
            j.writeUint("buttons",r.buttons); j.writeUint("vblanks",r.vblanks); j.writeUint("flips",r.flips);
            j.writeInt("changedPixels",r.changed);
            char hex[17]; std::snprintf(hex,sizeof(hex),"%016llx",(unsigned long long)r.fingerprint);
            j.writeString("rgbFingerprintFNV1a64",hex); j.pop();
        }
        j.pop(); j.end();
        FILE *file=File::OpenCFile(Path(path),"wb");
        if (!file) return false;
        const auto text=j.str();
        bool ok=std::fwrite(text.data(),1,text.size(),file)==text.size();
        return std::fclose(file)==0 && ok;
    }
};
}
'''


def render(files):
    """Adapt only the existing headless loop, leaving CPU/guest behavior intact."""
    name='headless/Headless.cpp'; text=files[name].decode()
    text=replace_once(text,'#include "Core/MIPS/NativeXmbLive.h"',
        '#include "Core/MIPS/NativeXmbLive.h"\n#include "Core/MIPS/NativeXmbContent.h"')
    text=replace_once(text,'\t// --frame-stats:',
        '\tNativeXmbContent::Report contentReport;\n\t// --frame-stats:')
    text=replace_once(text,'\t\tPSP_RunLoopFor(blockTicks);',
        '\t\tconst uint64_t loopStart=contentReport.Enabled() && !contentReport.rows.empty() ? NativeXmbContent::Ns() : 0;\n'
        '\t\tPSP_RunLoopFor(blockTicks);\n'
        '\t\tif (loopStart) { contentReport.loopNs+=NativeXmbContent::Ns()-loopStart; ++contentReport.loopCalls; }')
    text=replace_once(text,'\t\t\tNativeXmbLive::FrameEnd();',
        '\t\t\tcontentReport.Boundary();\n\t\t\tNativeXmbLive::FrameEnd();\n'
        '\t\t\tconst uint64_t housekeepingStart=contentReport.Enabled() ? NativeXmbContent::Ns() : 0;')
    anchor='\t\t}\n\t\t// Without a debugger nothing can resume a stop,'
    text=replace_once(text,anchor,
        '\t\t\tif (contentReport.Enabled()) contentReport.housekeepingNs+=NativeXmbContent::Ns()-housekeepingStart;\n'+anchor)
    text=replace_once(text,'\n\tPSP_Shutdown(true);\n',
        '\n\tif (!contentReport.Write()) passed=false;\n\tPSP_Shutdown(true);\n')
    return {name:text.encode(),HEADER:HEADER_TEXT.encode()}
