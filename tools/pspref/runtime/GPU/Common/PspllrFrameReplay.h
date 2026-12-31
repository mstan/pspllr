// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// A title's picture kept as what it drew, to draw it again at another moment (docs/FRAME-MOTION.md).
// The console gets its matrices apart from the vertices, bones included. A draw that has a partner in the
// picture before is drawn again with matrices between the two, so things are posed and not bent. No graphics
// API and no emulator state here: the draw engine's side is PspllrFrameReplayHW.cpp.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace PspllrFrameReplay {
using Matrix = std::array<float, 16>;  // 12 used, 16 for the projection.
enum Kind { World, View, Projection, TexGen, KindCount };
inline constexpr int MaxBones = 8;
inline constexpr int KindSize[KindCount] = {12, 12, 16, 12};
inline constexpr uint32_t None = ~0u;

// The console's registers and matrices when a picture began.
struct Registers {
	std::array<uint32_t, 256> value{};
	uint32_t vertexAddress = 0, indexAddress = 0, offset = 0;
	float matrix[KindCount][16]{};
	float bone[MaxBones * 12]{};
	std::array<uint8_t, 2048> palette{};
	uint32_t paletteBytes = 0;
};
// Commands that set a register and nothing else. The others are kept in their own way, or do something once.
bool Carried(uint32_t command);

struct Draw {
	uint32_t op = 0;             // The PRIM command.
	uint32_t vertexType = 0;     // 24 bits.
	uint32_t texture = 0;        // Address, 0 for none.
	uint32_t vertexAddress = 0, indexAddress = 0;
	uint32_t vertexAt = 0, vertexBytes = 0, indexAt = None;  // Into Picture::data.
	uint32_t vertexFirst = 0;    // Indexed draws keep the vertices they use only: the first one's number.
	uint32_t word = 0, words = 0;                            // Register writes before it.
	uint32_t content = 0;        // Of its vertices and indices.
	uint32_t target = 0;         // The image it draws into.
	uint64_t serial = 0;         // Of all draws, from 1.
	float place[3]{};            // Where its first vertex is in the world.
	uint32_t matrix[KindCount]{};
	uint32_t bone[MaxBones]{};
	float texture2D[4]{};        // Scale and offset of the texture place, by registers.
	uint32_t corners = None;     // A 2D one: where in Picture::corners.
	uint32_t look = 0;           // And what it shows: everything but its colours and where on the screen.
	uint8_t bones = 0;           // How many it uses.
	bool perspective = false, clears = false;
	bool extends = false;        // Goes on with the vertices of the one before, joined to it without a look at it.
	bool flipped = false;        // Turned over instead of the cull mode, to be joined to the one before.
	bool splits = false;         // The host needed the renderer just before it: those before are a batch of their own.
	// What the title's draw was clipped by: whether that was worked out for it or left from one before, and with what
	// result for the depth range.
	struct Clip { bool anew = true, nearPlane = false, bothPlanes = false; } clip;
	uint32_t Count() const { return op & 0xFFFF; }
	int Shape() const { return (op >> 16) & 7; }
	bool Through() const { return (vertexType >> 23) & 1; }
	bool Indexed() const { return (vertexType >> 11) & 3; }
};

struct Picture {
	Registers start;
	std::vector<Draw> draws;
	std::vector<uint32_t> words;
	std::vector<Matrix> matrices;
	std::vector<uint8_t> data;
	// For each 2D draw where it is on the screen, in the console's pixels: the viewport (two scales, two centres),
	// then x and y of each vertex kept.
	std::vector<float> corners;
	struct Palette { uint32_t word, at, bytes; };
	std::vector<Palette> palettes;   // What the palette loads among the words read, by word.
	struct Target { uint32_t address; bool cleared; uint64_t first; };
	std::vector<Target> targets;     // The images it draws into, whether that began with a full clear, and with which draw.
	struct Source { uint32_t address; uint64_t first; };
	std::vector<Source> sources;     // Textures in the video memory: they may be images that were drawn.
	const char *obstacle = nullptr;  // Something that cannot be drawn again.
	void Clear();
	const uint8_t *Vertices(const Draw &draw) const;
	const uint8_t *Indices(const Draw &draw) const { return draw.indexAt == None ? nullptr : data.data() + draw.indexAt; }
};

// Takes what comes after the first `draws` out of a picture: the title was already drawing the next one.
void Split(Picture &picture, size_t draws, Picture &rest);

// Bytes of one vertex, 0 for a type the console does not have.
uint32_t VertexSize(uint32_t vertexType);

class Recorder {
public:
	// Guest memory, null where there is none.
	using Memory = const uint8_t *(*)(uint32_t address, uint32_t bytes);
	explicit Recorder(Memory memory) : memory_(memory) {}
	// What changed outside of the commands: a list with its own context, a loaded state. Not the palette.
	void Sync(const Registers &registers);
	// The addresses alone, after commands that jump.
	void Follow(uint32_t vertexAddress, uint32_t indexAddress, uint32_t offset);
	// One command. `inside`: it was run together with the draw before it, so a CALL is a bone matrix.
	// `extends`: and joined to it without being tested.
	void Take(uint32_t op, uint32_t pc, bool inside, bool extends = false);
	void Obstacle(const char *why) { if (!now_.obstacle) now_.obstacle = why; }
	void Palette(const void *data, uint32_t bytes);
	void Split() { split_ = true; }  // The batch has ended: what is drawn next begins another.
	void Clip(size_t first, Draw::Clip clip) { for (; first < now_.draws.size(); ++first) now_.draws[first].clip = clip; }
	// The picture is complete. The next one begins.
	void Finish(Picture &out);
	void Carry(Picture &rest);  // Straight after it: what was already drawn of the next one.
	void Reset();
	const Registers &State() const { return state_; }
	const Picture &Now() const { return now_; }
	uint64_t Serial() const { return serial_; }  // Of the last draw.

private:
	void Prim(uint32_t op, bool extends);
	void Corners(Draw &draw, const uint8_t *vertices, uint32_t count);
	uint32_t Extend(const uint8_t *vertices, uint32_t bytes);
	void Settle();
	uint32_t Keep(const float *matrix, int size, uint32_t last);
	uint32_t Relative(uint32_t data) const { return (state_.offset + (((state_.value[0x10] & 0x000F0000) << 8) | data)) & 0x0FFFFFFF; }
	void BoneWord(uint32_t op);

	Memory memory_;
	Registers state_;
	Picture now_;
	uint32_t wordsTaken_ = 0;
	uint64_t serial_ = 0;
	bool split_ = false;
	uint32_t cull_ = 0;          // The CULL command among draws run together, 0 for none.
	uint32_t matrix_[KindCount]{None, None, None, None}, bone_[MaxBones]{None, None, None, None, None, None, None, None};
	bool stale_[KindCount]{true, true, true, true}, staleBone_[MaxBones]{true, true, true, true, true, true, true, true};
	uint32_t lastAddress_ = 0, lastBytes_ = 0, lastAt_ = None;
};

// How 2D gets from its own place to another: x' = re x - im y + x, y' = im x + re y + y, in the console's pixels.
struct Slide {
	float re = 1, im = 0, x = 0, y = 0;
	bool Turns() const { return re != 1.0f || im != 0.0f; }  // Or changes its size.
	bool operator==(const Slide &other) const { return re == other.re && im == other.im && x == other.x && y == other.y; }
};

// Which draw of the picture before is the same thing, and whether the two belong together at all.
struct Pairs {
	std::vector<uint32_t> partner;   // By draw, None where it has none.
	// By matrix: the one before, as the draws with a partner tell, for those without one: something new is seen
	// from the camera in between, and a face with other eyes moves with its head. Not for things that stay.
	std::vector<uint32_t> was;
	std::vector<uint8_t> stays;      // By draw: it is shown as it is now, 1 from the camera now, 2 from the one in between.
	uint32_t draws = 0, paired = 0, vertices = 0, pairedVertices = 0;  // Perspective ones.
	uint32_t jumped = 0;             // Belong to a thing that is too far away, or turned too much, to have moved there.
	float step = 0;                  // How far the scene moves, in screen widths: the middle one of its vertices.
	bool cut = false;                // The camera jumped.
	std::vector<uint32_t> slide;     // By draw: 2D that is elsewhere now, into `slides`. None for all others.
	std::vector<Slide> slides;       // Back to where it was before.
	bool moves = false;              // Something is elsewhere, so a picture in between would not be the new one.
	bool Known() const { return vertices && pairedVertices * 2 >= vertices; }  // Enough to go by.
};
inline constexpr float CutStep = 0.3f, JumpStep = 0.25f, JumpTurn = 1.2f, JumpShare = 0.5f;
// One of several of the same is known by its place only if the next one is at least twice as far.
inline constexpr float OtherWay = 0.5f;
// 2D moves as one stiff piece or not at all: how far off a corner may be, how much it may turn and grow.
inline constexpr float SlideOff = 0.1f, SlideTurn = 0.7854f, SlideGrow = 2.0f;
Pairs Match(const Picture &before, const Picture &now);

// Where a matrix of a draw comes from and where it goes. `from` is None for one that stays as it is.
struct Way {
	uint32_t from, to;
	bool operator!=(const Way &other) const { return from != other.from || to != other.to; }
};
Way MatrixWay(const Picture &before, const Picture &now, const Pairs &pairs, size_t draw, int kind);
Way BoneWay(const Picture &before, const Picture &now, const Pairs &pairs, size_t draw, int bone);
// At a moment between the two pictures. phase 0 is the one before.
void Pose(const Picture &before, const Picture &now, Way way, int size, float phase, float *out);
// Where a 2D draw is then, from its place in the picture now.
Slide SlideAt(const Pairs &pairs, size_t draw, float phase);
// The same for one that is drawn with matrices: its projection, turned into the one that puts it there.
void SlideProjection(const Slide &slide, const float *viewport, float *projection);
void Texture2D(const Picture &before, const Picture &now, const Pairs &pairs, size_t draw, float phase, float (&out)[4]);
}  // namespace PspllrFrameReplay
