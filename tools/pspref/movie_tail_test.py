# SPDX-License-Identifier: GPL-3.0-only
"""A program stream ends at the size its PSMF header declares, and only there.

Titles feed a whole movie, then wait until sceMpegRingbufferAvailableSize equals
the ring size before they stop. The last picture has no following start code, so
the shipped parser has to release it, and any partial audio unit, at the declared
end. Compiles the shipped movie sources; only the two codecs are stand-ins.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

MOVIE = Path(__file__).resolve().parent / 'movie/Core/HW'
MAIN = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
typedef std::uint8_t u8; typedef std::uint32_t u32; typedef std::uint64_t u64; typedef std::int64_t s64;
#define ERROR_LOG(...) ((void)0)
#define WARN_LOG(...) ((void)0)
#include "Core/HW/PspllrMovie.inl"
typedef std::vector<u8> Bytes;
static void Put(Bytes &out, const Bytes &in) { out.insert(out.end(), in.begin(), in.end()); }
static Bytes Pack() { return {0, 0, 1, 0xba, 0x44, 0, 4, 0, 4, 1, 1, 0x89, 0xc3, 0xf8}; }
static Bytes Packet(u8 id, const Bytes &body) { Bytes b = {0, 0, 1, id, u8(body.size() >> 8), u8(body.size())}; Put(b, body); return b; }
static Bytes Stamp(s64 pts) { return {0x81, 0x80, 5, u8(0x21 | (pts >> 29 & 14)), u8(pts >> 22), u8(1 | (pts >> 14 & 254)), u8(pts >> 7), u8(1 | (pts << 1 & 254))}; }
static Bytes Picture() { return {0, 0, 1, 9, 0x10, 0, 0, 1, 0x41, 0x9a, 0x55, 0x66}; }
static Bytes Sector(const Bytes &packets) {
    Bytes b = Pack(); Put(b, packets);
    Put(b, Packet(0xbe, Bytes(2048 - b.size() - 6, 0xff)));
    assert(b.size() == 2048); return b;
}
static Bytes Video(s64 pts, int count) { Bytes body = Stamp(pts); while (count--) Put(body, Picture()); return Packet(0xe0, body); }
static Bytes Audio(s64 pts, size_t bytes) {
    Bytes body = Stamp(pts), unit = {0x0f, 0xd0, 0x28, 0x5c, 0, 0, 0, 0}; unit.resize(752, 0x77); unit.resize(bytes, 0x0f);
    Put(body, {0, 0, 0, 0}); Put(body, unit); return Packet(0xbd, body);
}
static u64 Held(const PspllrMovie &movie) { u64 prefix = 0; assert(movie.ConsumedSourcePrefix(prefix)); return movie.bytes - prefix; }
static int Drain(PspllrMovie &movie) {
    int units = 0; AudioDecoder codec; int16_t pcm[4096];
    while (movie.DecodeOne()) ++units;
    while (movie.AcquireAudio(1, 2)) assert(movie.SubmitAudio(codec, pcm));
    return units;
}
int main() {
    const std::vector<Bytes> sectors = {Sector(Video(90000, 2)), Sector(Audio(90000, 752 + 100)), Sector(Video(96006, 1))};
    // Without a declared size, and before the declared end, nothing is guessed.
    for (u32 declared : {0u, 4u * 2048}) {
        PspllrMovie movie; movie.Declare(declared); int units = 0;
        for (const Bytes &s : sectors) { assert(movie.Append(s)); movie.EndDeclaredSource(); units += Drain(movie); }
        assert(units == 2 && !movie.sourceEnded && Held(movie) > 0);
    }
    PspllrMovie movie; movie.Declare(3 * 2048); int units = 0;
    for (size_t i = 0; i < sectors.size(); ++i) {
        assert(movie.Append(sectors[i])); movie.EndDeclaredSource(); assert(movie.sourceEnded == (i == 2));
        // A state taken at the declared end resumes to the same end.
        if (i == 2) {
            AudioDecoder codec; auto saved = movie.Save(); auto next = PspllrMovie::Restore(saved, &codec);
            assert(next && next->sourceEnded && next->parser.queued_units() == movie.parser.queued_units());
            // Its two queued pictures: one delimited by the last, and the last itself.
            assert(Drain(*next) == 2 && Held(*next) == 0);
            saved.replay.push_back({PspllrMovie::StateOp::EndSource, 1, 0});
            assert(!PspllrMovie::Restore(saved, &codec));
        }
        units += Drain(movie);
    }
    assert(units == 3 && movie.audioUnits == 1 && Held(movie) == 0);
    movie.EndDeclaredSource(); assert(movie.parser.empty() && Held(movie) == 0);
    std::puts("ok");
}
'''
AVC = r'''
#pragma once
#include <vector>
struct AvcDecoder {
    struct Item { int width, height, decodeIndex; const unsigned char *planes[3]; int strides[3]; };
    std::vector<Item> none;
    int DecodePictures(const unsigned char *, int) { return 0; }
    const std::vector<Item> &Pictures() const { return none; }
    void StopPictures() {} void Flush() {}
};
'''
AUDIO = r'''
#pragma once
struct AudioDecoder {
    bool Decode(const unsigned char *, int size, int *consumed, int, short *, int *samples) { *consumed = size; *samples = 2048; return true; }
};
'''


class MovieTail(unittest.TestCase):
    def test_the_ring_drains_at_the_declared_end_only(self):
        compiler = shutil.which('g++') or shutil.which('clang++')
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory(prefix='pspllr-tail-') as name:
            folder = Path(name)
            target = folder / 'Core/HW'
            target.mkdir(parents=True)
            for item in ('PspllrMovie.inl', 'PspllrMpegSource.h', 'PspllrAudioPes.h', 'PspllrAudioPes.inl'):
                shutil.copyfile(MOVIE / item, target / item)
            (target / 'AvcDecoder.h').write_text(AVC)
            (target / 'SimpleAudioDec.h').write_text(AUDIO)
            (folder / 'main.cpp').write_text(MAIN)
            program = folder / 'tail.exe'
            subprocess.run([compiler, '-std=c++17', '-I', str(folder), str(folder / 'main.cpp'), '-o', str(program)], check=True)
            result = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
        self.assertEqual((result.returncode, result.stdout.strip()), (0, 'ok'), result.stderr)


if __name__ == '__main__':
    unittest.main()
