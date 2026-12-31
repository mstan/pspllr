// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "GPU/Common/PspllrFrameMotion.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <cstdio>
#include <cstring>
#include <optional>
#include <initializer_list>
#include <iterator>
#include <vector>
#include "Common/GPU/Shader.h"
#include "Common/GPU/ShaderWriter.h"
#include "Common/GPU/thin3d.h"
#include "Common/TimeUtil.h"
#include "Core/HW/Display.h"
#include "Core/PspllrMods.h"
#if PSPLLR_ENABLE_VISUAL_REMIX
#include "Core/PspllrRemix.h"
#include "Core/PspllrRemixHost.h"
#endif
#include "GPU/Common/FramebufferManagerCommon.h"
#include "GPU/Common/PspllrFrameReplay.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUCommonHW.h"
#include "GPU/GPUState.h"
#include "retro_presentation/frame_motion.h"

namespace PspllrFrameMotion {
const char *const Reasons[] = {"shown", "no scene", "no history", "unsteady", "no room", "late",
	"movie", "no frame limit", "part of an image", "size", "multisampled", "no memory", "remixed beside the title", "cut", "nothing moves"};
// Why there is no scene to work with, after the shared reasons.
enum { Movie = RETRO_FRAME_MOTION_REASONS, NoLimit, Part, Size, Multisampled, NoMemory, Beside, Cut, Still, ReasonEnd };
const int ReasonCount = ReasonEnd;
std::vector<const char *> obstacles{"none"};
static_assert(sizeof(Reasons) / sizeof(*Reasons) == ReasonEnd);

namespace {
constexpr double Field = 1.001 / 60.0;

enum Step { Levels, Search, Agree, Smooth, Warp, Finish, StepCount };
const char *const StepText[StepCount] = {RETRO_FRAME_MOTION_LEVELS, RETRO_FRAME_MOTION_SEARCH, RETRO_FRAME_MOTION_AGREE,
	RETRO_FRAME_MOTION_SMOOTH, RETRO_FRAME_MOTION_WARP, RETRO_FRAME_MOTION_FINISH};
const char *const StepTag[StepCount] = {"motion levels", "motion search", "motion agree", "motion smooth", "motion warp", "motion finish"};

struct Uniforms { float size[4], time[4], veil[4], out[4]; };
const UniformBufferDesc uniformDesc{sizeof(Uniforms), {
	{"fm_size", -1, -1, UniformType::FLOAT4, 0},
	{"fm_time", -1, -1, UniformType::FLOAT4, 16},
	{"fm_veil", -1, -1, UniformType::FLOAT4, 32},
	{"fm_out", -1, -1, UniformType::FLOAT4, 48},
}};
const SamplerDef samplerDefs[] = {
	{0, "input0", SamplerFlags::ARRAY_ON_VULKAN}, {1, "input1", SamplerFlags::ARRAY_ON_VULKAN}, {2, "input2", SamplerFlags::ARRAY_ON_VULKAN}};
const InputDef inputDefs[] = {{"vec2", "a_position", Draw::SEM_POSITION}, {"vec2", "a_texcoord0", Draw::SEM_TEXCOORD0}};
const VaryingDef varyingDefs[] = {{"vec2", "v_texcoord", Draw::SEM_TEXCOORD0, 0, "highp"}};

template <class T> void Drop(T *&object) { if (object) object->Release(); object = nullptr; }

struct Picture {  // An image of ours and its size.
	Draw::Framebuffer *image = nullptr;
	int w = 0, h = 0;
	bool Size(Draw::DrawContext *draw, int width, int height, const char *tag) {
		if (image && w == width && h == height) return true;
		Drop(image);
		w = width; h = height;
		image = draw->CreateFramebuffer({width, height, 1, 1, 0, false, tag});
		return image != nullptr;
	}
};

// One of the title's images.
struct Target {
	uint32_t address = 0;
	Composition drawn;
	uint64_t used = 0;
	Picture copy;           // The scene before the title's 2D.
};

// Takes the place of one of the title's images while a picture is drawn again.
struct Spare {
	uint32_t address = 0, format = 0;
	int w = 0, h = 0;
	uint64_t used = 0;
	Draw::Framebuffer *image = nullptr;
	// What was in the title's before some draw began to change it, for the pictures that went on from that or read
	// it: by the time one is drawn again the title may be far into the next.
	struct Copy { Draw::Framebuffer *image = nullptr; uint64_t serial = 0; };
	std::vector<Copy> copies;
	uint64_t round = 0;     // When the last one was made.
};

struct State {
	Draw::DrawContext *draw = nullptr;
	PspllrFrameReplay::Picture pictures[2];  // What the title drew: the one before and the new one.
	PspllrFrameReplay::Pairs pairs;
	std::vector<Spare> spares;
	Draw::Framebuffer *redrawn = nullptr;
	const char *obstacle = "no picture before";
	bool redraw = false, known = false;
	int waited = 0;
	uint64_t round = 1;     // Goes up when the title begins another picture.
	uint32_t target = 0, cleared = 0;  // Of the last draw, and of the last full clear.
	Draw::Pipeline *pipelines[StepCount]{};
	Draw::SamplerState *linear = nullptr;
	bool tried = false, able = false;
	Target targets[4];
	uint64_t clock = 0;
	Picture levels[2], search, agree, flow, warped, result;
	int now = 0;  // Which of the levels is the new picture's.
	retro_frame_motion_cadence cadence{};
	retro_frame_motion_slot slots[RETRO_FRAME_MOTION_MAX_SLOTS]{};
	int count = 0;
	unsigned long long epoch = 0;
	int w = 0, h = 0;
	double aspect = 0, lastDue = 0, cost = 0.001;
	uint32_t lastVblank = 0;
	const VirtualFramebuffer *display = nullptr;
	retro_frame_motion_veil veil{};  // Over the scene of the new picture.
	bool making = false, engaged = false, split = false, usable = false;
	std::deque<Held> held;
	std::vector<Held> free;      // Their images, to be used again.
	const Held *showing = nullptr;
	double lastAt = 0;           // Of the last one that was held.
	int behind = 0;              // Pictures in a row that the title had no time left at.
	int delay = 0, delayNeeded = 0, delayCount = 0;        // Fields, and the most that the last pictures needed.
	std::array<uint8_t, 60> fits{};  // How many there was time to make for the last pictures.
	int usual = 255;             // And for nine in ten of them.
	int catching = 0;            // Pictures for which the title may still be making up for time it lost.
	uint32_t fitCount = 0;
#if PSPLLR_ENABLE_VISUAL_REMIX
	PspllrRemixHost::Picture remixed;  // Of the one that Make made.
#endif
};
State s;

FramebufferManagerCommon *Manager() { return gpu ? gpu->GetFramebufferManagerCommon() : nullptr; }

// Part of the image the display shows, in its own pixels.
void VisibleSize(const VirtualFramebuffer &image, int &w, int &h) {
	w = image.bufferWidth ? 480 * image.renderWidth / image.bufferWidth : 0;
	h = image.bufferHeight ? 272 * image.renderHeight / image.bufferHeight : 0;
}

Target *Find(uint32_t address, bool add) {
	Target *oldest = &s.targets[0];
	for (auto &t : s.targets) {
		if (t.address == address) { t.used = ++s.clock; return &t; }
		if (t.used < oldest->used) oldest = &t;
	}
	if (!add) return nullptr;
	oldest->drawn.Fresh();
	oldest->address = address;
	oldest->used = ++s.clock;
	return oldest;
}

Draw::Pipeline *Build(Step step, Draw::ShaderModule *vs, Draw::InputLayout *layout) {
	const auto &language = s.draw->GetShaderLanguageDesc();
	std::vector<char> text(65536);
	ShaderWriter writer(text.data(), language, ShaderStage::Fragment);
	writer.HighPrecisionFloat();
	writer.DeclareSamplers(samplerDefs);
	// Declared here because the steps' functions stand before main().
	const char *load, *linear;
	switch (language.shaderLanguage) {
	case HLSL_D3D11:
		writer.C("cbuffer base : register(b0) { vec4 fm_size; vec4 fm_time; vec4 fm_veil; vec4 fm_out; };\n");
		load = "#define FM_LOAD%d(p) input%d.Load(int3(p, 0))\n";
		linear = "#define FM_LINEAR%d(uv) input%d.SampleLevel(input%dSamp, (uv) * fm_out.zw, 0.0)\n";
		break;
	case GLSL_VULKAN:
		writer.C("layout(std140, set = 0, binding = 0) uniform bufferVals { vec4 fm_size; vec4 fm_time; vec4 fm_veil; vec4 fm_out; };\n");
		load = "#define FM_LOAD%d(p) texelFetch(input%d, ivec3(p, 0), 0)\n";
		linear = "#define FM_LINEAR%d(uv) textureLod(input%d, vec3((uv) * fm_out.zw, 0.0), 0.0)\n";
		break;
	default:
		writer.C("uniform vec4 fm_size;\nuniform vec4 fm_time;\nuniform vec4 fm_veil;\nuniform vec4 fm_out;\n");
		load = "#define FM_LOAD%d(p) texelFetch(input%d, p, 0)\n";
		linear = "#define FM_LINEAR%d(uv) textureLod(input%d, (uv) * fm_out.zw, 0.0)\n";
		break;
	}
	for (int i = 0; i < 3; i++) {
		writer.F(load, i, i);
		if (i < 2) writer.F(linear, i, i, i);
	}
	writer.C(RETRO_FRAME_MOTION_COMMON).W(StepText[step]);
	writer.BeginFSMain(Slice<UniformDef>::empty(), varyingDefs);
	writer.C("  vec4 outColor = fm_step(floor(v_texcoord * fm_out.xy) + vec2(0.5, 0.5));\n");
	writer.EndFSMain("outColor");
	Draw::ShaderModule *fs = s.draw->CreateShaderModule(ShaderStage::Fragment, language.shaderLanguage,
		(const uint8_t *)text.data(), strlen(text.data()), StepTag[step]);
	if (!fs) return nullptr;
	auto *blend = s.draw->CreateBlendState({false, 0xF});
	auto *depth = s.draw->CreateDepthStencilState({});
	auto *raster = s.draw->CreateRasterState({});
	const Draw::PipelineDesc desc{Draw::Primitive::TRIANGLE_STRIP, {vs, fs}, layout, depth, blend, raster, &uniformDesc, samplerDefs};
	auto *pipeline = s.draw->CreateGraphicsPipeline(desc, StepTag[step]);
	Drop(raster); Drop(depth); Drop(blend); Drop(fs);
	return pipeline;
}

const char *Prepare() {
	const auto &language = s.draw->GetShaderLanguageDesc();
	if (ShaderLanguageIsOpenGL(language.shaderLanguage) && (!language.texelFetch || (language.gles && !language.glslES30)))
		return "it needs OpenGL 3 or OpenGL ES 3";
	std::vector<char> text(8192);
	ShaderWriter writer(text.data(), language, ShaderStage::Vertex);
	writer.BeginVSMain(inputDefs, Slice<UniformDef>::empty(), varyingDefs);
	writer.C("  v_texcoord = a_texcoord0;\n  gl_Position = vec4(a_position, 0.0, 1.0);\n");
	writer.EndVSMain(varyingDefs);
	Draw::ShaderModule *vs = s.draw->CreateShaderModule(ShaderStage::Vertex, language.shaderLanguage,
		(const uint8_t *)text.data(), strlen(text.data()), "motion");
	if (!vs) return "its vertex shader does not compile";
	auto *layout = s.draw->CreateInputLayout({16, {
		{Draw::SEM_POSITION, Draw::DataFormat::R32G32_FLOAT, 0}, {Draw::SEM_TEXCOORD0, Draw::DataFormat::R32G32_FLOAT, 8}}});
	bool complete = true;
	for (int i = 0; i < StepCount && complete; i++) complete = (s.pipelines[i] = Build((Step)i, vs, layout)) != nullptr;
	Drop(layout); Drop(vs);
	if (!complete) return "its shaders do not compile";
	Draw::SamplerStateDesc desc{};
	desc.magFilter = desc.minFilter = Draw::TextureFilter::LINEAR;
	desc.mipFilter = Draw::TextureFilter::NEAREST;
	desc.wrapU = desc.wrapV = desc.wrapW = Draw::TextureAddressMode::CLAMP_TO_EDGE;
	s.linear = s.draw->CreateSamplerState(desc);
	return s.linear ? nullptr : "it has no linear filtering";
}

void Run(Step step, const Picture &out, float phase, std::initializer_list<Draw::Framebuffer *> inputs, float usedX = 1, float usedY = 1) {
	using namespace Draw;
	s.draw->BindFramebufferAsRenderTarget(out.image, {RPAction::DONT_CARE, RPAction::DONT_CARE, RPAction::DONT_CARE}, StepTag[step]);
	const Viewport viewport{0, 0, (float)out.w, (float)out.h, 0.0f, 1.0f};
	s.draw->SetViewport(viewport);
	s.draw->SetScissorRect(0, 0, out.w, out.h);
	int slot = 0;
	for (auto *input : inputs) {
		s.draw->BindFramebufferAsTexture(input, slot, Aspect::COLOR_BIT, 0);
		s.draw->BindSamplerStates(slot++, 1, &s.linear);
	}
	const Uniforms uniforms{{(float)s.w, (float)s.h, (float)retro_frame_motion_tile(s.h), (float)retro_frame_motion_tile_log2(s.h)},
		{phase, s.veil.slack, 0, 0}, {s.veil.color[0], s.veil.color[1], s.veil.color[2], s.veil.left}, {(float)out.w, (float)out.h, usedX, usedY}};
	s.draw->BindPipeline(s.pipelines[step]);
	s.draw->UpdateDynamicUniformBuffer(&uniforms, sizeof(uniforms));
	const float quad[16] = {-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1};
	s.draw->DrawUP(quad, 4);
}

// Around drawing of ours between two draws of the title's.
class Aside {
public:
	Aside() : dirty_(gstate_c.dirty), image_(Manager()->GetCurrentRenderVFB()) { s.draw->Invalidate(InvalidationFlags::CACHED_RENDER_STATE); }
	~Aside() {
		s.draw->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);
		const bool there = Manager()->PspllrResume(image_, "after motion");
		Disturbed(there ? dirty_ : dirty_ | DIRTY_FRAMEBUF);
	}
private:
	const uint64_t dirty_;
	VirtualFramebuffer *const image_;
};

bool SizeImages() {
	const int tile = retro_frame_motion_tile(s.h), gw = retro_frame_motion_grid(s.w, tile), gh = retro_frame_motion_grid(s.h, tile);
	bool good = true;
	for (auto &levels : s.levels) good = levels.Size(s.draw, s.w, retro_frame_motion_levels_height(s.h), "motion levels") && good;
	for (auto *grid : {&s.search, &s.agree, &s.flow}) good = grid->Size(s.draw, gw, gh, "motion grid") && good;
	for (auto *full : {&s.warped, &s.result}) good = full->Size(s.draw, s.w, s.h, "motion picture") && good;
	return good;
}
}  // namespace

bool Active(Draw::DrawContext *draw) {
	if (!PspllrMods::Get().frameInterpolation || !draw) {
		if (recorder) {
			recorder->Reset();
			recorder = nullptr;
			s.obstacle = "it was not kept";
		}
		return active = false;
	}
	if (!s.tried) {
		s.tried = true;
		s.draw = draw;
		unavailable = Prepare();
		s.able = !unavailable;
		if (unavailable) std::fprintf(stderr, "PSPLLR: no frame interpolation on this device, %s. The original pictures are shown.\n", unavailable);
	}
	if (s.able && redraws && !recorder && hardware) hardware->PspllrStartRecorder();
	if (!redraws) recorder = nullptr;
	return active = s.able;
}

void Notice(const Batch &batch, int vertices) {
#if PSPLLR_ENABLE_VISUAL_REMIX
	// Also without this feature, and for a picture that is drawn again.
	if (PspllrRemix::Active()) PspllrRemixHost::Notice(batch, vertices);
#endif
	if (!active) return;
	auto *manager = Manager();
	auto *image = manager ? manager->GetCurrentRenderVFB() : nullptr;
	if (!image || !image->fbo || image->bufferWidth < 480 || image->bufferHeight < 272) return;
	Target &t = *Find(image->fb_address, true);
	Source source = Source::Other;
	if (batch.covers && batch.texture) {
		if (const auto *from = manager->GetVFBAt(batch.texture)) {
			const Target *known = from->fb_address == image->fb_address ? nullptr : Find(from->fb_address, false);
			source = from->fb_address == image->fb_address ? Source::Itself : known && known->drawn.Scene() ? Source::Scene : Source::Other;
		}
	}
	if (!t.drawn.Notice(batch, source)) return;
	int w, h;
	VisibleSize(*image, w, h);
	if (w <= 0 || h <= 0 || image->fbo->MultiSampleLevel() > 0 || !t.copy.Size(s.draw, w, h, "motion scene")) { t.drawn.Lost(); return; }
	const Watch watch(PlaceSceneCopy);
	// This is in the middle of a flush, which needs them at once.
	const uint64_t before = gstate_c.dirty;
	s.draw->CopyFramebufferImage(image->fbo, 0, 0, 0, 0, t.copy.image, 0, 0, 0, 0, w, h, 1, Draw::Aspect::COLOR_BIT, "motion scene");
	manager->RebindFramebuffer("after motion scene");
	Disturbed(before & ~lent);
	Lend();
}

static void CopyImage(Draw::Framebuffer *from, Draw::Framebuffer *to, int w, int h) {
	s.draw->CopyFramebufferImage(from, 0, 0, 0, 0, to, 0, 0, 0, 0, w, h, 1, Draw::Aspect::COLOR_BIT, "motion drawn again");
	if (from->HasDepthStencil() && to->HasDepthStencil() && s.draw->GetDeviceCaps().framebufferDepthCopySupported)
		s.draw->CopyFramebufferImage(from, 0, 0, 0, 0, to, 0, 0, 0, 0, w, h, 1, Draw::Aspect::DEPTH_BIT, "motion drawn again");
}

static void DropSpare(Spare &spare) {
	Drop(spare.image);
	for (auto &copy : spare.copies) Drop(copy.image);
	spare.copies.clear();
	spare.round = 0;
}

static bool Within(const VirtualFramebuffer &v, uint32_t address) {
	return address >= v.fb_address && address < v.fb_address + v.BufferByteSize(RASTER_COLOR);
}
static const PspllrFrameReplay::Picture::Target *Drawn(const PspllrFrameReplay::Picture &picture, const VirtualFramebuffer &v) {
	const PspllrFrameReplay::Picture::Target *first = nullptr;
	for (const auto &t : picture.targets) if (Within(v, t.address) && (!first || t.first < first->first)) first = &t;
	return first;
}

static Spare &SpareFor(const VirtualFramebuffer &v) {
	auto spare = std::find_if(s.spares.begin(), s.spares.end(), [&](const Spare &p) { return p.address == v.fb_address && p.format == (uint32_t)v.fb_format; });
	if (spare == s.spares.end()) spare = s.spares.insert(spare, Spare{v.fb_address, (uint32_t)v.fb_format});
	spare->used = ++s.clock;
	if (spare->w != v.renderWidth || spare->h != v.renderHeight) {
		DropSpare(*spare);
		spare->w = v.renderWidth; spare->h = v.renderHeight;
	}
	return *spare;
}

static bool Have(Draw::Framebuffer *&image, const Spare &spare) {
	if (!image) image = s.draw->CreateFramebuffer({spare.w, spare.h, 1, 1, 0, true, "motion drawn again"});
	return image != nullptr;
}

void BeforeDraw(const PspllrFrameReplay::Draw &d) {
	if (d.clears && d.target != s.cleared) { s.cleared = d.target; ++s.round; }
	else if (d.target == s.target) return;
	s.target = d.target;
	for (VirtualFramebuffer *v : Manager()->GetVFBs()) {
		if (!v->fbo || v->fbo->MultiSampleLevel() > 0 || !Within(*v, d.target)) continue;
		Spare &spare = SpareFor(*v);
		if (spare.round == s.round) continue;
		spare.round = s.round;
		// Nothing asks for what is older than the picture the title is drawing.
		const auto &now = recorder->Now();
		const uint64_t oldest = now.draws.empty() ? recorder->Serial() : now.draws.front().serial;
		auto copy = std::find_if(spare.copies.begin(), spare.copies.end(), [&](const auto &c) { return c.serial < oldest; });
		if (copy == spare.copies.end()) {
			if (spare.copies.size() >= 4) copy = std::min_element(spare.copies.begin(), spare.copies.end(), [](const auto &a, const auto &b) { return a.serial < b.serial; });
			else copy = spare.copies.insert(copy, Spare::Copy{});
		}
		copy->serial = 0;
		if (!Have(copy->image, spare)) continue;
		const Watch watch(PlaceImageCopy);
		gpu->Flush();
		const uint64_t before = gstate_c.dirty;
		CopyImage(v->fbo, copy->image, spare.w, spare.h);
		copy->serial = d.serial;
		Manager()->RebindFramebuffer("after motion copy");
		Disturbed(before);
	}
}

// How a picture uses one of the title's images.
struct Use {
	bool drawn = false;
	int copy = -1;               // What it has to begin with, -1 for nothing or the image itself.
	const char *missing = nullptr;
};
static Use How(const PspllrFrameReplay::Picture &picture, const VirtualFramebuffer &v, const Spare &spare) {
	Use use;
	const auto *drawn = Drawn(picture, v);
	uint64_t read = 0;
	for (const auto &from : picture.sources) if (Within(v, from.address & 0x041FFFFF) && (!read || from.first < read)) read = from.first;
	use.drawn = drawn != nullptr;
	if (drawn && drawn->cleared && (!read || read > drawn->first)) return use;
	const uint64_t from = drawn ? drawn->first : picture.draws.back().serial;
	uint64_t best = ~0ull;
	for (size_t i = 0; i < spare.copies.size(); ++i) if (const uint64_t at = spare.copies[i].serial; at >= from && at < best) { best = at; use.copy = (int)i; }
	if (drawn && best != drawn->first) { use.copy = -1; use.missing = "it goes on from an image that was not kept"; }
	if (!drawn && use.copy < 0 && Drawn(recorder->Now(), v)) use.missing = "it reads an image that was not kept";
	return use;
}

// Calls use(image, its spare, how) for all images of a picture. Null, or why one cannot be had.
template <class Each> static const char *ForImages(const PspllrFrameReplay::Picture &picture, Each &&each) {
	for (VirtualFramebuffer *v : Manager()->GetVFBs()) {
		if (!v->fbo) continue;
		if (!Drawn(picture, *v) && std::none_of(picture.sources.begin(), picture.sources.end(), [&](const auto &from) { return Within(*v, from.address & 0x041FFFFF); })) continue;
		if (v->fbo->MultiSampleLevel() > 0) return "its images are multisampled";
		Spare &spare = SpareFor(*v);
		const Use use = How(picture, *v, spare);
		if (use.missing) return use.missing;
		if (const char *why = each(v, spare, use)) return why;
	}
	return nullptr;
}

// What the title drew for this picture goes to s.pictures[1]. Null, or why it cannot be drawn again.
static const char *Take(const VirtualFramebuffer *image) {
	std::swap(s.pictures[0], s.pictures[1]);
	++s.round;
	auto &now = s.pictures[1];
	hardware->PspllrRecordPalette(*recorder);
	recorder->Finish(now);
	const uint32_t address = image ? image->fb_address : 0;
	const auto end = std::find_if(now.draws.rbegin(), now.draws.rend(), [&](const auto &d) { return d.target == address; });
	if (end == now.draws.rend()) {
		// An older picture is shown again while the title draws the next one, or nothing here is drawn by the GE.
		if (!now.draws.empty() && ++s.waited <= 4) recorder->Carry(now);
		return "nothing was drawn into it";
	}
	s.waited = 0;
	if (end != now.draws.rbegin()) {
		PspllrFrameReplay::Picture rest;
		PspllrFrameReplay::Split(now, now.draws.rend() - end, rest);
		recorder->Carry(rest);
	}
	if (now.obstacle) return now.obstacle;
	if (const char *why = hardware->PspllrReplayObstacle()) return why;
	return ForImages(now, [](VirtualFramebuffer *, Spare &, const Use &) -> const char * { return nullptr; });
}

static uint8_t Number(const char *obstacle) {
	if (!obstacle) return 0;
	for (size_t i = 0; i < obstacles.size(); ++i) if (!std::strcmp(obstacles[i], obstacle)) return (uint8_t)i;
	if (obstacles.size() < 255) obstacles.push_back(obstacle);
	return (uint8_t)(obstacles.size() - 1);
}

int NextPicture(double due, double rate, uint32_t vblank) {
	const Watch watch(PlaceDecide);
	const double now = time_now_d();
	const uint32_t fields = vblank - s.lastVblank;
	auto *manager = Manager();
	auto *image = manager ? manager->GetDisplayVFB() : nullptr;
	Target *t = image && image->fbo ? Find(image->fb_address, false) : nullptr;
	s.display = image;
	s.count = 0;
	s.making = false;

	const char *const lastObstacle = s.obstacle;
	s.obstacle = recorder ? Take(image) : "it was not kept";
	s.redraw = false;

	int w = 0, h = 0;
	if (t && t->drawn.Scene()) VisibleSize(*image, w, h);
	int obstacle = 0;
	if (!t || !t->drawn.Scene()) obstacle = RETRO_FRAME_MOTION_UNUSABLE;
	else if (gpu->VideoIsPlaying()) obstacle = Movie;
	else if (!(due > 0)) obstacle = NoLimit;
	else if ((manager->DisplayFramebufAddr() ^ image->fb_address) & 0x1FFFFFFF) obstacle = Part;
	else if (w < RETRO_FRAME_MOTION_MIN_SIZE || h < RETRO_FRAME_MOTION_MIN_SIZE ||
		std::max(w, retro_frame_motion_levels_height(h)) > s.draw->GetDeviceCaps().maxTextureSize) obstacle = Size;
	else if (image->fbo->MultiSampleLevel() > 0) obstacle = Multisampled;
#if PSPLLR_ENABLE_VISUAL_REMIX
	else if (PspllrRemixHost::Beside()) obstacle = Beside;
#endif
	bool usable = !obstacle;
	// Another shape or size, a loaded state, a pause or another speed: the picture before is no neighbour.
	const bool regular = s.lastDue > 0 && due > 0 && fields <= RETRO_FRAME_MOTION_MAX_FIELDS && std::fabs(due - s.lastDue - fields * Field) < Field * 0.5;
	if (!regular || (usable && (w != s.w || h != s.h || image->pspllrSceneAspect != s.aspect))) ++s.epoch;
	Row row;
	if (usable) {
		s.w = w; s.h = h;
		s.aspect = image->pspllrSceneAspect;
		usable = SizeImages();
		if (!usable) obstacle = NoMemory;
	}
	s.split = false;
	std::optional<Aside> aside;
	if (usable) {
		s.now = 1 - s.now;
		// Something of the scene came after the last copy: the finished picture is the scene.
		const bool split = t->drawn.Split();
		int fullW = w, fullH = h;
		if (!split) s.draw->GetFramebufferDimensions(image->fbo, &fullW, &fullH);
		aside.emplace();
		Run(Levels, s.levels[s.now], 0, {split ? t->copy.image : image->fbo}, (float)w / fullW, (float)h / fullH);
		row.split = s.split = split;
		if (split) s.veil = t->drawn.Veil();
		else retro_frame_motion_veil_clear(&s.veil);
		row.scenes = (uint8_t)std::min(t->drawn.Copies(), 255);
	}
	const retro_frame_motion_picture picture{due, now, Field, rate, s.cost + 0.0005, std::min(fields, 255u), s.epoch, usable};
	int reason = 0;
	// A picture that is late has no places, but stays the neighbour of the next one.
	const auto cadence = s.cadence;
	const auto plan = [&](int delay, double wanted, double from) {
		s.cadence = cadence;
		auto p = picture;
		p.due += delay * Field; p.rate = wanted; p.now = from;
		return s.count = retro_frame_motion_slots(&s.cadence, &p, s.slots, RETRO_FRAME_MOTION_MAX_SLOTS, &reason);
	};
	const int most = plan(0, rate, due - 1.0);
	row.wanted = (uint8_t)most;
	s.usable = usable;
	if (!usable) s.delay = s.delayNeeded = 0;
	if (most) {
		// The title's speed comes first: no more than fit in before it has to go on. Fewer are spread evenly.
		const int time = std::clamp((int)((due + Slack() - now) / picture.margin), 0, 255), fit = std::min(time, most);
		// A title that cannot keep up is not held back by us.
		if (fit) s.behind = 0;
		else if (++s.behind >= 30) s.delay = s.delayNeeded = 0;
		// One that has just lost time says nothing about this host until it has caught up.
		if (!fit) s.catching = 30;
		else if (fit >= std::min(s.usual, most)) s.catching = 0;
		else if (s.catching) --s.catching;
		if (!s.catching) s.fits[s.fitCount++ % s.fits.size()] = (uint8_t)time;
		// As many as nine in ten of the last pictures had time for. A single slow one only has fewer itself.
		auto fits = s.fits;
		const auto known = std::min<size_t>(s.fitCount, fits.size()), tenth = known / 10;
		std::nth_element(fits.begin(), fits.begin() + tenth, fits.begin() + known);
		if (known) s.usual = fits[tenth];
		const int count = std::min(s.usual, fit);
		const double wanted = count == most ? rate : (count + 1) / (fields * Field), from = std::max(now, s.lastAt);
		int need = 0;
		if (!count) { s.count = 0; reason = RETRO_FRAME_MOTION_LATE; }
		else while (plan(need, wanted, from) < count && need < (int)fields) ++need;
		// More at once, less only after a while: each change is a small hitch.
		row.need = (uint8_t)need;
		s.delayNeeded = std::max(s.delayNeeded, need);
		if (need > s.delay) s.delay = need;
		else if (++s.delayCount >= 300) { s.delay = s.delayNeeded; s.delayNeeded = s.delayCount = 0; }
		if (count && need != s.delay) plan(s.delay, wanted, from);
	}
	if (obstacle) reason = obstacle;
	const char *why = !s.obstacle && lastObstacle ? "the one before cannot be" : s.obstacle;
	if (s.count && !why) {
		const double begin = time_now_d();
		s.pairs = PspllrFrameReplay::Match(s.pictures[0], s.pictures[1]);
		const bool known = s.pairs.Known();
		row.draws = s.pairs.draws; row.paired = s.pairs.paired; row.jumped = s.pairs.jumped; row.slid = (uint32_t)s.pairs.slides.size(); row.step = s.pairs.step;
		// A title whose things are always new to us is left to the other way. Otherwise few old ones are another scene.
		if ((known && s.pairs.cut) || (!known && s.known)) { s.count = 0; reason = Cut; }
		else if (!known) why = "few of its draws were in the one before";
		else if (!s.pairs.moves) { s.count = 0; reason = Still; }
		s.redraw = s.count && !why;
		s.known = known;
		row.matchNs = (uint32_t)((time_now_d() - begin) * 1e9);
	}
	row.drawn = s.redraw;
	row.obstacle = Number(why);
	if (s.count && !s.redraw) {
		auto *before = s.levels[1 - s.now].image, *after = s.levels[s.now].image;
		Run(Search, s.search, 0, {before, after});
		Run(Agree, s.agree, 0, {before, after, s.search.image});
		Run(Smooth, s.flow, 0, {s.agree.image, s.search.image});
	}
	aside.reset();
	// The next one needs 3D of its own.
	if (t) t->drawn.Fresh();
	s.lastDue = due;
	s.lastVblank = vblank;
	s.engaged = s.count > 0 || s.delay;
	row.delay = (uint8_t)s.delay;
	row.due = due; row.now = now; row.vblank = vblank;
	row.fields = (uint8_t)std::min(fields, 255u); row.reason = (uint8_t)reason; row.planned = (uint8_t)s.count;
	row.makeNs = (uint32_t)((time_now_d() - now) * 1e9);
	ring.rows[ring.count++ % ring.rows.size()] = row;
	return s.count;
}

double Cost() { return s.cost; }
// While its own is shown later anyway the title can make up for a little: it is ahead of the time most of a field.
double Slack() { return s.delay ? Field * 0.4 : 0.0; }

// The title's draws once more, into images of ours.
static bool Redraw(float phase) {
	auto *manager = Manager();
	const auto &now = s.pictures[1];
	struct Swap { VirtualFramebuffer *image, kept; size_t spare; int copy; };
	std::vector<Swap> swaps;
	const Aside aside;
	const auto place = [](const Swap &w) -> Draw::Framebuffer *& { Spare &spare = s.spares[w.spare]; return w.copy < 0 ? spare.image : spare.copies[w.copy].image; };
	const bool good = !ForImages(now, [&](VirtualFramebuffer *v, Spare &spare, const Use &use) -> const char * {
		const size_t at = &spare - s.spares.data();
		if (!use.drawn) {
			if (use.copy >= 0) swaps.push_back({v, *v, at, use.copy});
			return nullptr;
		}
		if (!Have(spare.image, spare)) return "no memory";
		const auto clear = Draw::RPAction::CLEAR;
		s.draw->BindFramebufferAsRenderTarget(spare.image, {clear, clear, clear}, "motion drawn again");
		if (use.copy >= 0) CopyImage(spare.copies[use.copy].image, spare.image, spare.w, spare.h);
		swaps.push_back({v, *v, at, -1});
		return nullptr;
	});
	s.redrawn = nullptr;
	if (good) {
		for (auto &w : swaps) w.image->fbo = place(w);
		// Where the title drew last may be where this picture begins, and is not bound again then.
		manager->RebindFramebuffer("motion drawn again");
#if PSPLLR_ENABLE_VISUAL_REMIX
		PspllrRemixHost::BeginRedraw();
#endif
		hardware->PspllrReplay(s.pictures[0], now, s.pairs, phase);
#if PSPLLR_ENABLE_VISUAL_REMIX
		PspllrRemixHost::EndRedraw();
#endif
	}
	for (auto &w : swaps) {
		Spare &spare = s.spares[w.spare];
		if (good && w.image->fbo != place(w)) {
			// The renderer made it anew and lets go of ours by itself.
			place(w) = w.image->fbo;
			spare.w = w.image->renderWidth; spare.h = w.image->renderHeight;
			for (auto &copy : spare.copies) if (copy.image != w.image->fbo) { Drop(copy.image); copy.serial = 0; }
			if (spare.image != w.image->fbo) Drop(spare.image);
		}
		if (w.image == s.display) s.redrawn = good ? spare.image : nullptr;
		*w.image = w.kept;
	}
	for (size_t i = s.spares.size(); i-- > 0;) if (s.clock - s.spares[i].used > 100000) { DropSpare(s.spares[i]); s.spares.erase(s.spares.begin() + i); }
	return s.redrawn != nullptr;
}

#if PSPLLR_ENABLE_VISUAL_REMIX
static void DropRemixed(PspllrRemixHost::Picture &picture) {
	Drop(picture.texture);
	picture = {};
}
static void Attach(Image &image, PspllrRemixHost::Picture &picture) {
	image.remixed = picture.texture; image.remixedWidth = picture.width; image.remixedHeight = picture.height;
	picture = {};
}
#endif

bool Remixes() {
#if PSPLLR_ENABLE_VISUAL_REMIX
	return PspllrRemix::Active();
#else
	return false;
#endif
}
void RemixTitle() {
#if PSPLLR_ENABLE_VISUAL_REMIX
	auto *manager = Manager();
	auto *image = manager ? manager->GetDisplayVFB() : nullptr;
	// Part of an image is remixed where it is shown.
	if (!image || !image->fbo || ((manager->DisplayFramebufAddr() ^ image->fb_address) & 0x1FFFFFFF)) return;
	const Watch watch(PlaceDecide);
	const Aside aside;
	PspllrRemixHost::Prepare(s.draw, image, 0, 0);
#endif
}

bool Make(int slot) {
	if (slot < 0 || slot >= s.count || !s.display) return false;
	// The renderer may have let go of its images since the last one.
	const auto &images = Manager()->GetVFBs();
	if (std::find(images.begin(), images.end(), s.display) == images.end() || !s.display->fbo) return false;
	const Watch watch(PlaceMake);
	const double begin = time_now_d();
	double most = 0.012;
	if (s.redraw) {
		if (!Redraw(s.slots[slot].phase)) return false;
	} else {
	const Aside aside;
	Run(Warp, s.warped, s.slots[slot].phase, {s.levels[1 - s.now].image, s.levels[s.now].image, s.flow.image});
	Run(Finish, s.result, s.slots[slot].phase, {s.warped.image, s.levels[s.now].image, s.display->fbo});
	}
#if PSPLLR_ENABLE_VISUAL_REMIX
	// Here and not when it is shown: what that takes is part of what making one takes.
	if (PspllrRemix::Active()) {
		const Aside aside;
		DropRemixed(s.remixed);
		s.remixed = PspllrRemixHost::Between(s.draw, s.redraw ? s.redrawn : s.result.image, s.display, s.w, s.h, s.redraw, s.slots[slot].phase);
		most = 0.1;
	}
#endif
	s.making = true;
	const double took = time_now_d() - begin;
	ring.rows[(ring.count - 1) % ring.rows.size()].makeNs += (uint32_t)(took * 1e9);
	// What making one takes on this host decides how many there are and how close to its time one can still begin.
	s.cost = std::clamp(s.cost * 0.9 + took * 0.1, 0.0002, most);
	return true;
}

Image Shown() {
	return s.showing ? s.showing->image : Image{};
}

uint64_t owed = 0, lent = 0;
// The draw engine sets no framebuffer, and the products of the matrices do not hang on the renderer.
constexpr uint64_t Lendable = DIRTY_ALL & ~(uint64_t)(DIRTY_FRAMEBUF | DIRTY_WORLD_VIEW_PROJ_MATRIX | DIRTY_VIEW_PROJ_MATRIX | DIRTY_CULL_MATRIX);
constexpr uint64_t TextureBits = DIRTY_TEXTURE_IMAGE | DIRTY_TEXTURE_PARAMS;
void Disturbed(uint64_t title) {
	owed |= Lendable;
	gstate_c.dirty = title;
}
void Lend() {
	TakeBack();
	lent = owed & ~gstate_c.dirty;
	owed = 0;
	gstate_c.dirty |= lent;
}
void TakeBack() {
	owed |= gstate_c.dirty & lent;
	gstate_c.dirty &= ~lent;
	lent = 0;
}
bool SameTexture() { return (lent & TextureBits) == TextureBits; }

void Drain() { if (recorder && hardware && hardware->PspllrPending()) recorder->Split(); }
void TurnEnd() {
	Drain();
	if (hardware) hardware->PspllrTurnEnd();
}
void Displayed() { if (hardware) hardware->PspllrDisplayed(); }
void PaletteAgain() { if (hardware) hardware->PspllrPaletteAgain(); }
void AroundBatch(void (*run)(void *), void *with) {
	const Watch watch(PlaceShow);
	if (hardware) hardware->PspllrAroundBatch(run, with);
	else run(with);
}

const char *const Places[PlaceCount] = {"a held picture shown", "the scene copied", "an image copied", "a new picture decided on",
	"one in between made", "the title's own held", "the title's own drawn again to compare", "a host frame begun, twice in one of the device's"};
void Watch::Look(TitleState &out) {
	out = {};
	if (hardware) hardware->PspllrFingerprint(out);
}
void Watch::Compare() {
	TitleState after;
	Look(after);
	++leaks.looked[place_];
	uint32_t fields = 0;
	for (int i = 0; i < StateFieldCount; ++i) if (before_[i] != after[i]) { fields |= 1u << i; ++leaks.byField[i]; }
	if (!fields) return;
	++leaks.differed[place_];
	uint8_t first = 0;
	while (!(fields >> first & 1)) ++first;
	leaks.rows[leaks.count++ % leaks.rows.size()] = {(uint32_t)__DisplayGetNumVblanks(), fields, (uint8_t)place_, first};
}
void NoteTurn() {
	if (!watching || !hardware) return;
	if (turns.empty()) turns.resize(40960);
	Turn &turn = turns[turnCount++ % turns.size()];
	turn.vblank = (uint32_t)__DisplayGetNumVblanks();
	turn.state = {};
	hardware->PspllrFingerprint(turn.state);
}

bool stepping = false, stepped = false;
uint64_t stepUntil = 0;
double nextAt = 0;
bool Due() { return time_now_d() >= nextAt; }
void (*showNext)() = nullptr;

static void Note(double at, double wanted, float phase, uint32_t vblank, uint64_t number) {
	shows.rows[shows.count++ % shows.rows.size()] = {at, wanted, phase, vblank};
	Row &row = ring.rows[number % ring.rows.size()];
	const auto late = (int32_t)std::clamp((at - wanted) * 1e9, -1e9, 1e9);
	if (phase >= 1.0f) row.titleLateNs = late;
	else { row.lateNs = row.shown ? std::max(row.lateNs, late) : late; ++row.shown; }
}

void Presented(double at) {
	if (s.showing) Note(at, s.showing->at, s.showing->phase, s.showing->vblank, s.showing->row);
}

void PresentedTitle(double at) {
	if (s.lastDue > 0) Note(at, s.lastDue, 1.0f, s.lastVblank, ring.count - 1);
}

// An image for one that is held. The title's have depth, as the ones it draws into are taken for it.
static Held Take(int w, int h, bool depth) {
	for (size_t i = 0; i < s.free.size(); ++i) if (s.free[i].w == w && s.free[i].h == h && s.free[i].depth == depth) {
		const Held held = s.free[i];
		s.free.erase(s.free.begin() + i);
		return held;
	}
	// Of another size are those from before the window or the resolution changed.
	for (size_t i = s.free.size(); i-- > 0;) if (s.free[i].w != w || s.free[i].h != h) { Drop(s.free[i].image.image); s.free.erase(s.free.begin() + i); }
	Held held;
	held.w = w; held.h = h; held.depth = depth;
	held.image.image = s.draw->CreateFramebuffer({w, h, 1, 1, 0, depth, "motion held"});
	return held;
}

// `whole`: like the title's image, of which the screen shows a part.
static void Queue(Held held, double at, float phase, bool whole) {
	held.at = at; held.phase = phase; held.title = phase >= 1.0f;
	held.row = ring.count - 1; held.vblank = s.lastVblank;
	held.image.aspect = s.aspect;
	if (whole) {
		const VirtualFramebuffer &v = *s.display;
		held.image.width = v.bufferWidth * v.renderWidth / v.width;
		held.image.height = v.bufferHeight * v.renderHeight / v.height;
	} else {
		held.image.width = held.w;
		held.image.height = held.h;
	}
	held.image.right = whole ? 480.0f / s.display->bufferWidth : 1.0f;
	held.image.bottom = whole ? 272.0f / s.display->bufferHeight : 1.0f;
	s.lastAt = at;
	s.held.push_back(held);
	nextAt = s.held.front().at;
}

void Hold(int slot) {
	if (!s.making) return;
	s.making = false;
	Draw::Framebuffer **made = &s.result.image;
	int w = s.result.w, h = s.result.h;
	if (s.redraw) for (auto &spare : s.spares) if (spare.image == s.redrawn) { made = &spare.image; w = spare.w; h = spare.h; }
	Held held = Take(w, h, s.redraw);
	if (!held.image.image) return;
	std::swap(*made, held.image.image);
#if PSPLLR_ENABLE_VISUAL_REMIX
	Attach(held.image, s.remixed);
#endif
	Queue(held, s.slots[slot].at, s.slots[slot].phase, s.redraw);
}

bool HoldTitle() {
	if (!s.usable || !s.delay || !s.display || !s.display->fbo) return false;
	const Watch watch(PlaceHoldTitle);
	const Aside aside;
	Held held = Take(s.display->renderWidth, s.display->renderHeight, true);
	if (!held.image.image) return false;
	s.draw->CopyFramebufferImage(s.display->fbo, 0, 0, 0, 0, held.image.image, 0, 0, 0, 0, held.w, held.h, 1, Draw::Aspect::COLOR_BIT, "motion held");
#if PSPLLR_ENABLE_VISUAL_REMIX
	if (PspllrRemix::Active()) {
		auto remixed = PspllrRemixHost::Take(s.draw, s.display, 0, 0);
		Attach(held.image, remixed);
	}
#endif
	Queue(held, s.lastDue + s.delay * Field, 1.0f, true);
	return true;
}

const Held *Next() { return s.held.empty() ? nullptr : &s.held.front(); }
void ShowHeld() { s.showing = &s.held.front(); }
void Release() {
	s.showing = nullptr;
	Drop(s.held.front().image.remixed);
	if (s.free.size() < 32) s.free.push_back(s.held.front());
	else Drop(s.held.front().image.image);
	s.held.pop_front();
	nextAt = s.held.empty() ? 0 : s.held.front().at;
}

Image Scene() {
	if (!s.split) return {};
	return {s.levels[s.now].image, s.w, s.h};
}

Image Again() {
	const Watch watch(PlaceCheck);
	if (!s.redraw || !s.display || !s.display->fbo || !Redraw(1.0f)) return {};
	Image image{s.redrawn};
	VisibleSize(*s.display, image.width, image.height);
	return image;
}

Image Original() {
	if (!s.display || !s.display->fbo) return {};
	Image image{s.display->fbo};
	VisibleSize(*s.display, image.width, image.height);
	return image;
}
void Compared(int differ) { ring.rows[(ring.count - 1) % ring.rows.size()].differ = differ; }

const retro_frame_motion_veil &Veil() { return s.veil; }

bool Engaged() { return s.engaged; }

void Shutdown() {
	if (dropPresented) dropPresented();
	for (auto *&pipeline : s.pipelines) Drop(pipeline);
	Drop(s.linear);
	for (auto &t : s.targets) Drop(t.copy.image);
	for (auto &spare : s.spares) DropSpare(spare);
	for (auto &held : s.held) { Drop(held.image.image); Drop(held.image.remixed); }
#if PSPLLR_ENABLE_VISUAL_REMIX
	DropRemixed(s.remixed);
#endif
	for (auto &held : s.free) Drop(held.image.image);
	for (auto *picture : {&s.levels[0], &s.levels[1], &s.search, &s.agree, &s.flow, &s.warped, &s.result}) Drop(picture->image);
	s = State{};
	nextAt = 0;
	active = false;
	recorder = nullptr;
}
}  // namespace PspllrFrameMotion
