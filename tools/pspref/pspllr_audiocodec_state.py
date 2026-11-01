# SPDX-License-Identifier: GPL-3.0-only
"""Retain reached ATRAC decoder inputs for current-build restoration."""
from xmb_build import git
from xmb_native_leaf import replace_once

POLICY = 'pspllr-audiocodec-state-v1'
HEADER = 'Core/HLE/PspllrAudiocodecState.h'

CPP = r'''// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>
#include "Common/Serialize/SerializeFuncs.h"
#include "Common/Serialize/SerializeMap.h"
#include "Core/HW/SimpleAudioDec.h"

namespace PspllrAudiocodecState {
inline bool Tracked(int type) { return type == PSP_CODEC_AT3 || type == PSP_CODEC_AT3PLUS; }
struct Frame {
    std::vector<uint8_t> input;
    int outputChannels=2, requestedSamples=0, consumed=0, produced=0, error=0;
    bool succeeded=false;
    void DoState(PointerWrap &p) {
        Do(p,input); Do(p,outputChannels); Do(p,requestedSamples);
        Do(p,consumed); Do(p,produced); Do(p,error); Do(p,succeeded);
    }
    bool Valid() const {
        return !input.empty() && input.size() <= 0x1000 &&
            (outputChannels == 1 || outputChannels == 2) &&
            requestedSamples >= 0 && requestedSamples <= 4096 &&
            consumed >= 0 && consumed <= (int)input.size() && produced >= 0 && produced <= 4096;
    }
};
struct Record {
    int type=0, rate=44100, channels=2, blockAlign=0;
    std::vector<uint8_t> extra;
    std::vector<Frame> frames;
    void DoState(PointerWrap &p) {
        Do(p,type); Do(p,rate); Do(p,channels); Do(p,blockAlign); Do(p,extra); Do(p,frames);
    }
    bool Valid() const {
        if (!Tracked(type) || rate <= 0 || rate > 192000 || channels < 1 || channels > 2 ||
                blockAlign < 0 || blockAlign > 0x1000 || extra.size() > 14) return false;
        for (const auto &f:frames) if (!f.Valid()) return false;
        return true;
    }
};
inline std::map<uint32_t,Record> records;
inline void Erase(uint32_t ctx) { records.erase(ctx); }
inline void Clear() { records.clear(); }
inline void Begin(uint32_t ctx,int type,int rate,int channels,int blockAlign,
        const uint8_t *extra=nullptr,size_t extraBytes=0) {
    Erase(ctx);
    if (!Tracked(type)) return;
    Record r; r.type=type; r.rate=rate; r.channels=channels; r.blockAlign=blockAlign;
    if (extraBytes) r.extra.assign(extra,extra+extraBytes);
    records.emplace(ctx,std::move(r));
}
inline bool Decode(uint32_t ctx,AudioDecoder &decoder,const uint8_t *input,int bytes,
        int *consumed,int channels,int16_t *pcm,int *samples) {
    auto record=records.find(ctx);
    if (record==records.end()) return decoder.Decode(input,bytes,consumed,channels,pcm,samples);
    // Capture before Decode: a caller's output can alias its compressed input.
    Frame f; f.input.assign(input,input+bytes); f.outputChannels=channels; f.requestedSamples=*samples;
    const bool ok=decoder.Decode(input,bytes,consumed,channels,pcm,samples);
    f.succeeded=ok; f.consumed=*consumed; f.produced=*samples; f.error=decoder.LastError();
    record->second.frames.push_back(std::move(f));
    return ok;
}
inline void DoState(PointerWrap &p,std::map<uint32_t,AudioDecoder *> &decoders,
        std::map<uint32_t,int> &frameBytes) {
    if (p.mode != PointerWrap::MODE_READ) { Do(p,records); return; }
    std::map<uint32_t,Record> saved;
    Do(p,saved);
    if (p.Failed()) return;
    size_t expected=0;
    for (const auto &entry:decoders) if (Tracked(entry.second->GetAudioType())) ++expected;
    if (saved.size()!=expected) { p.SetError(p.ERROR_FAILURE); return; }
    std::map<uint32_t,std::unique_ptr<AudioDecoder>> restored;
    for (const auto &[ctx,r]:saved) {
        auto current=decoders.find(ctx);
        if (!r.Valid() || current==decoders.end() || current->second->GetAudioType()!=r.type) {
            p.SetError(p.ERROR_FAILURE); return;
        }
        std::unique_ptr<AudioDecoder> decoder(CreateAudioDecoder((PSPAudioType)r.type,r.rate,
            r.channels,r.blockAlign,r.extra.data(),r.extra.size()));
        if (!decoder) { p.SetError(p.ERROR_FAILURE); return; }
        decoder->SetCtxPtr(ctx);
        std::array<int16_t,8192> scratch{};
        for (const auto &f:r.frames) {
            int consumed=0,samples=f.requestedSamples;
            const bool ok=decoder->Decode(f.input.data(),(int)f.input.size(),&consumed,
                f.outputChannels,scratch.data(),&samples);
            if (ok!=f.succeeded || consumed!=f.consumed || samples!=f.produced || decoder->LastError()!=f.error) {
                p.SetError(p.ERROR_FAILURE); return;
            }
        }
        restored.emplace(ctx,std::move(decoder));
    }
    for (auto &[ctx,decoder]:restored) {
        delete decoders.at(ctx);
        decoders.at(ctx)=decoder.release();
        // mpeg.prx late-binds the size. Leaving the freshly recreated zero here
        // would make the next ordinary Decode throw the restored decoder away.
        frameBytes[ctx]=saved.at(ctx).blockAlign;
    }
    records=std::move(saved);
}
}
'''

STATE = r'''void __sceAudiocodecDoState(PointerWrap &p) {
    auto section=p.Section("AudioList",4,4);
    if (!section) return;
    int count=(int)g_audioDecoderContexts.size();
    Do(p,count);
    if (p.Failed()) return;
    if (p.mode==PointerWrap::MODE_READ) {
        if (count<0 || !p.CheckRead((size_t)count*8)) { p.SetError(p.ERROR_FAILURE); return; }
        clearDecoders();
        oldStateLoaded=false;
        for (int i=0;i<count;++i) {
            int codec=0; uint32_t ctx=0;
            Do(p,codec); Do(p,ctx);
            if (p.Failed() || !IsValidCodec((PSPAudioType)codec) ||
                    !Memory::IsValidRange(ctx,sizeof(SceAudiocodecCodec)) || findDecoder(ctx)) {
                p.SetError(p.ERROR_FAILURE); return;
            }
            CreateDecoderForContext(ctx,(PSPAudioType)codec);
        }
    } else {
        for (const auto &[ctx,decoder]:g_audioDecoderContexts) {
            int codec=decoder->GetAudioType(); uint32_t address=ctx;
            Do(p,codec); Do(p,address);
        }
    }
    Do(p,g_primingFrames);
    PspllrAudiocodecState::DoState(p,g_audioDecoderContexts,g_at3PlusFrameBytes);
}
'''


def apply(files, root):
    files=dict(files)
    name='Core/HLE/sceAudiocodec.cpp'
    text=files[name].decode() if name in files else git(root,'show','HEAD:'+name)
    text=replace_once(text,'#include "ext/at3_standalone/at3_decoders.h"',
        '#include "ext/at3_standalone/at3_decoders.h"\n#include "'+HEADER+'"')
    text=replace_once(text,'static bool removeDecoder(u32 ctxPtr) {',
        'static bool removeDecoder(u32 ctxPtr) {\n\tPspllrAudiocodecState::Erase(ctxPtr);')
    text=replace_once(text,'\tg_audioDecoderContexts.clear();',
        '\tg_audioDecoderContexts.clear();\n\tPspllrAudiocodecState::Clear();')
    text=replace_once(text,
        'AudioDecoder *decoder = CreateAudioDecoder(audioType, sampleRate, channels, bytesPerFrame, extraData, sizeof(extraData));',
        'AudioDecoder *decoder = CreateAudioDecoder(audioType, sampleRate, channels, bytesPerFrame, extraData, sizeof(extraData));\n'
        '\tPspllrAudiocodecState::Begin(ctxPtr,audioType,sampleRate,channels,bytesPerFrame,extraData,sizeof(extraData));')
    text=replace_once(text,'decoder = CreateAudioDecoder(audioType, 44100, channels, bytesPerFrame);',
        'decoder = CreateAudioDecoder(audioType, 44100, channels, bytesPerFrame);\n'
        '\t\t\tPspllrAudiocodecState::Begin(ctxPtr,audioType,44100,channels,bytesPerFrame);')
    text=replace_once(text,'decoder->Decode(inBuf, bytesPerFrame, &inDataConsumed, outputChannels, outBuf, &outSamples)',
        'PspllrAudiocodecState::Decode(ctxPtr,*decoder,inBuf,bytesPerFrame,&inDataConsumed,outputChannels,outBuf,&outSamples)')
    marker='void __sceAudiocodecDoState(PointerWrap &p)'
    start=text.index(marker)
    if 'p.Section("AudioList", 0, 3)' not in text[start:] or 'if (s >= 3)' not in text[start:]:
        raise ValueError('Expected pinned AudioList3 state body')
    files[name]=(text[:start]+STATE).encode()
    files[HEADER]=CPP.encode()
    return files
