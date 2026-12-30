// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "GPU/Common/PspllrFrameMotion.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <vector>
#include "Common/GPU/Shader.h"
#include "Common/GPU/ShaderWriter.h"
#include "Common/GPU/thin3d.h"
#include "Common/TimeUtil.h"
#include "Core/PspllrMods.h"
#include "GPU/Common/FramebufferManagerCommon.h"
#include "GPU/Common/PspllrFrameReplay.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUCommonHW.h"
#include "GPU/GPUState.h"
#include "retro_presentation/frame_motion.h"

namespace PspllrFrameMotion {
const char *const Reasons[] = {"shown", "no scene", "no history", "unsteady", "no room", "late",
	"movie", "no frame limit", "part of an image", "size", "multisampled", "no memory", "cut"};
// Why there is no scene to work with, after the shared reasons.
enum { Movie = RETRO_FRAME_MOTION_REASONS, NoLimit, Part, Size, Multisampled, NoMemory, Cut, ReasonEnd };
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
	// How the last two pictures that drew into the title's left it. By the time a picture is drawn again the title
	// may be drawing over what it went on from or read.
	struct Copy { Draw::Framebuffer *image = nullptr; uint64_t picture = 0; } copies[2];
	// As it was before a picture, -1 where that is not known.
	int Before(uint64_t picture) const {
		int best = -1;
		for (int i = 0; i < 2; ++i) if (copies[i].picture && copies[i].picture < picture && (best < 0 || copies[i].picture > copies[best].picture)) best = i;
		return best;
	}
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
	uint64_t number = 0;    // Of the new picture.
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
	bool making = false, engaged = false, split = false;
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

void Begin() { s.draw->Invalidate(InvalidationFlags::CACHED_RENDER_STATE); }
void End() {
	s.draw->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);
	gstate_c.Dirty(DIRTY_ALL);
}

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
	return active = s.able;
}

void Notice(const Batch &batch) {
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
	s.draw->CopyFramebufferImage(image->fbo, 0, 0, 0, 0, t.copy.image, 0, 0, 0, 0, w, h, 1, Draw::Aspect::COLOR_BIT, "motion scene");
	manager->RebindFramebuffer("after motion scene");
	gstate_c.Dirty(DIRTY_ALL);
}

static void CopyImage(Draw::Framebuffer *from, Draw::Framebuffer *to, int w, int h) {
	s.draw->CopyFramebufferImage(from, 0, 0, 0, 0, to, 0, 0, 0, 0, w, h, 1, Draw::Aspect::COLOR_BIT, "motion drawn again");
	if (from->HasDepthStencil() && to->HasDepthStencil() && s.draw->GetDeviceCaps().framebufferDepthCopySupported)
		s.draw->CopyFramebufferImage(from, 0, 0, 0, 0, to, 0, 0, 0, 0, w, h, 1, Draw::Aspect::DEPTH_BIT, "motion drawn again");
}

static void DropSpare(Spare &spare) {
	Drop(spare.image);
	for (auto &copy : spare.copies) { Drop(copy.image); copy.picture = 0; }
}

static bool Within(const VirtualFramebuffer &v, uint32_t address) {
	return address >= v.fb_address && address < v.fb_address + v.BufferByteSize(RASTER_COLOR);
}
static const PspllrFrameReplay::Picture::Target *Drawn(const PspllrFrameReplay::Picture &picture, const VirtualFramebuffer &v) {
	for (const auto &t : picture.targets) if (Within(v, t.address)) return &t;
	return nullptr;
}

// Calls use(image, its spare, how the picture draws into it, null when it reads it only) for all images of a picture.
// Null, or why one cannot be had.
template <class Use> static const char *ForImages(const PspllrFrameReplay::Picture &picture, Use &&use) {
	++s.clock;
	for (VirtualFramebuffer *v : Manager()->GetVFBs()) {
		if (!v->fbo) continue;
		const auto *drawn = Drawn(picture, *v);
		if (!drawn && std::none_of(picture.sources.begin(), picture.sources.end(), [&](uint32_t address) { return Within(*v, address & 0x041FFFFF); })) continue;
		if (v->fbo->MultiSampleLevel() > 0) return "its images are multisampled";
		auto spare = std::find_if(s.spares.begin(), s.spares.end(), [&](const Spare &p) { return p.address == v->fb_address && p.format == (uint32_t)v->fb_format && p.used != s.clock; });
		if (spare == s.spares.end()) spare = s.spares.insert(spare, Spare{v->fb_address, (uint32_t)v->fb_format});
		spare->used = s.clock;
		if (spare->w != v->renderWidth || spare->h != v->renderHeight) {
			DropSpare(*spare);
			spare->w = v->renderWidth; spare->h = v->renderHeight;
		}
		if (const char *why = use(v, *spare, drawn)) return why;
	}
	return nullptr;
}

static bool Have(Draw::Framebuffer *&image, const Spare &spare) {
	if (!image) image = s.draw->CreateFramebuffer({spare.w, spare.h, 1, 1, 0, true, "motion drawn again"});
	return image != nullptr;
}

// Whether what the new picture went on from and read is still there.
static const char *Missing() {
	return ForImages(s.pictures[1], [&](VirtualFramebuffer *v, Spare &spare, const auto *drawn) -> const char * {
		if ((drawn && drawn->cleared) || spare.Before(s.number) >= 0) return nullptr;
		if (drawn) return "it goes on from an image that was not kept";
		return Drawn(recorder->Now(), *v) ? "it reads an image that was not kept" : nullptr;
	});
}

// How the new picture leaves its images, for the next ones.
static void KeepEnds() {
	bool copied = false;
	ForImages(s.pictures[1], [&](VirtualFramebuffer *v, Spare &spare, const auto *drawn) -> const char * {
		if (!drawn) return nullptr;
		auto &copy = spare.copies[spare.copies[0].picture > spare.copies[1].picture];
		copy.picture = 0;
		// The title is drawing into it again already.
		if (Drawn(recorder->Now(), *v)) { spare.copies[0].picture = spare.copies[1].picture = 0; return nullptr; }
		if (!Have(copy.image, spare)) return nullptr;
		CopyImage(v->fbo, copy.image, spare.w, spare.h);
		copy.picture = s.number;
		copied = true;
		return nullptr;
	});
	if (copied) {
		Manager()->RebindFramebuffer("after motion copy");
		gstate_c.Dirty(DIRTY_ALL);
	}
}

// What the title drew for this picture goes to s.pictures[1]. Null, or why it cannot be drawn again.
static const char *Take(const VirtualFramebuffer *image) {
	std::swap(s.pictures[0], s.pictures[1]);
	++s.number;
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
	return Missing();
}

static uint8_t Number(const char *obstacle) {
	if (!obstacle) return 0;
	for (size_t i = 0; i < obstacles.size(); ++i) if (!std::strcmp(obstacles[i], obstacle)) return (uint8_t)i;
	if (obstacles.size() < 255) obstacles.push_back(obstacle);
	return (uint8_t)(obstacles.size() - 1);
}

int NextPicture(double due, double rate, uint32_t vblank) {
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
	if (recorder) KeepEnds();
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
	if (usable) {
		s.now = 1 - s.now;
		// Something of the scene came after the last copy: the finished picture is the scene.
		const bool split = t->drawn.Split();
		int fullW = w, fullH = h;
		if (!split) s.draw->GetFramebufferDimensions(image->fbo, &fullW, &fullH);
		Begin();
		Run(Levels, s.levels[s.now], 0, {split ? t->copy.image : image->fbo}, (float)w / fullW, (float)h / fullH);
		row.split = s.split = split;
		if (split) s.veil = t->drawn.Veil();
		else retro_frame_motion_veil_clear(&s.veil);
		row.scenes = (uint8_t)std::min(t->drawn.Copies(), 255);
	}
	const retro_frame_motion_picture picture{due, now, Field, rate, s.cost + 0.0005, std::min(fields, 255u), s.epoch, usable};
	int reason = 0;
	// A picture that is late has no places, but stays the neighbour of the next one.
	s.count = retro_frame_motion_slots(&s.cadence, &picture, s.slots, RETRO_FRAME_MOTION_MAX_SLOTS, &reason);
	if (obstacle) reason = obstacle;
	const char *why = !s.obstacle && lastObstacle ? "the one before cannot be" : s.obstacle;
	if (s.count && !why) {
		const double begin = time_now_d();
		s.pairs = PspllrFrameReplay::Match(s.pictures[0], s.pictures[1]);
		const bool known = s.pairs.Known();
		row.draws = s.pairs.draws; row.paired = s.pairs.paired; row.jumped = s.pairs.jumped; row.step = s.pairs.step;
		// A title whose things are always new to us is left to the other way. Otherwise few old ones are another scene.
		if ((known && s.pairs.cut) || (!known && s.known)) { s.count = 0; reason = Cut; }
		else if (!known) why = "few of its draws were in the one before";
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
	if (usable) End();
	// The next one needs 3D of its own.
	if (t) t->drawn.Fresh();
	s.lastDue = due;
	s.lastVblank = vblank;
	s.engaged = s.count > 0;
	row.due = due; row.now = now; row.vblank = vblank;
	row.fields = (uint8_t)std::min(fields, 255u); row.reason = (uint8_t)reason; row.planned = (uint8_t)s.count;
	row.makeNs = (uint32_t)((time_now_d() - now) * 1e9);
	ring.rows[ring.count++ % ring.rows.size()] = row;
	return s.count;
}

Slot At(int slot) { return {s.slots[slot].at, s.slots[slot].phase}; }

// The title's draws once more, into images of ours.
static bool Redraw(float phase) {
	auto *manager = Manager();
	const auto &now = s.pictures[1];
	struct Swap { VirtualFramebuffer *image, kept; size_t spare; int copy; };
	std::vector<Swap> swaps;
	const auto place = [](const Swap &w) -> Draw::Framebuffer *& { Spare &spare = s.spares[w.spare]; return w.copy < 0 ? spare.image : spare.copies[w.copy].image; };
	const bool good = !ForImages(now, [&](VirtualFramebuffer *v, Spare &spare, const auto *drawn) -> const char * {
		const int before = spare.Before(s.number);
		const size_t at = &spare - s.spares.data();
		if (!drawn) {
			if (before >= 0) swaps.push_back({v, *v, at, before});
			return nullptr;
		}
		if (!Have(spare.image, spare)) return "no memory";
		const auto clear = Draw::RPAction::CLEAR;
		s.draw->BindFramebufferAsRenderTarget(spare.image, {clear, clear, clear}, "motion drawn again");
		if (!drawn->cleared && before >= 0) CopyImage(spare.copies[before].image, spare.image, spare.w, spare.h);
		swaps.push_back({v, *v, at, -1});
		return nullptr;
	});
	s.redrawn = nullptr;
	if (good) {
		for (auto &w : swaps) w.image->fbo = place(w);
		Begin();
		hardware->PspllrReplay(s.pictures[0], now, s.pairs, phase);
	}
	for (auto &w : swaps) {
		Spare &spare = s.spares[w.spare];
		if (good && w.image->fbo != place(w)) {
			// The renderer made it anew and lets go of ours by itself.
			place(w) = w.image->fbo;
			spare.w = w.image->renderWidth; spare.h = w.image->renderHeight;
			for (auto &copy : spare.copies) if (copy.image != w.image->fbo) { Drop(copy.image); copy.picture = 0; }
			if (spare.image != w.image->fbo) Drop(spare.image);
		}
		if (w.image == s.display) s.redrawn = good ? spare.image : nullptr;
		*w.image = w.kept;
	}
	for (size_t i = s.spares.size(); i-- > 0;) if (s.clock - s.spares[i].used > 100000) { DropSpare(s.spares[i]); s.spares.erase(s.spares.begin() + i); }
	manager->RebindFramebuffer("after motion drawn again");
	End();
	return s.redrawn != nullptr;
}

bool Make(int slot) {
	if (slot < 0 || slot >= s.count || !s.display) return false;
	// The renderer may have let go of its images since the last one.
	const auto &images = Manager()->GetVFBs();
	if (std::find(images.begin(), images.end(), s.display) == images.end() || !s.display->fbo) return false;
	const double begin = time_now_d();
	if (s.redraw) {
		if (!Redraw(s.slots[slot].phase)) return false;
	} else {
	Begin();
	Run(Warp, s.warped, s.slots[slot].phase, {s.levels[1 - s.now].image, s.levels[s.now].image, s.flow.image});
	Run(Finish, s.result, s.slots[slot].phase, {s.warped.image, s.levels[s.now].image, s.display->fbo});
	End();
	}
	s.making = true;
	ring.rows[(ring.count - 1) % ring.rows.size()].makeNs += (uint32_t)((time_now_d() - begin) * 1e9);
	return true;
}

void ShowTitle() { s.making = false; }

Image Shown(const VirtualFramebuffer *display) {
	if (!s.making || display != s.display) return {};
	if (s.redraw) return {s.redrawn};
	return {s.result.image, s.w, s.h};
}

void Presented(int slot, double at) {
	Row &row = ring.rows[(ring.count - 1) % ring.rows.size()];
	++row.shown;
	row.lateNs = std::max(row.lateNs, (int32_t)std::clamp((at - s.slots[slot].at) * 1e9, -1e9, 1e9));
	// What making one takes on this host decides how close to a slot it can still begin.
	s.cost = std::clamp(s.cost * 0.9 + row.makeNs * 1e-9 / row.shown * 0.1, 0.0002, 0.008);
}

void PresentedTitle(double at) {
	if (s.lastDue > 0) ring.rows[(ring.count - 1) % ring.rows.size()].titleLateNs = (int32_t)std::clamp((at - s.lastDue) * 1e9, -1e9, 1e9);
}

Image Scene() {
	if (!s.split) return {};
	return {s.levels[s.now].image, s.w, s.h};
}

Image Again() {
	if (!s.redraw || !s.display || !s.display->fbo || !Redraw(1.0f)) return {};
	Image image{s.redrawn};
	VisibleSize(*s.display, image.width, image.height);
	return image;
}

const retro_frame_motion_veil &Veil() { return s.veil; }

bool Engaged() { return s.engaged; }

void Shutdown() {
	for (auto *&pipeline : s.pipelines) Drop(pipeline);
	Drop(s.linear);
	for (auto &t : s.targets) Drop(t.copy.image);
	for (auto &spare : s.spares) DropSpare(spare);
	for (auto *picture : {&s.levels[0], &s.levels[1], &s.search, &s.agree, &s.flow, &s.warped, &s.result}) Drop(picture->image);
	s = State{};
	active = false;
	recorder = nullptr;
}
}  // namespace PspllrFrameMotion
