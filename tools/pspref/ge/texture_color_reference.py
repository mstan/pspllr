# SPDX-License-Identifier: GPL-2.0-or-later
"""Runnable original portable texture-color function; no rasterizer substitution."""
import hashlib
from pathlib import Path

ROOT=Path('G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023/source-build/checkout')
SOURCE=ROOT/'GPU/Software/Sampler.cpp'
SHA256='ac983699311423a69538974dfc3d1b77cf3c5721b9530e311cff0e05442d02ed'
COMMIT='31e94fcf68e55d4794e436236dfcde10c817c0fb'


def derive(output: Path) -> Path:
    if hashlib.sha256(SOURCE.read_bytes()).hexdigest()!=SHA256:
        raise ValueError('Pinned original sampler changed')
    text=SOURCE.read_text()
    first=text.index('Vec4IntResult SOFTRAST_CALL GetTextureFunctionOutput(')
    last=text.index('\nstatic Vec4IntResult SOFTRAST_CALL SampleNearest(',first)
    original=text[first:last]
    constants=(ROOT/'GPU/ge_constants.h').read_text()
    start=constants.index('enum GETexFunc\n');finish=constants.index('};',start)+2
    enum=constants[start:finish]
    program=text[:text.index('#include')]+SUPPORT+'\n'+enum+'\n'+original+'\n'+MAIN
    path=output/'TextureColorReference.cpp'
    path.write_text(program,encoding='utf-8',newline='\n')
    (output/'COPYING').write_bytes((ROOT/'LICENSE.TXT').read_bytes())
    return path


SUPPORT=r'''
#include <cstdint>
#include <fstream>
#include <array>
#ifdef _M_SSE
#undef _M_SSE
#endif
#define PPSSPP_ARCH(x) 0
#define SOFTRAST_CALL
template<class T> struct Vec3 {
    T v[3];
    constexpr Vec3(T a,T b,T c):v{a,b,c} {}
    static constexpr Vec3 AssignToAll(T x) {return Vec3(x,x,x);}
    static Vec3 FromRGB(uint32_t x) {return Vec3(x&255,(x>>8)&255,(x>>16)&255);}
    Vec3& operator/=(T x) {for(int i=0;i<3;i++)v[i]/=x;return *this;}
    Vec3& operator*=(T x) {for(int i=0;i<3;i++)v[i]*=x;return *this;}
    Vec3():v{0,0,0} {}
};
template<class T> Vec3<T> operator+(Vec3<T> a,Vec3<T> b) {for(int i=0;i<3;i++)a.v[i]+=b.v[i];return a;}
template<class T> Vec3<T> operator-(Vec3<T> a,Vec3<T> b) {for(int i=0;i<3;i++)a.v[i]-=b.v[i];return a;}
template<class T> Vec3<T> operator*(Vec3<T> a,Vec3<T> b) {for(int i=0;i<3;i++)a.v[i]*=b.v[i];return a;}
template<class T> Vec3<T> operator*(Vec3<T> a,T b) {return a*=b;}
template<class T> Vec3<T> operator/(Vec3<T> a,T b) {return a/=b;}
template<class T> struct Vec4 {
    T v[4];
    Vec4(Vec3<T> x,T a):v{x.v[0],x.v[1],x.v[2],a} {}
    explicit Vec4(uint32_t x):v{T(x&255),T((x>>8)&255),T((x>>16)&255),T(x>>24)} {}
    Vec3<T> rgb() const {return Vec3<T>(v[0],v[1],v[2]);}
    T a() const {return v[3];}
};
using Vec4IntResult=Vec4<int>;
using Vec4IntArg=const Vec4<int>&;
Vec4IntResult ToVec4IntResult(const Vec4<int>& x) {return x;}
struct SamplerID {
    bool useTextureAlpha,useColorDoubling;
    unsigned function;
    struct {uint32_t texBlendColor;} cached;
    unsigned TexFunc() const {return function;}
};
'''

MAIN=r'''
static void write_u32(std::ofstream& s,uint32_t x) {
    const char b[4]={char(x),char(x>>8),char(x>>16),char(x>>24)};
    s.write(b,4);
}
int main(int argc,char** argv) {
    if(argc!=3)return 2;
    std::ofstream input(argv[1],std::ios::binary),expected(argv[2],std::ios::binary);
    if(!input||!expected)return 3;
    for(unsigned flags=0;flags<32;flags++)for(unsigned c=0;c<256;c++)for(unsigned t=0;t<256;t++) {
        uint32_t p=c|(((c*17+31)&255)<<8)|((c^85)<<16)|(((c*37+13)&255)<<24);
        uint32_t tex=t|(((t*41+11)&255)<<8)|((t^170)<<16)|(((t*19+73)&255)<<24);
        uint32_t env=((c*13+t*7)&255)|(((c*3+t*23)&255)<<8)|(((c*29+t*5)&255)<<16);
        write_u32(input,p);write_u32(input,tex);write_u32(input,env);write_u32(input,flags);
        SamplerID id;id.function=flags&7;id.useTextureAlpha=(flags&8)!=0;id.useColorDoubling=(flags&16)!=0;id.cached.texBlendColor=env;
        auto result=GetTextureFunctionOutput(Vec4<int>(p),Vec4<int>(tex),id);
        for(int j=0;j<4;j++)write_u32(expected,uint32_t(result.v[j]));
    }
    return input&&expected?0:4;
}
'''
