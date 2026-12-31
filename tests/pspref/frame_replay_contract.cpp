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

// 2D: four corners with a texture place, a colour and a place on the screen, turned by `angle` about its middle.
struct Card { float x, y, w = 40, h = 20, angle = 0, u = 0; uint32_t color = ~0u; };
static uint32_t cards = 0;
static void Show(Title &t, const Card &c, uint32_t type = 0x80019F) {
	const uint32_t at = 0xA000 + cards++ % 64 * 0x60;
	for (int i = 0; i < 4; ++i) {
		const float a = (i & 1 ? 0.5f : -0.5f) * c.w, b = (i & 2 ? 0.5f : -0.5f) * c.h, s = std::sin(c.angle), k = std::cos(c.angle);
		const float place[3] = {c.x + a * k - b * s, c.y + a * s + b * k, 0}, texture[2] = {c.u + (i & 1) * c.w, float(i >> 1) * c.h};
		std::memcpy(ram + at + i * 24, texture, 8); std::memcpy(ram + at + i * 24 + 8, &c.color, 4); std::memcpy(ram + at + i * 24 + 12, place, 12);
	}
	t.Do(Op(0x12, type)); t.At(1, 0x08000000 + at); t.Do(Op(4, 0x040004));
}
static void Cards(Title &t, Picture &out, std::initializer_list<Card> cards, uint32_t target = 0) { t.Begin(target); for (const Card &c : cards) Show(t, c); t.r.Finish(out); }
// The corners of the card in between, against those of the picture now and before.
static bool Between(const Picture &a, const Picture &b, const Pairs &p, uint32_t draw, uint32_t was, float phase) {
	const Slide s = SlideAt(p, draw, phase);
	const float *now = b.corners.data() + b.draws[draw].corners + 4, *old = a.corners.data() + a.draws[was].corners + 4;
	for (int i = 0; i < 4; ++i) {
		const float x = now[i * 2], y = now[i * 2 + 1], ox = old[i * 2], oy = old[i * 2 + 1];
		if (std::fabs(s.re * x - s.im * y + s.x - (ox + (x - ox) * phase)) > 0.01f || std::fabs(s.im * x + s.re * y + s.y - (oy + (y - oy) * phase)) > 0.01f) return false;
	}
	return true;
}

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

	// Echoes of a stroke: one mesh of three parts, each echo turned about the same middle by its own angle. They have no
	// partner to go by when their number changes or another is nearly as near, and none is ever torn.
	for (int kind = 20; kind < 23; ++kind) { const float corner[3] = {kind == 20 ? 4.0f : 0, kind == 21 ? 4.0f : 0, kind == 22 ? -4.0f : 0}; std::memcpy(ram + 0x1000 + kind * 0x100, corner, 12); }
	const auto echoes = [&](std::initializer_list<float> angles, float x = 0) {
		t.Begin(); t.Move(0x3C, 0, 0, 0); t.Thing(1, 0, 0, -20);
		for (float a : angles) for (int kind = 20; kind < 23; ++kind) {
			t.Matrix(0x3A, {std::cos(a), std::sin(a), 0, -std::sin(a), std::cos(a), 0, 0, 0, 1, x, 0, -20});
			t.Do(Op(0x12, 0x180)); t.At(1, 0x08001000 + kind * 0x100); t.Do(Op(4, 0x030003));
		}
	};
	const auto whole = [&](size_t copies) {  // How many go anywhere. Each with all its parts to the parts of one.
		size_t go = 0;
		for (size_t c = 0; c < copies; ++c) {
			const uint32_t *part = &p.partner[2 + c * 3];
			for (int k = 1; k < 3; ++k) if ((part[k] == None) != (part[0] == None) || (part[0] != None && a.draws[part[k]].matrix[World] != a.draws[part[0]].matrix[World])) return ~(size_t)0;
			go += part[0] != None;
		}
		return go;
	};
	echoes({0, 0.5f}); t.r.Finish(a); echoes({0.9f, 1.3f, 0.3f, 0.7f}); t.r.Finish(b);
	p = Match(a, b);
	CHECK(whole(4) == 0 && p.Known());
	echoes({0, 0.5f, 1.0f, 1.5f}); t.r.Finish(a); echoes({1.2f, 0.7f, 1.7f, 0.25f}); t.r.Finish(b);
	p = Match(a, b);
	CHECK(whole(4) == 0);
	// A clear step is one, in whatever order; one that is new among them has none; two feet pass each other in theirs.
	echoes({0.6f, 0, 1.6f}); t.r.Finish(a); echoes({0.1f, 0.7f, 1.7f, 2.6f}); t.r.Finish(b);
	p = Match(a, b);
	CHECK(whole(4) == 3 && p.partner[2] == 5 && p.partner[5] == 2 && p.partner[8] == 8 && p.partner[11] == None);
	const auto feet = [&](float left, float right) { t.Begin(); t.Move(0x3C, 0, 0, 0); t.Thing(1, 0, 0, -20); t.Thing(2, left, 0, -20); t.Thing(2, right, 0, -20); };
	feet(-1, 1); t.r.Finish(a); feet(0.2f, -0.2f); t.r.Finish(b);
	p = Match(a, b);
	CHECK(p.partner[2] == 2 && p.partner[3] == 3);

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

	// 2D glides as one piece: a mark that moves, one that turns too, one that grows evenly, one that fades on its way.
	Cards(t, a, {{100, 50}, {200, 100, 30, 30, 0.3f}, {300, 100, 16, 16}, {200, 100, 30, 30, 0.3f, 0, 0x45FFFFFF}, {20, 20}});
	Cards(t, b, {{108, 46}, {199, 103, 30, 30, 0.3f + 0.3142f}, {304, 98, 20, 20, 0, 0}, {199, 103, 30, 30, 0.3f + 0.3142f, 0, 0x4FFFFFFF}, {20, 20, 40, 20, 0, 0, 0x80FFFFFF}});
	Pairs flat = Match(a, b);
	CHECK(flat.slides.size() == 3 && flat.moves);
	for (uint32_t d : {1u, 2u, 4u}) for (float phase : {0.0f, 0.2f, 0.7f, 1.0f}) CHECK(flat.slide[d] != None && Between(a, b, flat, d, d, phase));
	CHECK(!SlideAt(flat, 1, 0.5f).Turns() && SlideAt(flat, 2, 0.5f).Turns() && SlideAt(flat, 1, 1.0f) == Slide{} && Near(SlideAt(flat, 1, 0.5f).x, -4));
	// The texture place goes with the size here, so the third is another thing. One that only fades stays where it is.
	CHECK(flat.slide[3] == None && flat.slide[5] == None && SlideAt(flat, 5, 0.5f) == Slide{});
	// Layers of one thing stay on each other.
	CHECK(flat.slides[flat.slide[2]] == flat.slides[flat.slide[4]]);

	// A title that draws into two images by turns.
	Cards(t, a, {{100, 50}, {200, 100}}); Cards(t, b, {{108, 46}, {200, 100}}, 0x44000);
	flat = Match(a, b);
	CHECK(flat.slides.size() == 1 && Between(a, b, flat, 1, 1, 0.3f));

	// As it is now: a gauge that grows, another figure, two that take each other's place, one that is too far away, turned
	// too much or moved into a row of its like by one place.
	const auto still = [&](std::initializer_list<Card> was, std::initializer_list<Card> is) { Cards(t, a, was); Cards(t, b, is); const Pairs p = Match(a, b); return p.slides.empty() && !p.moves; };
	const auto grown = [&](float w) { t.Begin(); Card c{100 + w / 2, 50, w, 8}; Show(t, c, 0x80019C); };
	grown(60); t.r.Finish(a); grown(61); t.r.Finish(b);
	CHECK(b.draws[1].look == a.draws[1].look && Match(a, b).slides.empty());
	CHECK(still({{100, 50}}, {{104, 50, 40, 20, 0, 64}}));
	CHECK(still({{100, 50}, {140, 50, 40, 20, 0, 64}}, {{140, 50}, {100, 50, 40, 20, 0, 64}}) && still({{100, 50}, {130, 50, 40, 20, 0, 64}}, {{104, 50, 40, 20, 0, 64}, {126, 50}}));
	CHECK(still({{100, 50}}, {{230, 50}}) && still({{100, 50}}, {{100, 130}}) && still({{100, 50}}, {{104, 50, 40, 20, 0.9f}}) && still({{100, 50}}, {{100, 50}}));
	CHECK(still({{100, 50}, {110, 50}, {120, 50}}, {{110, 50}, {120, 50}, {130, 50}}));
	// One that came between two of its like leaves them their own.
	Cards(t, a, {{100, 50}, {200, 50}}); Cards(t, b, {{104, 50}, {150, 90}, {204, 50}});
	flat = Match(a, b);
	CHECK(flat.slides.size() == 2 && flat.slide[1] != None && flat.slide[2] == None && flat.slide[3] != None && Near(flat.slides[flat.slide[3]].x, -4));
	// It goes along when the title was ahead.
	Cards(t, a, {{100, 50}}); t.Begin(); t.Begin(0x44000); Show(t, {90, 60}); Show(t, {103, 50}); t.r.Finish(b);
	Picture ahead;
	Split(b, 2, ahead);
	CHECK(ahead.draws.size() == 2 && ahead.corners.size() == 2 * 12 && Near(ahead.corners[ahead.draws[1].corners + 4], 83));

	// 2D that is placed by matrices, in the console's pixels as well.
	const auto placed = [&](float x, float y) {
		t.Begin(); t.Do(Op(0x42, F24(240))); t.Do(Op(0x43, F24(-136))); t.Do(Op(0x45, F24(2048))); t.Do(Op(0x46, F24(2048))); t.Do(Op(0x4C, 1808 * 16)); t.Do(Op(0x4D, 1912 * 16));
		t.Matrix(0x3E, {2.0f / 480, 0, 0, 0, 0, -2.0f / 272, 0, 0, 0, 0, -0.01f, 0, -1, 1, 0, 1}); t.Move(0x3C, 0, 0, 0); t.Move(0x3A, x, y, 0); Show(t, {0, 0}, 0x19F);
	};
	placed(100, 60); t.r.Finish(a); placed(110, 64); t.r.Finish(b);
	CHECK(!b.draws[1].perspective && std::fabs(b.corners[b.draws[1].corners + 4] - 90) < 0.02f && std::fabs(b.corners[b.draws[1].corners + 5] - 54) < 0.02f);
	flat = Match(a, b);
	CHECK(flat.slides.size() == 1 && Between(a, b, flat, 1, 1, 0.3f));
	float projection[16];
	std::memcpy(projection, b.matrices[b.draws[1].matrix[Projection]].data(), 64);
	SlideProjection(SlideAt(flat, 1, 0.5f), b.corners.data() + b.draws[1].corners, projection);
	CHECK(std::fabs((projection[0] * 90 + projection[4] * 54 + projection[12]) * 240 + 240 - 85) < 0.02f && std::fabs((projection[1] * 90 + projection[5] * 54 + projection[13]) * -136 + 136 - 52) < 0.02f);
	std::puts("ok");
}
