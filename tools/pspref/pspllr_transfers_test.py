# SPDX-License-Identifier: GPL-3.0-only
"""Compile actual old/new upload jobs against a bounded recording Draw API.

This checks byte ranges, cache lifetime and fallback behavior, not D3D driver
correctness or LLE agreement. Real D3D11 game captures are a separate gate.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_transfers import apply
from xmb_build import git

PREAMBLE = r'''
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
using u8=uint8_t; using u16=uint16_t; using u32=uint32_t;
using u16_le=uint16_t; using u32_le=uint32_t;
void Require(bool ok,const char *what) { if(!ok) throw std::runtime_error(what); }
uint64_t XXH3_64bits(const void *p,size_t n) {
    auto b=(const uint8_t*)p; uint64_t h=1469598103934665603ull;
    for(size_t i=0;i<n;++i) h=(h^b[i])*1099511628211ull; return h;
}
struct XXH3_state_t { std::vector<uint8_t> bytes; };
XXH3_state_t *XXH3_createState(){return new XXH3_state_t;}
void XXH3_64bits_reset(XXH3_state_t *s){s->bytes.clear();}
void XXH3_64bits_update(XXH3_state_t *s,const void *p,size_t n) {
    auto b=(const uint8_t*)p;s->bytes.insert(s->bytes.end(),b,b+n);
}
uint64_t XXH3_64bits_digest(XXH3_state_t *s){return XXH3_64bits(s->bytes.data(),s->bytes.size());}
void XXH3_freeState(XXH3_state_t *s){delete s;}
enum GEBufferFormat {GE_FORMAT_565,GE_FORMAT_5551,GE_FORMAT_4444,GE_FORMAT_8888,
    GE_FORMAT_DEPTH16,GE_FORMAT_INVALID,GE_FORMAT_CLUT8};
int BufferFormatBytesPerPixel(GEBufferFormat f){return f==GE_FORMAT_8888?4:2;}
// Unchanged conversion functions are explicit doubles. Assertions cover the
// selected callback/fallback and its output agreement, not converter semantics.
void ConvertRGB565ToBGR565(u16 *d,const u16 *s,int w){std::memcpy(d,s,w*2);}
void ConvertRGB565ToBGRA8888(u32 *d,const u16 *s,int w){for(int i=0;i<w;++i)d[i]=s[i]|0x11000000;}
void ConvertRGB565ToRGBA8888(u32 *d,const u16 *s,int w){for(int i=0;i<w;++i)d[i]=s[i]|0x22000000;}
void ConvertRGBA5551ToBGRA8888(u32 *d,const u16 *s,int w){for(int i=0;i<w;++i)d[i]=s[i]|0x33000000;}
void ConvertRGBA5551ToRGBA8888(u32 *d,const u16 *s,int w){for(int i=0;i<w;++i)d[i]=s[i]|0x44000000;}
void ConvertRGBA4444ToBGRA8888(u32 *d,const u16 *s,int w){for(int i=0;i<w;++i)d[i]=s[i]|0x55000000;}
void ConvertRGBA4444ToRGBA8888(u32 *d,const u16 *s,int w){for(int i=0;i<w;++i)d[i]=s[i]|0x66000000;}
void ConvertRGBA8888ToBGRA8888(u32 *d,const u32 *s,int w){std::memcpy(d,s,w*4);}
enum GPUCore {GPUCORE_GLES=0,GPUCORE_SOFTWARE=1,GPUCORE_DIRECTX11=3,
    GPUCORE_VULKAN=4,GPUCORE_NULL=5,GPUCORE_METAL=6};
struct Parameter {GPUCore gpuCore=GPUCORE_DIRECTX11;} parameter;
Parameter &PSP_CoreParameter(){return parameter;}
namespace Draw {
enum class DataFormat {UNDEFINED,R8G8B8A8_UNORM,R16_UNORM,R8_UNORM,
    B5G6R5_UNORM_PACK16,R5G6B5_UNORM_PACK16,B8G8R8A8_UNORM};
enum {FMT_TEXTURE=2}; enum class TextureType {LINEAR2D}; enum class TextureSwizzle {DEFAULT};
int Bpp(DataFormat f){return f==DataFormat::R8_UNORM?1:
    f==DataFormat::R8G8B8A8_UNORM||f==DataFormat::B8G8R8A8_UNORM?4:2;}
using TextureCallback=std::function<bool(uint8_t*,const uint8_t*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t)>;
struct TextureDesc {TextureType type;DataFormat format;int width,height,depth,mipLevels;
    bool generateMips;TextureSwizzle swizzle;const char *tag;
    std::vector<const uint8_t*> initData;TextureCallback initDataCallback;};
struct TextureRegionUpdate {int x,y,w,h;const uint8_t *data;int byteStride;};
struct Texture {
    int w,h;DataFormat format;std::vector<uint8_t> bytes;
    int Width()const{return w;}int Height()const{return h;}DataFormat Format()const{return format;}
};
struct Context {
    int frame=0,creates=0,levels=0,regions=0,callbacks=0;bool fail=false;
    std::vector<std::unique_ptr<Texture>> owned;
    int GetFrameCount(){return frame;}
    int GetDataFormatSupport(DataFormat){return 0;}
    void Fill(Texture *t,const uint8_t *p,TextureCallback cb) {
        int pitch=t->w*Bpp(t->format);++callbacks;
        if(!cb(t->bytes.data(),p,t->w,t->h,1,pitch,pitch*t->h))
            std::memcpy(t->bytes.data(),p,pitch*t->h);
    }
    Texture *CreateTexture(const TextureDesc &d) {
        ++creates;if(fail){fail=false;return nullptr;}
        owned.emplace_back(new Texture{d.width,d.height,d.format,
            std::vector<uint8_t>(d.width*d.height*Bpp(d.format),0xcd)});
        auto t=owned.back().get();
        if(d.initDataCallback)Fill(t,d.initData.at(0),d.initDataCallback);
        else if(!d.initData.empty())std::memcpy(t->bytes.data(),d.initData[0],t->bytes.size());
        return t;
    }
    void UpdateTextureLevels(Texture *t,const uint8_t **p,TextureCallback cb,int levelsCount) {
        Require(levelsCount==1,"mip count");++levels;Fill(t,p[0],cb);
    }
    void UpdateTextureRegions(Texture *t,int level,const TextureRegionUpdate *r,int n) {
        Require(level==0&&n==1,"region count");++regions;
        Require(r->x==0&&r->y==0&&r->w==t->w&&r->h==t->h,"full image bounds");
        int row=r->w*Bpp(t->format),pitch=r->byteStride?r->byteStride:row;
        Require(pitch>=row,"source pitch");
        for(int y=0;y<r->h;++y)std::memcpy(t->bytes.data()+row*y,r->data+pitch*y,row);
    }
};
}
struct Statistics {struct {int numCachedUploads=0,numUploads=0;} perFrame;} gpuStats;
namespace Log {enum {G3D};}
#define ERROR_LOG(...) ((void)0)
'''

CLASS = r'''
class FramebufferManagerCommon {
public:
    Draw::Context *draw_;
    struct Entry {Draw::Texture *tex;uint64_t contentsHash;int frameNumber;};
    using DrawPixelsEntry=Entry;
    std::vector<Entry> drawPixelsCache_;
    explicit FramebufferManagerCommon(Draw::Context *d):draw_(d){}
    Draw::Texture *MakePixelTexture(const u8*,GEBufferFormat,int,int,int);
};
'''

CASES = r'''
int main(int argc,char **argv) {try {
    Require(argc==2,"mode");bool raw=std::string(argv[1])=="raw";
    int calls=0,direct=0,fallback=0;
    for(int backend:{0,1,3,4,5,6})for(auto format:{GE_FORMAT_8888,GE_FORMAT_565,GE_FORMAT_5551,GE_FORMAT_4444,GE_FORMAT_DEPTH16}) {
        if(raw&&format!=GE_FORMAT_8888)continue;
        parameter.gpuCore=(GPUCore)backend;
        Draw::Context a,b;
        Original::FramebufferManagerCommon old(&a);Candidate::FramebufferManagerCommon changed(&b);
        std::vector<uint8_t> source(8192);
        auto check=[&](int frame,int width,int height,int stride,bool mutate,bool fail) {
            a.frame=b.frame=frame;a.fail=b.fail=fail;
            if(mutate)for(size_t j=0;j<source.size();++j)source[j]=(uint8_t)(j*17+frame*13+calls);
            gpuStats={};auto x=old.MakePixelTexture(source.data(),format,stride,width,height);auto sa=gpuStats;
            gpuStats={};auto y=changed.MakePixelTexture(source.data(),format,stride,width,height);auto sb=gpuStats;
            Require(bool(x)==bool(y),"create failure result");
            Require(a.creates==b.creates,"cache retirement/reuse");
            Require(sa.perFrame.numCachedUploads==sb.perFrame.numCachedUploads&&sa.perFrame.numUploads==sb.perFrame.numUploads,"upload statistics");
            if(x){
                Require(x->Width()==y->Width()&&x->Height()==y->Height()&&x->Format()==y->Format(),"texture identity");
                Require(x->bytes==y->bytes,"image bytes/padding");
                if(format==GE_FORMAT_8888)for(int row=0;row<height;++row)
                    Require(std::memcmp(y->bytes.data()+row*width*4,source.data()+row*stride*4,width*4)==0,"reference row bytes");
            }
            ++calls;
        };
        check(0,7,3,7,true,false);check(0,7,3,7,false,false);
        // Padding bytes must not leak into later image rows. Repeated hashes
        // still hit the same cache; changed sources may only reuse retired entries.
        check(1,7,3,11,true,false);check(1,7,3,11,false,false);
        check(2,7,3,11,true,false);check(3,7,3,11,true,false);
        check(4,7,3,11,true,false);check(5,7,3,11,true,false);
        check(6,9,2,12,true,false);check(7,9,2,12,false,false);
        old.drawPixelsCache_.clear();changed.drawPixelsCache_.clear();
        check(8,9,2,12,true,true);check(9,9,2,12,true,false);
        // Unsupported undersized pitch remains on the original callback path.
        if(!raw)check(10,9,2,7,true,false);
        if(backend==3&&format==GE_FORMAT_8888){Require(b.regions>0&&b.callbacks==(raw?0:1),"direct path selected");direct+=b.regions;}
        else {Require(b.regions==0&&b.levels==a.levels&&b.callbacks==a.callbacks,"portable/format fallback");fallback+=b.callbacks;}
    }
    Require(direct>0&&fallback>0,"both paths exercised");
    std::cout<<"calls="<<calls<<" direct="<<direct<<" fallback="<<fallback<<"\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}}
'''


class CompiledTransferTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        if not root:
            raise unittest.SkipTest('Set pinned PSPLLR_ENTRY_DONOR_ROOT and an MSVC developer environment')
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-transfers-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        root = Path(root)
        name = 'GPU/Common/FramebufferManagerCommon.cpp'
        old = git(root, 'show', 'HEAD:' + name) + '\n'
        new = apply({}, root)[name].decode()
        cls.compile('normal', old, new)
        # An actual bad row-pitch mutation must be detected by the same cases.
        bad = new.replace('srcPixels, srcStrideInBytes};', 'srcPixels, widthInBytes};')
        if bad == new:
            raise AssertionError('Missing rejection-control anchor')
        cls.compile('bad-pitch', old, bad)

    @classmethod
    def compile(cls, name, old, new):
        start = 'Draw::Texture *FramebufferManagerCommon::MakePixelTexture('
        text = PREAMBLE + '\nnamespace Original {\n' + CLASS + definition(old, start) + '\n}\n'
        text += 'namespace Candidate {\n' + CLASS + definition(new, start) + '\n}\n' + CASES
        cpp = cls.folder/(name+'.cpp')
        cpp.write_text(text, encoding='utf-8')
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/Od',
            str(cpp), '/Fe'+str(cls.folder/(name+'.exe')), '/Fo'+str(cls.folder/(name+'.obj'))],
            cwd=cls.folder, capture_output=True, text=True, timeout=60,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)

    def run_case(self, exe, mode):
        return subprocess.run([str(self.folder/(exe+'.exe')), mode], capture_output=True,
            text=True, timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def test_raw_rows_padding_cache_and_retirement(self):
        result = self.run_case('normal', 'raw')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('calls=72 ', result.stdout)

    def test_formats_other_backends_and_creation_failure(self):
        result = self.run_case('normal', 'fallback')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('calls=390 ', result.stdout)

    def test_wrong_pitch_is_rejected(self):
        result = self.run_case('bad-pitch', 'raw')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('image bytes/padding', result.stderr)


if __name__ == '__main__':
    unittest.main()
