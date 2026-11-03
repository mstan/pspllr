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
from pspllr_transfers import apply, apply_pixel_identity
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
ENTRY_DEFINITION
class FramebufferManagerCommon {
public:
    Draw::Context *draw_;
    std::vector<DrawPixelsEntry> drawPixelsCache_;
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

FORMAT_CASES = r'''
int main(int argc,char **argv){try {
 Require(argc==2,"format case mode");
 const bool retired=std::string(argv[1])=="retired";
 parameter.gpuCore=GPUCORE_DIRECTX11;
 Draw::Context d;Candidate::FramebufferManagerCommon m(&d);
 // Identical sixteen source bytes, dimensions and destination texture format.
 // 5551 gives RGBA ff0000ff; 4444 gives ff110088. The cache cannot share them.
 const u16 pixels[8]={0x801f,0x801f,0x801f,0x801f,0x801f,0x801f,0x801f,0x801f};
 auto image=[&](Draw::Texture *t,u32 expected){
  Require(t&&t->Format()==Draw::DataFormat::R8G8B8A8_UNORM&&t->bytes.size()==32,"RGBA texture");
  for(int i=0;i<8;++i){u32 p;std::memcpy(&p,t->bytes.data()+i*4,4);
   Require(p==expected,"source-format color");}
 };
 auto upload=[&](int frame,GEBufferFormat format){
  d.frame=frame;gpuStats={};
  return m.MakePixelTexture((const u8*)pixels,format,4,4,2);
 };
 auto first=upload(0,GE_FORMAT_5551);image(first,0xff0000ffu);
 auto firstBytes=first->bytes;
 Require(upload(0,GE_FORMAT_5551)==first&&d.creates==1&&d.callbacks==1&&
  gpuStats.perFrame.numCachedUploads==1,"same-format reuse");
 if(retired){
  auto replacement=upload(4,GE_FORMAT_4444);image(replacement,0x880011ffu);
  Require(replacement==first&&d.creates==1&&d.levels==1,"three-frame retired overwrite");
  Require(upload(4,GE_FORMAT_4444)==replacement&&d.creates==1&&d.callbacks==2&&
   gpuStats.perFrame.numCachedUploads==1,"retired entry source-format refresh");
  auto back=upload(4,GE_FORMAT_5551);image(back,0xff0000ffu);
  Require(back!=replacement&&d.creates==2&&replacement->bytes!=back->bytes,"retired format inverse");
  Require(upload(4,GE_FORMAT_5551)==back&&d.callbacks==3&&
   gpuStats.perFrame.numCachedUploads==1,"inverse same-format reuse");
 }else{
  auto second=upload(0,GE_FORMAT_4444);image(second,0x880011ffu);
  Require(second!=first&&d.creates==2&&first->bytes==firstBytes,"live cross-format separation");
  Require(upload(0,GE_FORMAT_4444)==second&&d.creates==2&&d.callbacks==2&&
   gpuStats.perFrame.numCachedUploads==1,"4444 same-format reuse");
  auto back=upload(0,GE_FORMAT_5551);image(back,0xff0000ffu);
  Require(back==first&&d.creates==2&&d.callbacks==2&&first->bytes==firstBytes&&
   gpuStats.perFrame.numCachedUploads==1,"5551 format inverse");
 }
 std::cout<<"same16bytes 5551/4444,cache hits,retired refresh PASS\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}}
'''

# Reuse the recording texture API above. These are explicit interface/driver
# doubles; actual D3D11 execution and cost remain separate built-consumer gates.
FRAMEBUFFER_PREAMBLE = r'''
using UINT=unsigned;enum {DXGI_FORMAT_UNKNOWN,DXGI_FORMAT_R8G8B8A8_UNORM};
struct D3D11_BOX {UINT left,top,front,right,bottom,back;};
namespace Draw {
enum class InvalidationFlags {CACHED_RENDER_STATE};
enum class TextureBindFlags {VULKAN_BIND_ARRAY};
enum class RPAction {KEEP};struct RenderPassInfo {RPAction a,b,c;};
struct Framebuffer {int w=7,h=3,samples=0,layers=1;bool swapchain=false;std::vector<u8> bytes=std::vector<u8>(84,0xcd);
 int Width(){return w;}int Height(){return h;}int MultiSampleLevel(){return samples;}int Layers(){return layers;}bool IsSwapchain(){return swapchain;}};
struct Resource {Framebuffer *fb;};
struct ResourcePtr {std::shared_ptr<Resource> p;Resource *Get(){return p.get();}operator bool(){return bool(p);}};
struct D3D11Framebuffer:Framebuffer {ResourcePtr colorTex;int colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM;
 D3D11Framebuffer(){colorTex.p=std::make_shared<Resource>(Resource{this});}};
struct RecordingGPU {int uploads=0;void UpdateSubresource(Resource *r,UINT level,const D3D11_BOX *b,const void *p,UINT pitch,UINT depth){
 Require(level==0&&depth==0&&b->left==0&&b->top==0&&b->front==0&&b->back==1,"device region");++uploads;
 auto &f=*r->fb;for(UINT y=0;y<b->bottom;++y)std::memcpy(f.bytes.data()+y*f.w*4,(const u8*)p+y*pitch,b->right*4);
}};
struct FBContext:Context {
 Framebuffer *target=nullptr;Texture *bound=nullptr;int invalidates=0,draws=0;
 virtual bool UpdateFramebuffer(Framebuffer *framebuffer,DataFormat format,const TextureRegionUpdate &region) DEFAULT_UPDATE
 void BindFramebufferAsRenderTarget(Framebuffer *f,RenderPassInfo,const char*){target=f;}
 void SetScissorRect(int,int,int,int){}
 void BindTextures(int,int,Texture **t,TextureBindFlags){bound=*t;}
 void Invalidate(InvalidationFlags){++invalidates;}
};
struct D3D11DrawContext:FBContext {std::unique_ptr<RecordingGPU> context_=std::make_unique<RecordingGPU>();
 bool UpdateFramebuffer(Framebuffer*,DataFormat,const TextureRegionUpdate&) override;};
}
using Draw::InvalidationFlags;
enum RasterChannel {RASTER_COLOR,RASTER_DEPTH};
enum DrawTextureFlags {DRAWTEX_DEFAULT=0,DRAWTEX_NEAREST=1,DRAWTEX_LINEAR=2,DRAWTEX_TO_BACKBUFFER=4,DRAWTEX_DEPTH=8};
DrawTextureFlags operator|(DrawTextureFlags a,DrawTextureFlags b){return (DrawTextureFlags)((int)a|(int)b);}
enum {SCALE_LINEAR,ROTATION_LOCKED_HORIZONTAL,DIRTY_ALL_RENDER_STATE};
struct GlobalState {int dirty=0;void Dirty(int){++dirty;}} gstate_c;
struct FRect {float x=0,y=0,w=480,h=272;};
struct Layout {int iDisplayFilter=0;bool bIgnoreScreenInsets=false;};
struct Config {Layout GetDisplayLayoutConfig(int){return {};}} g_Config;
struct Display {int pixel_xres=480,pixel_yres=272;int GetDeviceOrientation(){return 0;}} g_display;
FRect GetScreenFrame(bool,int,int){return {};}
void CalculateDisplayOutputRect(Layout,FRect *r,float,float,FRect,int){*r={};}
struct TextureCache {int forgets=0;void ForgetLastTexture(){++forgets;}};
#define _dbg_assert_(...) ((void)0)
'''

FRAMEBUFFER_CLASS = CLASS.replace('Draw::Context *draw_;', '''Draw::FBContext *draw_;
    bool useBufferedRendering_=true,needBackBufferYSwap_=false;int pixelWidth_=480,pixelHeight_=272;
    TextureCache cache;TextureCache *textureCache_=&cache;
    void SetViewport2D(float,float,float,float){}
    void DrawPixels(struct VirtualFramebuffer*,int,int,const u8*,GEBufferFormat,int,int,int,RasterChannel,const char*);
    void DrawActiveTexture(float,float,float,float,float,float,float,float,float,float,int,int){
        ++draw_->draws;
        if(draw_->target&&draw_->bound&&draw_->target->bytes.size()==draw_->bound->bytes.size())
            draw_->target->bytes=draw_->bound->bytes;
    }''').replace('Draw::Context *d', 'Draw::FBContext *d')
FRAMEBUFFER_STRUCT = r'''
struct VirtualFramebuffer {Draw::Framebuffer *fbo;u32 fb_address=0;GEBufferFormat fb_format=GE_FORMAT_8888;
 int bufferWidth=7,bufferHeight=3,renderWidth=7,renderHeight=3,usageFlags=0;};
enum {FB_USAGE_COLOR_MIXED_DEPTH};
'''

FRAMEBUFFER_CASES = r'''
int main(){try {
 std::vector<u8> src(11*3*4);for(size_t i=0;i<src.size();++i)src[i]=(u8)(i*17+13);
 Draw::D3D11Framebuffer a,b;Draw::D3D11DrawContext da,db;
 Original::FramebufferManagerCommon old(&da);Candidate::FramebufferManagerCommon now(&db);
 Original::VirtualFramebuffer va{&a};Candidate::VirtualFramebuffer vb{&b};
 old.DrawPixels(&va,0,0,src.data(),GE_FORMAT_8888,11,7,3,RASTER_COLOR,"test");
 now.DrawPixels(&vb,0,0,src.data(),GE_FORMAT_8888,11,7,3,RASTER_COLOR,"test");
 Require(a.bytes==b.bytes,"direct RGBA/alpha/row pitch");Require(db.context_->uploads==1&&db.creates==0&&db.draws==0,"whole intermediate job removed");
 Require(da.draws==1&&da.creates==1,"original control reaches intermediate job");
 auto saved=b.bytes;std::fill(src.begin(),src.end(),0);Require(b.bytes==saved,"source snapshot ownership");
 Require(da.invalidates==db.invalidates&&old.cache.forgets==now.cache.forgets,"cache invalidation");
 // Every changed eligibility boundary must fall through to the real old body.
 for(int which=0;which<14;++which){
  Draw::D3D11Framebuffer fa,fb;Draw::D3D11DrawContext xa,xb;
  Original::FramebufferManagerCommon oa(&xa);Candidate::FramebufferManagerCommon ob(&xb);
  Original::VirtualFramebuffer v1{&fa};Candidate::VirtualFramebuffer v2{&fb};
  int x=0,y=0,w=7,h=3,pitch=11;auto fmt=GE_FORMAT_8888;auto channel=RASTER_COLOR;
  switch(which){case 0:v1.renderWidth=v2.renderWidth=14;break;case 1:v1.renderHeight=v2.renderHeight=6;break;
   case 2:x=1;break;case 3:y=1;break;case 4:w=6;break;case 5:h=2;break;
   case 6:fmt=GE_FORMAT_5551;break;case 7:v1.fb_format=v2.fb_format=GE_FORMAT_5551;break;
   case 8:fa.samples=fb.samples=1;break;case 9:fa.colorFormat=fb.colorFormat=DXGI_FORMAT_UNKNOWN;break;
   case 10:oa.useBufferedRendering_=ob.useBufferedRendering_=false;break;
   case 11:fmt=GE_FORMAT_DEPTH16;channel=RASTER_DEPTH;break;
   case 12:fa.colorTex.p.reset();fb.colorTex.p.reset();break;case 13:pitch=6;break;}
  oa.DrawPixels(&v1,x,y,src.data(),fmt,pitch,w,h,channel,"fallback");ob.DrawPixels(&v2,x,y,src.data(),fmt,pitch,w,h,channel,"fallback");
  Require(xb.context_->uploads==0&&xa.draws==xb.draws&&xa.creates==xb.creates&&fa.bytes==fb.bytes,"portable/geometry/format fallback");
 }
 Draw::FBContext portable;Draw::D3D11Framebuffer fp;Candidate::FramebufferManagerCommon mp(&portable);Candidate::VirtualFramebuffer vp{&fp};
 mp.DrawPixels(&vp,0,0,src.data(),GE_FORMAT_8888,11,7,3,RASTER_COLOR,"portable");Require(portable.draws==1,"universal default fallback");
 Draw::D3D11DrawContext low;Draw::D3D11Framebuffer fl;Draw::TextureRegionUpdate r{0,0,7,3,src.data(),44};
 for(int i=0;i<8;++i){auto bad=r;switch(i){case 0:bad.x=1;break;case 1:bad.y=1;break;case 2:bad.w=0;break;case 3:bad.h=0;break;case 4:bad.byteStride=27;break;case 5:bad.data=nullptr;break;case 6:bad.w=0x7fffffff;break;case 7:bad.h=4;break;}
  Require(!low.UpdateFramebuffer(&fl,Draw::DataFormat::R8G8B8A8_UNORM,bad),"backend range rejection");}
 Require(!low.UpdateFramebuffer(nullptr,Draw::DataFormat::R8G8B8A8_UNORM,r),"null framebuffer");
 Require(!low.UpdateFramebuffer(&fl,Draw::DataFormat::R16_UNORM,r)&&low.context_->uploads==0,"unsupported format no effects");
 fl.swapchain=true;Require(!low.UpdateFramebuffer(&fl,Draw::DataFormat::R8G8B8A8_UNORM,r),"swapchain rejected before cast");
 fl.swapchain=false;fl.layers=2;Require(!low.UpdateFramebuffer(&fl,Draw::DataFormat::R8G8B8A8_UNORM,r)&&low.context_->uploads==0,"array layers rejected");
 std::cout<<"direct RGBA,source lifetime,14 caller fallbacks,portable default,12 backend rejections PASS\n";return 0;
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
        material = apply({}, root)
        new = material[name].decode()
        entry_header = 'GPU/Common/FramebufferManagerCommon.h'
        cls.old_entry = definition(git(root, 'show', 'HEAD:' + entry_header), 'struct DrawPixelsEntry {') + ';'
        cls.new_entry = definition(material[entry_header].decode(), 'struct DrawPixelsEntry {') + ';'
        cls.compile('normal', old, new)
        # An actual bad row-pitch mutation must be detected by the same cases.
        bad = new.replace('srcPixels, srcStrideInBytes};', 'srcPixels, widthInBytes};')
        if bad == new:
            raise AssertionError('Missing rejection-control anchor')
        cls.compile('bad-pitch', old, bad)
        # Exercise the actual same-byte cache defect with adopted scalar color
        # conversions. Other converters, hashing and Draw remain named doubles.
        color_cpp = git(root, 'show', 'HEAD:Common/Data/Convert/ColorConv.cpp')
        color_h = git(root, 'show', 'HEAD:Common/Data/Convert/ColorConv.h')
        helpers = '\n'.join(definition(color_h, 'inline u8 ' + n + '(')
                            for n in ('Convert4To8', 'Convert5To8'))
        cls.format_preamble = PREAMBLE.replace(
            '// Unchanged conversion functions are explicit doubles.',
            '#undef _M_SSE\n' + helpers + '\n// Remaining converters are explicit doubles.')
        for n in ('ConvertRGBA5551ToRGBA8888', 'ConvertRGBA4444ToRGBA8888'):
            cls.format_preamble = cls.format_preamble.replace(
                definition(PREAMBLE, 'void ' + n + '('), definition(color_cpp, 'void ' + n + '('))
        cls.compile_format('format-current', new, cls.new_entry)
        # XMB selects only the common identity correction, without game upload
        # policy. Execute that emitted MakePixelTexture body as well.
        identity = apply_pixel_identity({}, root)
        identity_entry = definition(identity[entry_header].decode(), 'struct DrawPixelsEntry {') + ';'
        cls.compile_format('format-identity', identity[name].decode(), identity_entry)
        cls.compile_format('format-original', old, cls.old_entry)
        omitted = ' && iter.sourceFormat == srcPixelFormat'
        stale = '\t\titer.sourceFormat = srcPixelFormat;\n'
        if new.count(omitted) != 1 or new.count(stale) != 1:
            raise AssertionError('Missing source-format rejection-control anchors')
        cls.compile_format('format-omitted', new.replace(omitted, ''), cls.new_entry)
        cls.compile_format('format-stale', new.replace(stale, ''), cls.new_entry)
        # Compile actual caller, backend and universal-default bodies. Keep the
        # already-qualified MakePixelTexture body identical in both callers.
        header = material['Common/GPU/thin3d.h'].decode()
        backend = material['Common/GPU/D3D11/thin3d_d3d11.cpp'].decode()
        fallback = definition(header, '\tvirtual bool UpdateFramebuffer(')
        fallback = fallback[fallback.index('{'):]
        preamble = PREAMBLE.replace('struct Parameter {GPUCore gpuCore=GPUCORE_DIRECTX11;}',
            'struct Compat {struct Flags {struct {u32 address=0;} FixedFramebuffer;bool NearestFilteringOnFramebufferCreate=false;} f;Flags &flags(){return f;}};struct Parameter {GPUCore gpuCore=GPUCORE_DIRECTX11;Compat compat;}')
        preamble += FRAMEBUFFER_PREAMBLE.replace('DEFAULT_UPDATE', fallback)
        preamble += '\nnamespace Draw {\n' + definition(backend, 'bool D3D11DrawContext::UpdateFramebuffer(') + '\n}\n'
        start = 'void FramebufferManagerCommon::DrawPixels('
        for name, candidate in [('framebuffer', new), ('framebuffer-bad-pitch', new)]:
            text = preamble
            if name.endswith('bad-pitch'):
                text = text.replace('region.data, region.byteStride, 0);', 'region.data, region.w * 4, 0);')
            for namespace, source in [('Original', old), ('Candidate', candidate)]:
                text += '\nnamespace ' + namespace + ' {\n' + FRAMEBUFFER_STRUCT
                text += FRAMEBUFFER_CLASS.replace('ENTRY_DEFINITION', cls.new_entry)
                text += definition(new, 'Draw::Texture *FramebufferManagerCommon::MakePixelTexture(')
                text += definition(source, start) + '\n}\n'
            cls.compile_text(name, text + FRAMEBUFFER_CASES)

    @classmethod
    def compile(cls, name, old, new):
        start = 'Draw::Texture *FramebufferManagerCommon::MakePixelTexture('
        text = PREAMBLE + '\nnamespace Original {\n' + CLASS.replace('ENTRY_DEFINITION', cls.old_entry) + definition(old, start) + '\n}\n'
        text += 'namespace Candidate {\n' + CLASS.replace('ENTRY_DEFINITION', cls.new_entry) + definition(new, start) + '\n}\n' + CASES
        cls.compile_text(name, text)

    @classmethod
    def compile_format(cls, name, source, entry):
        start = 'Draw::Texture *FramebufferManagerCommon::MakePixelTexture('
        text = cls.format_preamble + '\nnamespace Candidate {\n' + CLASS.replace('ENTRY_DEFINITION', entry)
        cls.compile_text(name, text + definition(source, start) + '\n}\n' + FORMAT_CASES)

    @classmethod
    def compile_text(cls, name, text):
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

    def test_actual_source_format_colors_reuse_and_retired_refresh(self):
        for exe in ('format-current', 'format-identity'):
            for mode in ('cross', 'retired'):
                result = self.run_case(exe, mode)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('same16bytes 5551/4444,cache hits,retired refresh PASS', result.stdout)

    def test_original_and_omitted_format_key_reject_cross_format(self):
        for exe in ('format-original', 'format-omitted'):
            result = self.run_case(exe, 'cross')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('source-format color', result.stderr)

    def test_stale_retired_format_rejects_reuse(self):
        result = self.run_case('format-stale', 'retired')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('retired entry source-format refresh', result.stderr)

    def test_direct_framebuffer_and_universal_fallback(self):
        result = self.run_case('framebuffer', 'normal')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('14 caller fallbacks', result.stdout)

    def test_direct_framebuffer_wrong_pitch_is_rejected(self):
        result = self.run_case('framebuffer-bad-pitch', 'normal')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('direct RGBA/alpha/row pitch', result.stderr)


if __name__ == '__main__':
    unittest.main()
