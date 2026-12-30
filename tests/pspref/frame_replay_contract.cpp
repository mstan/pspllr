// SPDX-License-Identifier: GPL-3.0-only
// A picture is kept as what drew it, its things are found again in the next one, and posed in between.
#include "GPU/Common/PspllrFrameReplay.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
using namespace PspllrFrameReplay;
static void Check(bool ok, int line) { if (!ok) { std::printf("frame_replay_contract.cpp:%d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)
static bool Near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

static uint8_t ram[0x10000];
static const uint8_t *Read(uint32_t address, uint32_t bytes) {
	return address >= 0x08000000 && address + bytes <= 0x08000000 + sizeof(ram) ? ram + (address - 0x08000000) : nullptr;
}
static uint32_t F24(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b >> 8; }
static uint32_t Op(uint32_t command, uint32_t data) { return (command << 24) | (data & 0xFFFFFF); }

struct Title {
	Recorder r{&Read};
	uint32_t pc = 0x08800000;
	void Do(uint32_t op, bool inside = false, bool extends = false) { r.Take(op, pc, inside, extends); pc += 4; }
	void Matrix(uint32_t number, std::initializer_list<float> m) { Do(Op(number, 0)); for (float f : m) Do(Op(number + 1, F24(f)), true); }
	void Move(uint32_t number, float x, float y, float z) { Matrix(number, {1, 0, 0, 0, 1, 0, 0, 0, 1, x, y, z}); }
	void At(uint32_t command, uint32_t address) { Do(Op(0x10, (address >> 8) & 0xF0000)); Do(Op(command, address)); }
	void Begin(uint32_t target = 0) {
		Do(Op(0x9C, target)); Do(Op(0xD3, 0x701)); Do(Op(0x12, 0x800100));
		At(1, 0x08000100); Do(Op(4, 0x060002)); Do(Op(0xD3, 0));
		Matrix(0x3E, {1.5f, 0, 0, 0, 0, 2.5f, 0, 0, 0, 0, -1, -1, 0, 0, -2, 0});
	}
	// A triangle of floats, `kind` its shape, at a place of the world.
	void Thing(int kind, float x, float y, float z) {
		Move(0x3A, x, y, z); Do(Op(0x12, 0x180)); At(1, 0x08001000 + kind * 0x100); Do(Op(4, 0x030003));
	}
};

struct Posed { float matrix[KindCount][16], bone[MaxBones * 12], texture2D[4]; };
static void At(const Picture &a, const Picture &b, const Pairs &p, size_t draw, float phase, Posed &out) {
	for (int k = 0; k < KindCount; ++k) Pose(a, b, MatrixWay(a, b, p, draw, k), KindSize[k], phase, out.matrix[k]);
	for (int i = 0; i < b.draws[draw].bones; ++i) Pose(a, b, BoneWay(a, b, p, draw, i), 12, phase, out.bone + i * 12);
	Texture2D(a, b, p, draw, phase, out.texture2D);
}

int main() {
	// The vertex layouts the console has: byte positions; 16 bit texture and position; all of it with weights.
	CHECK(VertexSize(0x80) == 3 && VertexSize(0x102) == 10 && VertexSize(0x180) == 12);
	CHECK(VertexSize(0x1C | 0x100 | 0x60 | 0x3) == 8 + 4 + 12 + 8);
	CHECK(VertexSize((3 << 14) | (1 << 9) | (1 << 7) | (2 << 5) | 1) == 16 && VertexSize(0) == 0 && VertexSize((1 << 18) | 0x180) == 24);
	CHECK(Carried(0x9C) && Carried(0xB8) && Carried(0x48) && !Carried(0x04) && !Carried(0x10) && !Carried(0x2B) && !Carried(0x41) && !Carried(0xC4) && !Carried(0xEA));

	const int16_t clear[6] = {0, 0, 0, 480, 272, 0};
	std::memcpy(ram + 0x100, clear, sizeof(clear));
	for (int kind = 0; kind < 32; ++kind) for (int i = 0; i < 9; ++i) { const float f = i * 0.125f + kind; std::memcpy(ram + 0x1000 + kind * 0x100 + i * 4, &f, 4); }
	for (int kind = 0; kind < 32; ++kind) { const float zero[3]{}; std::memcpy(ram + 0x1000 + kind * 0x100, zero, 12); }

	// Two pictures: the camera moves by 2, one thing by itself by 1, two of a kind change their order.
	Title t;
	Picture a, b;
	t.Begin(); t.Move(0x3C, 0, 0, 0);
	t.Thing(0, 0, 0, -20); t.Thing(1, 1, 0, -20); t.Thing(2, -5, 0, -20); t.Thing(2, 5, 0, -20);
	t.r.Finish(a);
	CHECK(a.draws.size() == 5 && a.draws[0].clears && a.targets.size() == 1 && a.targets[0].cleared && a.targets[0].address == 0x04000000 && !a.obstacle);
	CHECK(!a.draws[0].perspective && a.draws[1].perspective && Near(a.draws[2].place[0], 1) && Near(a.draws[2].place[2], -20));
	t.Begin(); t.Move(0x3C, 2, 0, 0);
	t.Thing(0, 0, 0, -20); t.Thing(1, 2, 0, -20); t.Thing(2, 5, 0, -20); t.Thing(2, -5, 0, -20); t.Thing(3, 0, 1, -20);
	// The title goes on writing to its memory.
	std::memset(ram + 0x1000, 0xEE, 0x100);
	t.r.Finish(b);
	CHECK(b.Vertices(b.draws[1])[3] == a.Vertices(a.draws[1])[3]);
	Pairs p = Match(a, b);
	CHECK(p.draws == 5 && p.paired == 4 && p.partner[0] == None && p.partner[1] == 1 && p.partner[2] == 2 && p.partner[3] == 4 && p.partner[4] == 3 && p.partner[5] == None);
	CHECK(p.Known() && !p.cut && p.moves && p.step > 0.05f && p.step < 0.1f);
	CHECK(!Match(a, a).moves && !Match(b, b).moves);
	Posed pose;
	At(a, b, p, 2, 0.5f, pose);
	CHECK(Near(pose.matrix[World][9], 1.5f) && Near(pose.matrix[View][9], 1.0f) && Near(pose.matrix[World][11], -20));
	At(a, b, p, 5, 0.25f, pose);  // New: where it is, seen from the camera in between.
	CHECK(Near(pose.matrix[World][10], 1) && Near(pose.matrix[View][9], 0.5f));
	At(a, b, p, 0, 0.5f, pose);   // 2D is the newer picture's.
	CHECK(!std::memcmp(pose.matrix[View], b.matrices[b.draws[0].matrix[View]].data(), 48));

	// A camera that jumps is a cut; one thing that jumps is not.
	t.Begin(); t.Move(0x3C, 40, 0, 0);
	t.Thing(1, 2, 0, -20); t.Thing(2, 5, 0, -20); t.Thing(2, -5, 0, -20);
	t.r.Finish(a);
	CHECK(Match(b, a).cut);
	const auto three = [&](float x) { t.Thing(1, x, 0, -20); t.Thing(2, -35, 0, -20); t.Thing(2, -45, 0, -20); };
	t.Begin(); t.Move(0x3C, 40, 0, 0); three(-30); t.r.Finish(a);
	t.Begin(); t.Move(0x3C, 40, 0, 0); three(-48); t.r.Finish(b);
	p = Match(a, b);
	CHECK(!p.cut && p.jumped == 1 && p.partner[1] == None && p.Known());
	// The camera turns round where it stands.
	t.Begin(); t.Matrix(0x3C, {-1, 0, 0, 0, 1, 0, 0, 0, -1, 40, 0, 0}); three(-48); t.r.Finish(a);
	CHECK(Match(b, a).cut);
	// Another scene.
	t.Begin(); for (int kind = 8; kind < 14; ++kind) t.Thing(kind, 0, 0, -20);
	t.r.Finish(b);
	CHECK(!Match(a, b).Known());

	// Bones: read in place by a CALL, posed in between.
	const auto skinned = [&](float x) {
		uint32_t bone[13];
		const float m[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, x, 0, 0};
		for (int i = 0; i < 12; ++i) bone[i] = Op(0x2B, F24(m[i]));
		bone[12] = Op(0x0B, 0);
		std::memcpy(ram + 0x5000, bone, sizeof(bone));
		t.Begin(); t.Move(0x3C, 0, 0, 0); t.Move(0x3A, 0, 0, -20);
		t.Do(Op(0x2A, 0)); t.Do(Op(0x10, 0x080000)); t.Do(Op(0x0A, 0x5000), true);
		t.Do(Op(0x12, 0x180 | (3 << 9))); t.At(1, 0x08006000); t.Do(Op(4, 0x030003));
	};
	for (int i = 0; i < 3; ++i) { const float v[4] = {1, 0, 0, 0}; std::memcpy(ram + 0x6000 + i * 16, v, 16); }
	skinned(1); t.r.Finish(a);
	skinned(2); t.r.Finish(b);
	CHECK(b.draws[1].bones == 1 && Near(b.draws[1].place[0], 2) && Near(b.draws[1].place[2], -20));
	p = Match(a, b);
	At(a, b, p, 1, 0.5f, pose);
	CHECK(p.partner[1] == 1 && Near(pose.bone[9], 1.5f) && Near(pose.bone[0], 1));

	// A body of three parts that share bones. When most of it is somewhere else at once, all of it is; a part
	// that was not there before goes with the rest.
	const auto body = [&](float x, float hand, int face) {
		t.Begin(); t.Move(0x3C, 0, 0, 0); t.Move(0x3A, 0, 0, -20);
		const auto part = [&](float a, float b, uint32_t address) {
			t.Do(Op(0x2A, 0));
			for (float p : {a, b}) for (float f : {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, p, 0.f, 0.f}) t.Do(Op(0x2B, F24(f)), true);
			t.Do(Op(0x12, 0x180 | (3 << 9) | (1 << 14))); t.At(1, address); t.Do(Op(4, 0x030003));
		};
		part(x, x + 0.1f, 0x08006100); part(x + 0.1f, hand, 0x08006200); part(hand, x, 0x08006300 + face * 0x100);
		t.Thing(9, 0, 0, -21);
	};
	for (int p = 1; p < 5; ++p) for (int i = 0; i < 3; ++i) { const float v[5] = {1, 0, 0.01f * p, 0, 0}; std::memcpy(ram + 0x6000 + p * 0x100 + i * 20, v, 20); }
	body(0, 0.2f, 0); t.r.Finish(a); body(0.5f, 0.7f, 1); t.r.Finish(b);
	p = Match(a, b);
	CHECK(p.partner[1] == 1 && p.partner[3] == None && !p.stays[3] && !p.jumped);
	At(a, b, p, 3, 0.5f, pose);
	CHECK(Near(pose.bone[9], 0.45f) && Near(pose.bone[21], 0.25f));
	body(9, 0.2f, 1); t.r.Finish(a);
	p = Match(b, a);
	CHECK(!p.cut && p.jumped == 3 && p.partner[4] == 4);
	for (int part = 1; part < 4; ++part) {
		At(b, a, p, part, 0.5f, pose);
		CHECK(p.stays[part] == 2 && Near(pose.bone[9], part == 1 ? 9 : part == 2 ? 9.1f : 0.2f));
	}
	skinned(1); t.r.Finish(a);
	skinned(2); t.r.Finish(b);
	p = Match(a, b);

	// At the end of the way it is the newer picture, to the last bit.
	At(a, b, p, 1, 1.0f, pose);
	CHECK(!std::memcmp(pose.bone, b.matrices[b.draws[1].bone[0]].data(), 48));

	// A texture that slides, and one that starts over.
	const auto sliding = [&](float x) { t.Begin(); t.Move(0x3C, 0, 0, 0); t.Do(Op(0x4A, F24(x))); t.Thing(7, 0, 0, -20); };
	sliding(0.75f); t.r.Finish(a); sliding(1.0f); t.r.Finish(b);
	At(a, b, Match(a, b), 1, 0.5f, pose);
	CHECK(Near(pose.texture2D[2], 0.875f) && Match(a, b).moves);
	sliding(0.0f); t.r.Finish(a);
	At(b, a, Match(b, a), 1, 0.5f, pose);
	CHECK(pose.texture2D[2] == 0.0f && !Match(b, a).moves);

	// Indices, from an address the draw before it left behind.
	const uint16_t indices[6] = {7, 5, 6, 6, 5, 7};
	std::memcpy(ram + 0x7000, indices, sizeof(indices));
	t.Begin(); t.Do(Op(0x12, 0x180 | (2 << 11))); t.At(1, 0x08002000); t.At(2, 0x08007000); t.Do(Op(4, 0x030003)); t.Do(Op(4, 0x030003), true);
	t.r.Finish(a);
	CHECK(a.draws.size() == 3 && a.draws[1].vertexFirst == 5 && a.draws[1].vertexBytes == 36 && a.draws[2].indexAddress == 0x08007006);
	CHECK(!std::memcmp(a.Vertices(a.draws[1]) + 5 * 12, ram + 0x2000 + 60, 36) && !std::memcmp(a.Indices(a.draws[2]), indices + 3, 6));

	// Strips that the title's list joins stay together, turned over where the cull mode changes among them, and
	// are kept once for each layer.
	for (int i = 0; i < 9; ++i) { const float v[3] = {float(i), 0, 1}; std::memcpy(ram + 0x9000 + i * 12, v, 12); }
	const auto strips = [&] {
		t.At(1, 0x08009000); t.Do(Op(4, 0x040003));
		t.Do(Op(4, 0x040003), true, true); t.Do(Op(0x9B, 1), true); t.Do(Op(4, 0x040003), true, true);
	};
	t.Begin(); t.Do(Op(0x12, 0x180)); t.Do(Op(0x1D, 1)); t.Do(Op(0x9B, 0)); strips();
	t.Do(Op(0x9B, 0)); t.At(1, 0x08009000); t.Do(Op(4, 0x040003)); strips(); t.Do(Op(0x21, 0));
	t.r.Finish(a);
	CHECK(a.draws.size() == 8 && !a.draws[1].extends && a.draws[2].extends && !a.draws[2].flipped && a.draws[3].extends && a.draws[3].flipped);
	CHECK(a.draws[2].vertexAt == a.draws[1].vertexAt + 36 && a.draws[3].vertexAt == a.draws[1].vertexAt + 72 && !a.draws[2].words && !a.draws[3].words);
	CHECK(!std::memcmp(a.data.data() + a.draws[1].vertexAt, ram + 0x9000, 108));
	CHECK(!a.draws[4].extends && a.draws[4].words == 2 && a.words[a.draws[4].word] == Op(0x9B, 1) && a.words[a.draws[4].word + 1] == Op(0x9B, 0));
	CHECK(a.draws[6].extends && a.draws[6].vertexAt == a.draws[5].vertexAt + 36 && a.draws[7].vertexAt == a.draws[5].vertexAt + 72);
	CHECK(!std::memcmp(a.data.data() + a.draws[5].vertexAt, ram + 0x9000, 108));
	Split(a, 5, b);
	CHECK(b.draws.size() == 3 && !b.draws[0].extends && b.draws[1].extends && b.draws[2].vertexAt == b.draws[0].vertexAt + 72);
	CHECK(!std::memcmp(b.data.data() + b.draws[0].vertexAt, ram + 0x9000, 108));
	// Where the host took what was drawn so far, the batch ends there again.
	t.At(1, 0x08009000); t.Do(Op(4, 0x040003)); t.r.Split(); t.Do(Op(4, 0x040003), true, true); t.Do(Op(4, 0x040003), true, true);
	t.r.Finish(b);
	CHECK(b.draws.size() == 3 && !b.draws[0].splits && b.draws[1].splits && !b.draws[1].extends && !b.draws[2].splits && b.draws[2].extends);
	t.Do(Op(0x1D, 0));

	// The title is a picture ahead: the rest goes to the next one, with its registers and its palette.
	for (int i = 0; i < 32; ++i) ram[0x8000 + i] = uint8_t(i);
	t.Do(Op(0xB0, 0x8000)); t.Do(Op(0xB1, 0x080000)); t.Begin(0); t.Do(Op(0xC4, 1)); t.Do(Op(0x21, 1)); t.Thing(4, 0, 0, -20);
	ram[0x8000] = 77;
	t.Begin(0x44000); t.Do(Op(0xC4, 1)); t.Do(Op(0x21, 0));
	t.Do(Op(0x1E, 1)); t.Do(Op(0xA0, 0)); t.Do(Op(0xA8, 0x040200)); t.Thing(5, 0, 0, -20); t.Do(Op(0x1E, 0)); t.Do(Op(0x22, 1));
	t.r.Finish(a);
	CHECK(a.draws.size() == 4 && a.targets.size() == 2 && a.sources.size() == 1 && a.palettes.size() == 2);
	Split(a, 2, b);
	CHECK(a.draws.size() == 2 && a.targets.size() == 1 && a.palettes.size() == 1 && a.data[a.palettes[0].at] == 0);
	CHECK(b.draws.size() == 2 && b.targets.size() == 1 && b.targets[0].address == 0x04044000 && b.targets[0].cleared && b.draws[0].word == 0);
	CHECK(a.sources.empty() && b.sources.size() == 1 && b.sources[0].address == 0x04000000 && b.sources[0].first == b.draws[1].serial && b.targets[0].first == b.draws[0].serial);
	CHECK(b.palettes.size() == 1 && b.data[b.palettes[0].at] == 77 && b.start.palette[0] == 0 && b.start.palette[5] == 5 && b.start.paletteBytes == 32 && (b.start.value[0x21] & 1) == 1);
	CHECK(b.matrices.size() < a.matrices.size() + 1 && b.data.size() < 200);
	t.r.Carry(b);
	t.Thing(6, 0, 0, -20);
	t.r.Finish(b);
	CHECK(b.draws.size() == 3 && Match(a, b).draws == 2);
	bool kept = false;
	for (uint32_t w = b.draws[2].word; w < b.draws[2].word + b.draws[2].words; ++w) kept = kept || b.words[w] == Op(0x22, 1);
	CHECK(kept);

	// The host loads the palette again when its frame turns over: what is in its memory by then.
	t.Begin(); t.Do(Op(0xC4, 1)); ram[0x8000] = 99; t.r.Take(Op(0xC4, 1), 0, false); t.Thing(7, 0, 0, -20);
	t.r.Finish(a);
	CHECK(a.palettes.size() == 2 && a.data[a.palettes[0].at] == 77 && a.data[a.palettes[1].at] == 99 && a.palettes[1].word < a.draws[1].word + a.draws[1].words);

	// How the title's draw was clipped goes with it, also when it belongs to the next picture.
	t.Begin(); t.Thing(8, 0, 0, -20); t.r.Clip(1, {false, true, false}); t.Thing(9, 0, 0, -20); t.r.Clip(2, {true, false, true});
	t.r.Finish(a);
	Split(a, 2, b);
	CHECK(a.draws[0].clip.anew && !a.draws[1].clip.anew && a.draws[1].clip.nearPlane && !a.draws[1].clip.bothPlanes);
	CHECK(b.draws.size() == 1 && b.draws[0].clip.anew && !b.draws[0].clip.nearPlane && b.draws[0].clip.bothPlanes);

	// What cannot be drawn again says so, for that picture alone.
	t.Do(Op(5, 0x0404)); t.r.Finish(a);
	CHECK(a.obstacle);
	t.Begin(); t.r.Finish(a);
	CHECK(!a.obstacle && a.draws.size() == 1);
	std::puts("ok");
}
