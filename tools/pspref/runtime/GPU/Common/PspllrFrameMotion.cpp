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
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUState.h"
#include "retro_presentation/frame_motion.h"

namespace PspllrFrameMotion {
const char *const Reasons[] = {"shown", "no scene", "no history", "unsteady", "no room", "late"};
const int ReasonCount = RETRO_FRAME_MOTION_REASONS;
static_assert(sizeof(Reasons) / sizeof(*Reasons) == RETRO_FRAME_MOTION_REASONS);

namespace {
constexpr double Field = 1.001 / 60.0;
constexpr int MaxScenes = 6;  // Copies per picture; a title that alternates more often is taken whole.

enum Step { Levels, Search, Agree, Smooth, Warp, Finish, StepCount };
const char *const StepText[StepCount] = {RETRO_FRAME_MOTION_LEVELS, RETRO_FRAME_MOTION_SEARCH, RETRO_FRAME_MOTION_AGREE,
	RETRO_FRAME_MOTION_SMOOTH, RETRO_FRAME_MOTION_WARP, RETRO_FRAME_MOTION_FINISH};
const char *const StepTag[StepCount] = {"motion levels", "motion search", "motion agree", "motion smooth", "motion warp", "motion finish"};

struct Uniforms { float size[4], time[4], out[4]; };
const UniformBufferDesc uniformDesc{sizeof(Uniforms), {
	{"fm_size", -1, -1, UniformType::FLOAT4, 0},
	{"fm_time", -1, -1, UniformType::FLOAT4, 16},
	{"fm_out", -1, -1, UniformType::FLOAT4, 32},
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

// What was drawn into one of the title's images since it was last shown or cleared.
struct Target {
	uint32_t address = 0;
	bool scene = false;     // It has 3D,
	bool open = false;      // and more of the scene since the last copy.
	bool copied = false;
	int copies = 0;
	uint64_t used = 0;
	Picture copy;           // The scene before the title's 2D.
	void Fresh() { scene = open = copied = false; copies = 0; }
};

struct State {
	Draw::DrawContext *draw = nullptr;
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
	bool making = false, engaged = false;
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
	oldest->Fresh();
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
		writer.C("cbuffer base : register(b0) { vec4 fm_size; vec4 fm_time; vec4 fm_out; };\n");
		load = "#define FM_LOAD%d(p) input%d.Load(int3(p, 0))\n";
		linear = "#define FM_LINEAR%d(uv) input%d.SampleLevel(input%dSamp, (uv) * fm_out.zw, 0.0)\n";
		break;
	case GLSL_VULKAN:
		writer.C("layout(std140, set = 0, binding = 0) uniform bufferVals { vec4 fm_size; vec4 fm_time; vec4 fm_out; };\n");
		load = "#define FM_LOAD%d(p) texelFetch(input%d, ivec3(p, 0), 0)\n";
		linear = "#define FM_LINEAR%d(uv) textureLod(input%d, vec3((uv) * fm_out.zw, 0.0), 0.0)\n";
		break;
	default:
		writer.C("uniform vec4 fm_size;\nuniform vec4 fm_time;\nuniform vec4 fm_out;\n");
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
		{phase, 0, 0, 0}, {(float)out.w, (float)out.h, usedX, usedY}};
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
	if (!PspllrMods::Get().frameInterpolation || !draw) return active = false;
	if (!s.tried) {
		s.tried = true;
		s.draw = draw;
		unavailable = Prepare();
		s.able = !unavailable;
		if (unavailable) std::fprintf(stderr, "PSPLLR: no frame interpolation on this device, %s. The original pictures are shown.\n", unavailable);
	}
	return active = s.able;
}

void Notice(const Batch &batch) {
	auto *manager = Manager();
	auto *image = manager ? manager->GetCurrentRenderVFB() : nullptr;
	if (!image || !image->fbo || image->bufferWidth < 480 || image->bufferHeight < 272) return;
	Target &t = *Find(image->fb_address, true);
	if (batch.clears) {
		t.Fresh();
		return;
	}
	if (batch.perspective) {
		t.scene = t.open = true;
		return;
	}
	if (batch.covers) {
		// A fade over the 2D: the scene below it is still the one that was kept.
		if (!batch.texture && !batch.opaque && t.copied && !t.open) return;
		const auto *source = batch.texture ? manager->GetVFBAt(batch.texture) : nullptr;
		const Target *from = source && source->fb_address != image->fb_address ? Find(source->fb_address, false) : nullptr;
		const bool brings = from && from->scene;
		if (batch.opaque && !(source && source->fb_address == image->fb_address)) t.Fresh();
		t.scene = t.scene || brings;
		t.open = t.scene;
		return;
	}
	if (!t.scene || !t.open || t.copies > MaxScenes) return;
	// The first 2D over the scene: keep the scene as it is now.
	t.open = false;
	if (++t.copies > MaxScenes) { t.copied = false; return; }
	int w, h;
	VisibleSize(*image, w, h);
	if (w <= 0 || h <= 0 || image->fbo->MultiSampleLevel() > 0 || !t.copy.Size(s.draw, w, h, "motion scene")) { t.copied = false; return; }
	s.draw->CopyFramebufferImage(image->fbo, 0, 0, 0, 0, t.copy.image, 0, 0, 0, 0, w, h, 1, Draw::Aspect::COLOR_BIT, "motion scene");
	manager->RebindFramebuffer("after motion scene");
	gstate_c.Dirty(DIRTY_ALL);
	t.copied = true;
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

	int w = 0, h = 0;
	if (t && t->scene) VisibleSize(*image, w, h);
	bool usable = t && t->scene && due > 0 && w >= RETRO_FRAME_MOTION_MIN_SIZE && h >= RETRO_FRAME_MOTION_MIN_SIZE &&
		std::max(w, retro_frame_motion_levels_height(h)) <= s.draw->GetDeviceCaps().maxTextureSize &&
		!gpu->VideoIsPlaying() && image->fbo->MultiSampleLevel() == 0;
	// Another shape or size, a loaded state, a pause or another speed: the picture before is no neighbour.
	const bool regular = s.lastDue > 0 && due > 0 && fields <= RETRO_FRAME_MOTION_MAX_FIELDS && std::fabs(due - s.lastDue - fields * Field) < Field * 0.5;
	if (!regular || (usable && (w != s.w || h != s.h || image->pspllrSceneAspect != s.aspect))) ++s.epoch;
	Row row;
	if (usable) {
		s.w = w; s.h = h;
		s.aspect = image->pspllrSceneAspect;
		usable = SizeImages();
	}
	if (usable) {
		s.now = 1 - s.now;
		// Something of the scene came after the last copy: the finished picture is the scene.
		const bool split = t->copied && !t->open;
		int fullW = w, fullH = h;
		if (!split) s.draw->GetFramebufferDimensions(image->fbo, &fullW, &fullH);
		Begin();
		Run(Levels, s.levels[s.now], 0, {split ? t->copy.image : image->fbo}, (float)w / fullW, (float)h / fullH);
		row.split = split;
		row.scenes = (uint8_t)std::min(t->copies, 255);
	}
	const retro_frame_motion_picture picture{due, now, Field, rate, s.cost + 0.0005, std::min(fields, 255u), s.epoch, usable};
	int reason = 0;
	s.count = retro_frame_motion_slots(&s.cadence, &picture, s.slots, RETRO_FRAME_MOTION_MAX_SLOTS, &reason);
	if (s.count) {
		auto *before = s.levels[1 - s.now].image, *after = s.levels[s.now].image;
		Run(Search, s.search, 0, {before, after});
		Run(Agree, s.agree, 0, {before, after, s.search.image});
		Run(Smooth, s.flow, 0, {s.agree.image, s.search.image});
	}
	if (usable) End();
	// The next one needs 3D of its own.
	if (t) t->Fresh();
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

bool Make(int slot) {
	if (slot < 0 || slot >= s.count || !s.display || !s.display->fbo) return false;
	const double begin = time_now_d();
	Begin();
	Run(Warp, s.warped, s.slots[slot].phase, {s.levels[1 - s.now].image, s.levels[s.now].image, s.flow.image});
	Run(Finish, s.result, s.slots[slot].phase, {s.warped.image, s.levels[s.now].image, s.display->fbo});
	End();
	s.making = true;
	ring.rows[(ring.count - 1) % ring.rows.size()].makeNs += (uint32_t)((time_now_d() - begin) * 1e9);
	return true;
}

void ShowTitle() { s.making = false; }

Image Shown(const VirtualFramebuffer *display) {
	if (!s.making || display != s.display) return {};
	return {s.result.image, s.w, s.h};
}

void Presented(int slot, double at) {
	Row &row = ring.rows[(ring.count - 1) % ring.rows.size()];
	++row.shown;
	row.lateNs = std::max(row.lateNs, (int32_t)std::clamp((at - s.slots[slot].at) * 1e9, -1e9, 1e9));
	// What making one takes on this host decides how close to a slot it can still begin.
	s.cost = std::clamp(s.cost * 0.9 + row.makeNs * 1e-9 / row.shown * 0.1, 0.0002, 0.008);
}

bool Engaged() { return s.engaged; }

void Shutdown() {
	for (auto *&pipeline : s.pipelines) Drop(pipeline);
	Drop(s.linear);
	for (auto &t : s.targets) Drop(t.copy.image);
	for (auto *picture : {&s.levels[0], &s.levels[1], &s.search, &s.agree, &s.flow, &s.warped, &s.result}) Drop(picture->image);
	s = State{};
	active = false;
}
}  // namespace PspllrFrameMotion
