// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "GPU/Common/PspllrFrameReplay.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace PspllrFrameReplay {
namespace {
// The console's commands that matter here.
enum : uint32_t { Nop = 0x00, Vaddr = 0x01, Iaddr = 0x02, PrimOp = 0x04, Bezier = 0x05, Spline = 0x06, BoundingBox = 0x07,
	Jump = 0x08, BJump = 0x09, Call = 0x0A, Ret = 0x0B, End = 0x0C, Signal = 0x0E, FinishOp = 0x0F, Base = 0x10, VertexType = 0x12,
	OffsetAddr = 0x13, Origin = 0x14, TexScaleU = 0x48, BoneNumber = 0x2A, BoneData = 0x2B, WorldNumber = 0x3A, TexGenData = 0x41,
	FrameBuffer = 0x9C, TexAddress = 0xA0, TexWidth = 0xA8, ClutAddress = 0xB0, ClutUpper = 0xB1, LoadClut = 0xC4, ClearMode = 0xD3,
	TextureEnable = 0x1E, CullEnable = 0x1D, Cull = 0x9B, TransferStart = 0xEA, ImmediateFirst = 0xF0, ImmediateLast = 0xF9,
	TexSize = 0xB8, TexFlush = 0xCB };

float Float24(uint32_t op) { const uint32_t bits = op << 8; float f; std::memcpy(&f, &bits, 4); return f; }
uint32_t Bits(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }

struct Layout { uint32_t weight, texture, color, normal, position, size, weights; };
constexpr uint32_t Unit[4] = {0, 1, 2, 4};
Layout Of(uint32_t type) {
	Layout l{};
	uint32_t at = 0, widest = 1;
	const auto put = [&](uint32_t unit, uint32_t count) {
		if (!unit) return at;
		at = (at + unit - 1) & ~(unit - 1);
		const uint32_t place = at;
		at += unit * count;
		widest = std::max(widest, unit);
		return place;
	};
	l.weights = ((type >> 9) & 3) ? ((type >> 14) & 7) + 1 : 0;
	l.weight = put(Unit[(type >> 9) & 3], l.weights);
	l.texture = put(Unit[type & 3], 2);
	const uint32_t color = (type >> 2) & 7;
	l.color = put(color == 7 ? 4 : color >= 4 ? 2 : 0, 1);
	l.normal = put(Unit[(type >> 5) & 3], 3);
	l.position = put(Unit[(type >> 7) & 3], 3);
	l.size = ((type >> 7) & 3) ? ((at + widest - 1) & ~(widest - 1)) * (((type >> 18) & 7) + 1) : 0;
	return l;
}

void Position(const uint8_t *vertex, uint32_t type, const Layout &l, float (&out)[3]) {
	const uint8_t *p = vertex + l.position;
	const bool through = (type >> 23) & 1;
	for (int i = 0; i < 3; ++i) switch ((type >> 7) & 3) {
	case 1: out[i] = through ? 0.0f : int8_t(p[i]) / 128.0f; break;
	case 2: { int16_t v; std::memcpy(&v, p + i * 2, 2); out[i] = through ? v : v / 32768.0f; break; }
	case 3: std::memcpy(&out[i], p + i * 4, 4); break;
	default: out[i] = 0;
	}
}

float Weight(const uint8_t *vertex, uint32_t type, const Layout &l, uint32_t i) {
	const uint8_t *p = vertex + l.weight;
	switch ((type >> 9) & 3) {
	case 1: return p[i] / 128.0f;
	case 2: { uint16_t v; std::memcpy(&v, p + i * 2, 2); return v / 32768.0f; }
	default: { float v; std::memcpy(&v, p + i * 4, 4); return v; }
	}
}

// Row vectors, a matrix of three columns.
void Move(const float *m, const float (&p)[3], float (&out)[3]) {
	for (int i = 0; i < 3; ++i) out[i] = p[0] * m[i] + p[1] * m[3 + i] + p[2] * m[6 + i] + m[9 + i];
}

uint32_t Hash(const uint8_t *p, size_t bytes, uint32_t seed) {
	uint64_t h = seed + 0x9E3779B97F4A7C15ull * bytes;
	for (; bytes >= 8; bytes -= 8, p += 8) { uint64_t v; std::memcpy(&v, p, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull; h ^= h >> 32; }
	uint64_t v = 0;
	std::memcpy(&v, p, bytes);
	h = (h ^ v) * 0xC4CEB9FE1A85EC53ull;
	return uint32_t(h ^ (h >> 32));
}

bool Perspective(const float *projection) { return projection[15] == 0.0f && projection[11] != 0.0f; }

// Where a place of the world is on the screen, in halves of its size. False behind the camera.
bool Screen(const float *view, const float *projection, const float (&place)[3], float (&out)[2]) {
	float eye[3], clip[4];
	Move(view, place, eye);
	for (int i = 0; i < 4; ++i) clip[i] = eye[0] * projection[i] + eye[1] * projection[4 + i] + eye[2] * projection[8 + i] + projection[12 + i];
	if (!(clip[3] > 1e-6f)) return false;
	out[0] = clip[0] / clip[3];
	out[1] = clip[1] / clip[3];
	return true;
}
bool Visible(const float (&p)[2]) { return std::fabs(p[0]) <= 1.0f && std::fabs(p[1]) <= 1.0f; }
float Apart(const float (&a)[2], const float (&b)[2]) { return std::max(std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1])) * 0.5f; }

bool Identity(const Matrix &m) {
	static const Matrix one{1, 0, 0, 0, 1, 0, 0, 0, 1};
	return m == one;
}

// Between two of them, the angle in radians.
float Turn(const Matrix &a, const Matrix &b) {
	float trace = 0;
	for (int row = 0; row < 3; ++row) {
		float la = 0, lb = 0, dot = 0;
		for (int i = 0; i < 3; ++i) { const float x = a[row * 3 + i], y = b[row * 3 + i]; la += x * x; lb += y * y; dot += x * y; }
		trace += la > 0 && lb > 0 ? dot / std::sqrt(la * lb) : 1.0f;
	}
	return std::acos(std::clamp((trace - 1.0f) * 0.5f, -1.0f, 1.0f));
}
}  // namespace

bool Carried(uint32_t command) {
	switch (command) {
	case Nop: case 0xFF: case Vaddr: case Iaddr: case PrimOp: case Bezier: case Spline: case BoundingBox: case Jump: case BJump: case Call: case Ret:
	case End: case Signal: case FinishOp: case Base: case OffsetAddr: case Origin: case BoneNumber: case BoneData: case LoadClut: case TransferStart:
		return false;
	default:
		return !(command >= WorldNumber && command <= TexGenData) && !(command >= ImmediateFirst && command <= ImmediateLast);
	}
}

uint32_t VertexSize(uint32_t vertexType) { return Of(vertexType).size; }

// What a picture draws into and from, one draw more.
static void Note(Picture &picture, const Draw &d) {
	if (std::none_of(picture.targets.begin(), picture.targets.end(), [&](const auto &t) { return t.address == d.target; }))
		picture.targets.push_back({d.target, d.clears, d.serial});
	if ((d.texture & 0x0F000000) == 0x04000000 && std::none_of(picture.sources.begin(), picture.sources.end(), [&](const auto &from) { return from.address == d.texture; }))
		picture.sources.push_back({d.texture, d.serial});
}

void Picture::Clear() {
	draws.clear(); words.clear(); matrices.clear(); data.clear(); palettes.clear(); targets.clear(); sources.clear();
	obstacle = nullptr;
}

const uint8_t *Picture::Vertices(const Draw &draw) const {
	// Where vertex 0 would be. Nothing before the first one used is read.
	return (const uint8_t *)((uintptr_t)(data.data() + draw.vertexAt) - (uintptr_t)draw.vertexFirst * VertexSize(draw.vertexType));
}

void Split(Picture &picture, size_t draws, Picture &rest) {
	rest.Clear();
	if (draws >= picture.draws.size()) return;
	const uint32_t word = picture.draws[draws].word;
	rest.start = picture.start;
	for (const auto &p : picture.palettes) if (p.word < word) {
		std::memcpy(rest.start.palette.data(), picture.data.data() + p.at, p.bytes);
		rest.start.paletteBytes = p.bytes;
	}
	for (uint32_t i = 0; i < word; ++i) rest.start.value[picture.words[i] >> 24] = picture.words[i];
	rest.words.assign(picture.words.begin() + word, picture.words.end());
	rest.draws.assign(picture.draws.begin() + draws, picture.draws.end());
	rest.obstacle = picture.obstacle;
	// Only what it uses goes along, or a title that is always ahead would carry all it ever drew.
	const auto keep = [&](uint32_t at, uint32_t bytes, uint32_t align) {
		rest.data.resize((rest.data.size() + align - 1) & ~(size_t)(align - 1));
		const uint32_t to = (uint32_t)rest.data.size();
		rest.data.insert(rest.data.end(), picture.data.begin() + at, picture.data.begin() + at + bytes);
		return to;
	};
	std::vector<uint32_t> matrices(picture.matrices.size(), None);
	const auto matrix = [&](uint32_t &index) {
		if (matrices[index] == None) { matrices[index] = (uint32_t)rest.matrices.size(); rest.matrices.push_back(picture.matrices[index]); }
		index = matrices[index];
	};
	uint32_t from = None, to = 0;
	rest.draws.front().extends = false;
	for (auto &d : rest.draws) {
		d.word -= word;
		// One that goes on with the vertices before it stays right behind them.
		if (d.vertexAt != from) { from = d.vertexAt; to = keep(d.vertexAt, d.vertexBytes, d.extends ? 1 : 16); }
		d.vertexAt = to;
		if (d.indexAt != None) d.indexAt = keep(d.indexAt, d.Count() << (((d.vertexType >> 11) & 3) - 1), 4);
		for (auto &m : d.matrix) matrix(m);
		for (int b = 0; b < d.bones; ++b) matrix(d.bone[b]);
	}
	for (const auto &p : picture.palettes) if (p.word >= word) rest.palettes.push_back({p.word - word, keep(p.at, p.bytes, 4), p.bytes});
	picture.words.resize(word);
	picture.draws.resize(draws);
	while (!picture.palettes.empty() && picture.palettes.back().word >= word) picture.palettes.pop_back();
	for (auto *part : {&picture, &rest}) {
		part->targets.clear();
		part->sources.clear();
		for (const auto &d : part->draws) Note(*part, d);
	}
}

void Recorder::Reset() {
	now_.Clear();
	now_.start = state_;
	wordsTaken_ = 0;
	cull_ = 0;
	for (auto &m : matrix_) m = None;
	for (auto &m : bone_) m = None;
	lastAt_ = None;
	lastBytes_ = 0;
}

// The cull mode that a run of draws ended with.
void Recorder::Settle() {
	const uint32_t op = cull_;
	cull_ = 0;
	if (op && ((op ^ state_.value[Cull]) & 1)) {
		state_.value[Cull] = op;
		now_.words.push_back(op);
	}
}

void Recorder::Finish(Picture &out) {
	Settle();
	std::swap(out, now_);
	Reset();
}

void Recorder::Carry(Picture &rest) {
	std::swap(rest, now_);
	wordsTaken_ = now_.draws.empty() ? 0 : now_.draws.back().word + now_.draws.back().words;
}

void Recorder::Palette(const void *data, uint32_t bytes) {
	state_.paletteBytes = std::min<uint32_t>(bytes, 2048);
	std::memcpy(state_.palette.data(), data, state_.palette.size());
}

void Recorder::Sync(const Registers &r) {
	Settle();
	for (uint32_t i = 0; i < 256; ++i) if (state_.value[i] != r.value[i]) {
		if (Carried(i)) now_.words.push_back((i << 24) | (r.value[i] & 0x00FFFFFF));
		state_.value[i] = r.value[i];
	}
	Follow(r.vertexAddress, r.indexAddress, r.offset);
	for (int k = 0; k < KindCount; ++k) if (std::memcmp(state_.matrix[k], r.matrix[k], KindSize[k] * 4)) {
		std::memcpy(state_.matrix[k], r.matrix[k], KindSize[k] * 4);
		stale_[k] = true;
	}
	for (int b = 0; b < MaxBones; ++b) if (std::memcmp(state_.bone + b * 12, r.bone + b * 12, 48)) {
		std::memcpy(state_.bone + b * 12, r.bone + b * 12, 48);
		staleBone_[b] = true;
	}
}

void Recorder::Follow(uint32_t vertexAddress, uint32_t indexAddress, uint32_t offset) {
	state_.vertexAddress = vertexAddress;
	state_.indexAddress = indexAddress;
	state_.offset = offset;
}

void Recorder::BoneWord(uint32_t op) {
	uint32_t &number = state_.value[BoneNumber];
	const uint32_t at = number & 0x7F;
	if (at < MaxBones * 12) {
		const float f = Float24(op);
		if (Bits(state_.bone[at]) != Bits(f)) { state_.bone[at] = f; staleBone_[at / 12] = true; }
	}
	number = (number & 0xFF000000) | ((at + 1) & 0x7F);
}

void Recorder::Take(uint32_t op, uint32_t pc, bool inside, bool extends) {
	const uint32_t command = op >> 24, data = op & 0x00FFFFFF;
	if (!inside) Settle();
	const uint32_t diff = state_.value[command] ^ op;
	switch (command) {
	case Vaddr: state_.value[command] = op; state_.vertexAddress = Relative(data); return;
	case Iaddr: state_.value[command] = op; state_.indexAddress = Relative(data); return;
	case Base: state_.value[command] = op; return;
	case OffsetAddr: state_.value[command] = op; state_.offset = op << 8; return;
	case Origin: state_.value[command] = op; state_.offset = pc; return;
	case PrimOp: state_.value[command] = op; Prim(op, extends); return;
	case Cull: if (inside) { cull_ = op; return; } break;
	case Bezier: case Spline: Obstacle("curved surfaces"); return;
	case Call:
		if (inside) if (const uint8_t *bone = memory_(Relative(op & 0x00FFFFFC), 48)) {
			for (int i = 0; i < 12; ++i) { uint32_t word; std::memcpy(&word, bone + i * 4, 4); BoneWord(word); }
		}
		return;
	case Nop: case 0xFF: case BoundingBox: case Jump: case BJump: case Ret: case End: case Signal: case FinishOp: case TransferStart: return;
	case BoneNumber: state_.value[command] = (op & 0xFF000000) | (op & 0x7F); return;
	case BoneData: BoneWord(op); return;
	case LoadClut: {
		now_.words.push_back(op);
		state_.value[command] = op;
		const uint32_t blocks = data & 0x7F, bytes = std::min<uint32_t>((blocks == 0x40 ? 0x40 : blocks & 0x3F) * 32, 2048);
		const uint32_t address = (state_.value[ClutAddress] & 0x00FFFFF0) | ((state_.value[ClutUpper] << 8) & 0x0F000000);
		if (const uint8_t *from = bytes ? memory_(address, bytes) : nullptr) {
			const uint32_t at = (uint32_t)now_.data.size();
			now_.data.insert(now_.data.end(), from, from + bytes);
			now_.palettes.push_back({(uint32_t)now_.words.size() - 1, at, bytes});
			std::memcpy(state_.palette.data(), from, bytes);
			state_.paletteBytes = bytes;
		}
		return;
	}
	default: break;
	}
	if (command >= WorldNumber && command <= TexGenData) {
		// World, view, projection, texture: a number and the data after it.
		const int kind = (command - WorldNumber) / 2;
		if (!((command - WorldNumber) & 1)) { state_.value[command] = (op & 0xFF000000) | (op & 0xF); return; }
		uint32_t &number = state_.value[command - 1];
		const uint32_t at = number & 0x00FFFFFF;
		if (at < (uint32_t)KindSize[kind]) {
			const float f = Float24(op);
			if (Bits(state_.matrix[kind][at]) != Bits(f)) { state_.matrix[kind][at] = f; stale_[kind] = true; }
		}
		number = (number & 0xFF000000) | ((at + 1) & 0x00FFFFFF);
		return;
	}
	if (command >= ImmediateFirst && command <= ImmediateLast) { Obstacle("immediate vertices"); return; }
	// These two do something each time.
	if (diff || (!inside && (command == TexSize || command == TexFlush))) {
		state_.value[command] = op;
		now_.words.push_back(op);
	}
}

uint32_t Recorder::Keep(const float *matrix, int size, uint32_t last) {
	if (last != None && !std::memcmp(now_.matrices[last].data(), matrix, size * 4)) return last;
	Matrix m{};
	std::memcpy(m.data(), matrix, size * 4);
	now_.matrices.push_back(m);
	return (uint32_t)now_.matrices.size() - 1;
}

// Where the vertices of a draw go that continues the last one: right behind its.
uint32_t Recorder::Extend(const uint8_t *vertices, uint32_t bytes) {
	Draw &last = now_.draws.back();
	uint32_t at = last.vertexAt + last.vertexBytes;
	if (at + bytes <= now_.data.size() && !std::memcmp(now_.data.data() + at, vertices, bytes)) return at;
	if (at != now_.data.size()) {
		// They were kept for a draw before that. Only the first of a run can be such.
		now_.data.resize((now_.data.size() + 15) & ~(size_t)15);
		const std::vector<uint8_t> copy(now_.data.begin() + last.vertexAt, now_.data.begin() + at);
		last.vertexAt = (uint32_t)now_.data.size();
		now_.data.insert(now_.data.end(), copy.begin(), copy.end());
		at = (uint32_t)now_.data.size();
	}
	now_.data.insert(now_.data.end(), vertices, vertices + bytes);
	return at;
}

void Recorder::Prim(uint32_t op, bool extends) {
	const uint32_t count = op & 0xFFFF, type = state_.value[VertexType] & 0x00FFFFFF;
	const Layout layout = Of(type);
	const uint32_t index = (type >> 11) & 3;
	const uint32_t vertexAddress = state_.vertexAddress, indexAddress = state_.indexAddress;
	if (!count) return;
	// Goes on where this one ends.
	if (index) state_.indexAddress += count << (index - 1);
	else state_.vertexAddress += count * layout.size;
	if (!layout.size) return;

	Draw d;
	uint32_t first = 0, used = count;
	const uint8_t *indices = nullptr;
	if (index) {
		indices = memory_(indexAddress, count << (index - 1));
		if (!indices) return;
		uint32_t low = ~0u, high = 0;
		for (uint32_t i = 0; i < count; ++i) {
			uint32_t v = 0;
			std::memcpy(&v, indices + (i << (index - 1)), (size_t)1 << (index - 1));
			low = std::min(low, v); high = std::max(high, v);
		}
		first = low;
		used = high - low + 1;
	}
	const uint64_t bytes = (uint64_t)used * layout.size;
	const uint8_t *vertices = bytes <= 0x04000000 ? memory_(vertexAddress + first * layout.size, (uint32_t)bytes) : nullptr;
	if (!vertices) return;

	d.op = (PrimOp << 24) | (op & 0x0007FFFF);
	d.vertexType = type;
	d.vertexAddress = vertexAddress;
	d.indexAddress = indexAddress;
	d.vertexFirst = first;
	d.texture = (state_.value[TextureEnable] & 1) ? (state_.value[TexAddress] & 0x00FFFFF0) | ((state_.value[TexWidth] << 8) & 0x0F000000) : 0;
	d.target = 0x04000000 | (state_.value[FrameBuffer] & 0x1FFFF0);
	d.word = wordsTaken_;
	d.words = (uint32_t)now_.words.size() - wordsTaken_;
	wordsTaken_ = (uint32_t)now_.words.size();

	const bool turned = cull_ && (state_.value[CullEnable] & 1) && ((cull_ ^ state_.value[Cull]) & 1);
	d.flipped = turned;
	d.splits = split_;
	split_ = false;
	// Where a run of them cannot be kept together it is drawn in parts.
	d.extends = extends && !d.splits && !index && !now_.draws.empty() && !now_.draws.back().Indexed() && now_.draws.back().vertexType == type && !d.words &&
		now_.draws.back().vertexAddress + now_.draws.back().vertexBytes == vertexAddress && (now_.draws.back().extends || now_.draws.back().vertexBytes);
	// The same vertices again: a model drawn in layers.
	if (d.extends) {
		d.vertexAt = lastAt_ = Extend(vertices, (uint32_t)bytes);
		lastAddress_ = vertexAddress;
		lastBytes_ = (uint32_t)bytes;
	} else if (lastAt_ != None && lastAddress_ == vertexAddress + first * layout.size && lastBytes_ == bytes && !std::memcmp(now_.data.data() + lastAt_, vertices, bytes)) {
		d.vertexAt = lastAt_;
	} else {
		// Aligned as in the console's memory.
		now_.data.resize((now_.data.size() + 15) & ~(size_t)15);
		d.vertexAt = lastAt_ = (uint32_t)now_.data.size();
		now_.data.insert(now_.data.end(), vertices, vertices + bytes);
		lastAddress_ = vertexAddress + first * layout.size;
		lastBytes_ = (uint32_t)bytes;
	}
	d.vertexBytes = (uint32_t)bytes;
	d.content = Hash(vertices, bytes, type);
	if (indices) {
		now_.data.resize((now_.data.size() + 3) & ~(size_t)3);
		d.indexAt = (uint32_t)now_.data.size();
		now_.data.insert(now_.data.end(), indices, indices + (count << (index - 1)));
		d.content = Hash(indices, count << (index - 1), d.content);
	}

	for (int k = 0; k < KindCount; ++k) {
		if (stale_[k] || matrix_[k] == None) { matrix_[k] = Keep(state_.matrix[k], KindSize[k], matrix_[k]); stale_[k] = false; }
		d.matrix[k] = matrix_[k];
	}
	d.bones = (uint8_t)layout.weights;
	for (int b = 0; b < d.bones; ++b) {
		if (staleBone_[b] || bone_[b] == None) { bone_[b] = Keep(state_.bone + b * 12, 12, bone_[b]); staleBone_[b] = false; }
		d.bone[b] = bone_[b];
	}

	for (int i = 0; i < 4; ++i) d.texture2D[i] = Float24(state_.value[TexScaleU + i]);
	float place[3];
	Position(vertices, type, layout, place);
	if (d.Through()) {
		std::memcpy(d.place, place, sizeof(place));
		// Clears come as rectangles in strips.
		if ((state_.value[ClearMode] & 1) && d.Shape() == 6 && !index) {
			float area = 0;
			for (uint32_t v = 0; v + 1 < count; v += 2) {
				float a[3], b[3];
				Position(vertices + v * layout.size, type, layout, a);
				Position(vertices + (v + 1) * layout.size, type, layout, b);
				const auto part = [](float p, float q, float most) { return std::fabs(std::clamp(q, 0.0f, most) - std::clamp(p, 0.0f, most)); };
				area += part(a[0], b[0], 480.0f) * part(a[1], b[1], 272.0f);
			}
			d.clears = area >= 480.0f * 272.0f * 0.9f;
		}
	} else {
		if (d.bones) {
			float skinned[3]{};
			for (uint32_t b = 0; b < d.bones; ++b) {
				const float weight = Weight(vertices, type, layout, b);
				float moved[3];
				Move(state_.bone + b * 12, place, moved);
				for (int i = 0; i < 3; ++i) skinned[i] += moved[i] * weight;
			}
			std::memcpy(place, skinned, sizeof(place));
		}
		Move(state_.matrix[World], place, d.place);
		d.perspective = Perspective(state_.matrix[Projection]);
	}
	d.serial = ++serial_;
	Note(now_, d);
	now_.draws.push_back(d);
}

Pairs Match(const Picture &before, const Picture &now) {
	Pairs out;
	out.partner.assign(now.draws.size(), None);

	const auto key = [](const Draw &d) {
		uint64_t h = d.content;
		for (uint64_t v : {(uint64_t)d.op, (uint64_t)d.texture}) h = (h ^ v) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
		return h;
	};
	struct Group { std::vector<uint32_t> before, now; };
	std::unordered_map<uint64_t, Group> groups;
	groups.reserve(now.draws.size());
	for (uint32_t i = 0; i < now.draws.size(); ++i) if (now.draws[i].perspective) {
		groups[key(now.draws[i])].now.push_back(i);
		++out.draws;
		out.vertices += now.draws[i].Count();
	}
	for (uint32_t i = 0; i < before.draws.size(); ++i) if (before.draws[i].perspective) {
		if (const auto g = groups.find(key(before.draws[i])); g != groups.end()) g->second.before.push_back(i);
	}

	struct Offer { float distance; uint32_t order, before, now; };
	std::vector<Offer> offers;
	std::vector<uint8_t> taken(before.draws.size());
	for (auto &[id, g] : groups) {
		if (g.before.empty()) continue;
		if (g.before.size() == 1 && g.now.size() == 1) { out.partner[g.now[0]] = g.before[0]; continue; }
		// Several of the same: each goes to the nearest one, by order where they are at the same place.
		const size_t reach = g.before.size() * g.now.size() > 65536 ? 16 : ~(size_t)0;
		offers.clear();
		for (size_t n = 0; n < g.now.size(); ++n) for (size_t b = 0; b < g.before.size(); ++b) {
			const size_t order = n > b ? n - b : b - n;
			if (order > reach) continue;
			const auto &p = now.draws[g.now[n]].place, &q = before.draws[g.before[b]].place;
			const float x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2], distance = x * x + y * y + z * z;
			offers.push_back({std::isfinite(distance) ? distance : INFINITY, (uint32_t)order, g.before[b], g.now[n]});
		}
		std::stable_sort(offers.begin(), offers.end(), [](const Offer &a, const Offer &b) {
			return a.distance != b.distance ? a.distance < b.distance : a.order < b.order; });
		for (const auto &o : offers) if (!taken[o.before] && out.partner[o.now] == None) { taken[o.before] = 1; out.partner[o.now] = o.before; }
	}

	// Matrices with the same content are one. Those that a draw uses together belong to one thing, like the
	// bones of a body, whose parts must not go different ways.
	const size_t count = now.matrices.size();
	std::vector<uint32_t> id(count), thing(count);
	{
		std::unordered_map<uint64_t, uint32_t> seen;
		seen.reserve(count);
		for (uint32_t m = 0; m < count; ++m) {
			const auto *bytes = (const uint8_t *)now.matrices[m].data();
			const uint64_t h = (uint64_t)Hash(bytes, sizeof(Matrix), 1) << 32 | Hash(bytes, sizeof(Matrix), 2);
			id[m] = seen.emplace(h, m).first->second;
			thing[m] = m;
		}
	}
	const auto root = [&](uint32_t m) { while (thing[m] != m) m = thing[m] = thing[thing[m]]; return m; };
	const auto first = [&](const Draw &d) { return id[d.bones ? d.bone[0] : d.matrix[World]]; };
	for (const Draw &d : now.draws) if (d.perspective) {
		for (int b = 1; b < d.bones; ++b) thing[root(id[d.bone[b]])] = root(id[d.bone[0]]);
		if (d.bones && !Identity(now.matrices[d.matrix[World]])) thing[root(id[d.matrix[World]])] = root(id[d.bone[0]]);
	}

	// How far the scene moves on the screen, for each camera.
	struct Camera { std::vector<std::pair<float, uint32_t>> steps; uint32_t total = 0; bool cut = false; };
	std::unordered_map<uint32_t, Camera> cameras;
	const auto middle = [](Camera &c) {
		std::sort(c.steps.begin(), c.steps.end());
		uint32_t sum = 0;
		for (const auto &[step, vertices] : c.steps) if ((sum += vertices) * 2 >= c.total) return step;
		return 0.0f;
	};
	Camera all;
	struct Weight { uint32_t vertices = 0, jumped = 0; };
	std::vector<Weight> weights(count);
	for (size_t i = 0; i < now.draws.size(); ++i) {
		const Draw &d = now.draws[i];
		if (!d.perspective) continue;
		Weight &weight = weights[root(first(d))];
		weight.vertices += d.Count();
		const uint32_t p = out.partner[i];
		if (p == None) continue;
		const Draw &b = before.draws[p];
		const float *view = now.matrices[d.matrix[View]].data(), *projection = now.matrices[d.matrix[Projection]].data();
		float here[2], there[2], own[2];
		const bool a = Screen(view, projection, d.place, here);
		const bool c = Screen(before.matrices[b.matrix[View]].data(), before.matrices[b.matrix[Projection]].data(), b.place, there);
		const bool o = Screen(view, projection, b.place, own);
		if ((a && Visible(here)) || (c && Visible(there))) {
			const float step = a && c ? std::min(Apart(here, there), 1.0f) : 1.0f;
			for (Camera *to : {&all, &cameras[id[d.matrix[View]]]}) { to->steps.push_back({step, d.Count()}); to->total += d.Count(); }
		}
		bool jumps = ((a && Visible(here)) || (o && Visible(own))) && (!a || !o || Apart(here, own) > JumpStep);
		const auto turns = [&](uint32_t from, uint32_t to) { return before.matrices[from] != now.matrices[to] && Turn(before.matrices[from], now.matrices[to]) > JumpTurn; };
		if (d.bones) for (int k = 0; k < d.bones && !jumps; ++k) jumps = turns(b.bone[k], d.bone[k]);
		else jumps = jumps || turns(b.matrix[World], d.matrix[World]);
		if (jumps) weight.jumped += d.Count();
	}
	out.step = middle(all);
	out.cut = out.step > CutStep;
	for (auto &[view, camera] : cameras) camera.cut = middle(camera) > CutStep;

	out.was.assign(count, None);
	out.stays.assign(now.draws.size(), 0);
	for (size_t i = 0; i < now.draws.size(); ++i) {
		const Draw &d = now.draws[i];
		if (!d.perspective) continue;
		const auto camera = cameras.find(id[d.matrix[View]]);
		const Weight &weight = weights[root(first(d))];
		const uint32_t p = out.partner[i];
		const bool jumped = weight.jumped > weight.vertices * JumpShare;
		if (jumped && p != None) ++out.jumped;
		// Under a camera that jumped by itself, like a mirror's, nothing is in between.
		if (jumped || (camera != cameras.end() && camera->second.cut)) {
			out.stays[i] = 1 + (camera == cameras.end() || !camera->second.cut);
			out.partner[i] = None;
		}
		if (p == None) continue;
		const Draw &b = before.draws[p];
		if (out.partner[i] != None) {
			++out.paired;
			out.pairedVertices += d.Count();
			for (int k = 0; k < d.bones; ++k) if (uint32_t &was = out.was[id[d.bone[k]]]; was == None) was = b.bone[k];
			if (uint32_t &was = out.was[id[d.matrix[World]]]; was == None) was = b.matrix[World];
		}
		if (out.stays[i] != 1) for (int k : {View, Projection}) if (uint32_t &was = out.was[id[d.matrix[k]]]; was == None) was = b.matrix[k];
	}
	for (uint32_t m = 0; m < count; ++m) if (id[m] != m) out.was[m] = out.was[id[m]];

	std::vector<uint32_t> still(count, None);  // The one before that this one is the same as.
	const auto moved = [&](const Way &way) {
		if (way.from == None || still[way.to] == way.from) return false;
		if (before.matrices[way.from] != now.matrices[way.to]) return true;
		still[way.to] = way.from;
		return false;
	};
	for (size_t i = 0; i < now.draws.size() && !out.moves; ++i) {
		const Draw &d = now.draws[i];
		if (!d.perspective) continue;
		for (int k = 0; k < KindCount; ++k) out.moves |= moved(MatrixWay(before, now, out, i, k));
		for (int b = 0; b < d.bones; ++b) out.moves |= moved(BoneWay(before, now, out, i, b));
		float slid[4];
		Texture2D(before, now, out, i, 0.5f, slid);
		out.moves |= std::memcmp(slid, d.texture2D, sizeof(slid)) != 0;
	}
	return out;
}

Way MatrixWay(const Picture &before, const Picture &now, const Pairs &pairs, size_t draw, int kind) {
	const Draw &d = now.draws[draw];
	const uint32_t to = d.matrix[kind], p = pairs.partner[draw];
	uint32_t from = p != None ? before.draws[p].matrix[kind] : None;
	if (p == None && d.perspective) {
		// What stays has its place, and still the camera in between unless that is what jumped.
		const bool camera = kind == View || kind == Projection;
		if (camera ? pairs.stays[draw] != 1 : kind == World && !pairs.stays[draw]) from = pairs.was[to];
	}
	if (from != None && kind == TexGen) {
		// A texture that starts over from its other side did not move back across.
		const Matrix &a = before.matrices[from], &b = now.matrices[to];
		if (std::max({std::fabs(a[9] - b[9]), std::fabs(a[10] - b[10]), std::fabs(a[11] - b[11])}) > 0.5f) from = None;
	}
	return {from, to};
}

Way BoneWay(const Picture &before, const Picture &now, const Pairs &pairs, size_t draw, int bone) {
	const uint32_t p = pairs.partner[draw], to = now.draws[draw].bone[bone];
	return {p != None ? before.draws[p].bone[bone] : pairs.stays[draw] ? None : pairs.was[to], to};
}

void Pose(const Picture &before, const Picture &now, Way way, int size, float phase, float *out) {
	const Matrix &to = now.matrices[way.to];
	if (way.from == None || phase >= 1.0f) { std::memcpy(out, to.data(), size * sizeof(float)); return; }
	const Matrix &from = before.matrices[way.from];
	for (int i = 0; i < size; ++i) out[i] = from[i] == to[i] ? to[i] : from[i] + (to[i] - from[i]) * phase;
}

void Texture2D(const Picture &before, const Picture &now, const Pairs &pairs, size_t draw, float phase, float (&out)[4]) {
	const Draw &d = now.draws[draw];
	std::memcpy(out, d.texture2D, sizeof(out));
	const uint32_t p = pairs.partner[draw];
	if (p == None || phase >= 1.0f) return;
	const auto &from = before.draws[p].texture2D;
	for (int i = 0; i < 4; ++i) if (from[i] != out[i] && std::fabs(from[i] - out[i]) <= 0.5f) out[i] = from[i] + (out[i] - from[i]) * phase;
}
}  // namespace PspllrFrameReplay
