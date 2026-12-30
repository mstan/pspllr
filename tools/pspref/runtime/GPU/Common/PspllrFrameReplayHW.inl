// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Keeps what a title draws and draws it again at another moment (docs/FRAME-MOTION.md). Included once by
// GPUCommonHW.cpp, whose command table both use, so a picture drawn again takes the same path as the title's.
#include <array>
#include <memory>
#include "Core/MemMap.h"
#include "Core/PspllrWideScene.h"
#include "GPU/Common/PspllrFrameMotion.h"
#include "GPU/Common/PspllrFrameReplay.h"

static_assert(sizeof(gstate.worldMatrix) == 48 && sizeof(gstate.viewMatrix) == 48 && sizeof(gstate.projMatrix) == 64 &&
	sizeof(gstate.tgenMatrix) == 48 && sizeof(gstate.boneMatrix) == PspllrFrameReplay::MaxBones * 48);

static const uint8_t *PspllrGuestMemory(uint32_t address, uint32_t bytes) {
	return Memory::IsValidRange(address, bytes) ? Memory::GetPointerUnchecked(address) : nullptr;
}

// The block transfer that is set up reads or writes something that was drawn lately.
static bool PspllrTransferTouchesImage(const FramebufferManagerCommon *manager) {
	const int rows = gstate.getTransferHeight(), bpp = gstate.getTransferBpp();
	for (const auto &[base, stride, y] : {std::array<u32, 3>{gstate.getTransferSrcAddress(), gstate.getTransferSrcStride(), (u32)gstate.getTransferSrcY()},
			std::array<u32, 3>{gstate.getTransferDstAddress(), gstate.getTransferDstStride(), (u32)gstate.getTransferDstY()}}) {
		if (!Memory::IsVRAMAddress(base)) continue;
		const u32 first = (base & 0x041FFFFF) + y * stride * bpp, last = first + rows * stride * bpp;
		for (const VirtualFramebuffer *v : manager->GetVFBs()) {
			if (gpuStats.totals.numFlips - v->last_frame_render > 2) continue;
			if (v->fb_address < last && first < v->fb_address + v->BufferByteSize(RASTER_COLOR)) return true;
		}
	}
	return false;
}

void GPUCommonHW::PspllrStartRecorder() {
	static PspllrFrameReplay::Recorder recorder(&PspllrGuestMemory);
	PspllrSyncRecorder(recorder);
	PspllrRecordPalette(recorder);
	recorder.Reset();
	PspllrFrameMotion::recorder = &recorder;
}

void GPUCommonHW::PspllrRecordPalette(PspllrFrameReplay::Recorder &recorder) {
	TextureCacheCommon::PspllrPalette palette;
	textureCache_->PspllrKeepPalette(palette);
	recorder.Palette(palette.raw, palette.total);
}

void GPUCommonHW::PspllrSyncRecorder(PspllrFrameReplay::Recorder &recorder) {
	PspllrFrameReplay::Registers now;
	memcpy(now.value.data(), gstate.cmdmem, sizeof(now.value));
	now.vertexAddress = gstate_c.vertexAddr;
	now.indexAddress = gstate_c.indexAddr;
	now.offset = gstate_c.offsetAddr;
	memcpy(now.matrix[PspllrFrameReplay::World], gstate.worldMatrix, sizeof(gstate.worldMatrix));
	memcpy(now.matrix[PspllrFrameReplay::View], gstate.viewMatrix, sizeof(gstate.viewMatrix));
	memcpy(now.matrix[PspllrFrameReplay::Projection], gstate.projMatrix, sizeof(gstate.projMatrix));
	memcpy(now.matrix[PspllrFrameReplay::TexGen], gstate.tgenMatrix, sizeof(gstate.tgenMatrix));
	memcpy(now.bone, gstate.boneMatrix, sizeof(now.bone));
	recorder.Sync(now);
}

// FastRunLoop, with every command told to the recorder as well. The title's own drawing is the same.
void GPUCommonHW::PspllrRecordRunLoop(DisplayList &list) {
	if (!Memory::IsValidAddress(list.pc)) {
		downcount = 0;
		return;
	}
	auto &recorder = *PspllrFrameMotion::recorder;
	PspllrSyncRecorder(recorder);
	int dc = downcount;
	for (; dc > 0; --dc) {
		const u32 pc = list.pc;
		const u32 op = *(const u32_le *)(Memory::base + pc);
		const u32 cmd = op >> 24;
		const CommandInfo &info = cmdInfo_[cmd];
		const u32 diff = op ^ gstate.cmdmem[cmd];
		const bool shallow = cmd == GE_CMD_CALL && list.HardwareCallDepth() < 2;
		if (cmd == GE_CMD_PRIM) {
			const size_t known = recorder.Now().draws.size();
			recorder.Take(op, pc, false);
			if (recorder.Now().draws.size() > known) PspllrFrameMotion::BeforeDraw(recorder.Now().draws.back());
		}
		if (cmd == GE_CMD_TRANSFERSTART && PspllrTransferTouchesImage(framebufferManager_)) recorder.Obstacle("a copy into or out of its images");
		if (diff && (info.flags & FLAG_FLUSHBEFOREONCHANGE)) {
			drawEngineCommon_->Flush();
			// A picture that waits for its time does not wait for the rest of the list.
			if (PspllrFrameMotion::nextAt > 0 && PspllrFrameMotion::Due()) PspllrFrameMotion::showNext();
		}
		gstate.cmdmem[cmd] = op;
		pspllrExtended_.clear();
		if ((info.flags & FLAG_EXECUTE) || (diff && (info.flags & FLAG_EXECUTEONCHANGE))) {
			downcount = dc;
			(this->*info.func)(op, diff);
			dc = downcount;
		} else if (diff) {
			if (const uint64_t dirty = info.flags >> 8) gstate_c.Dirty(dirty);
		}
		switch (cmd) {
		case GE_CMD_CALL:
			// A bone matrix is read in place.
			recorder.Take(op, pc, shallow && list.pc == pc);
			recorder.Follow(gstate_c.vertexAddr, gstate_c.indexAddr, gstate_c.offsetAddr);
			break;
		case GE_CMD_JUMP: case GE_CMD_BJUMP: case GE_CMD_RET:
			recorder.Follow(gstate_c.vertexAddr, gstate_c.indexAddr, gstate_c.offsetAddr);
			break;
		case GE_CMD_END:
			// A signal may have changed anything.
			PspllrSyncRecorder(recorder);
			break;
		case GE_CMD_LOADCLUT:
			recorder.Take(op, pc, false);
			if (textureCache_->PspllrPaletteDrawn()) recorder.Obstacle("a palette the title draws");
			break;
		default:
			if (cmd != GE_CMD_PRIM) recorder.Take(op, pc, false);
			// The draw and matrix commands read on by themselves.
			for (u32 next = pc + 4; next <= list.pc && next > pc; next += 4) {
				bool extends = false;
				for (const auto &run : pspllrExtended_) extends |= next - run.pc < (u32)run.count * 4;
				recorder.Take(*(const u32_le *)(Memory::base + next), next, true, extends);
			}
			break;
		}
		list.pc += 4;
	}
	downcount = 0;
}

bool GPUCommonHW::PspllrPending() const { return drawEngineCommon_->PspllrPending(); }
bool GPUCommonHW::PspllrMidBatch() const { return PspllrPending() && !dlQueue.empty(); }

const char *GPUCommonHW::PspllrReplayObstacle() const {
	const auto &flags = PSP_CoreParameter().compat.flags();
	if (recorder_.IsActive() || debugRecording_) return "a recording is made";
	if (immCount_) return "immediate vertices";
	if (flags.AllowDownloadCLUT || flags.SoftwareRasterDepth || flags.SplitFramebufferMargin || (DepthRasterMode)g_Config.iDepthRasterMode == DepthRasterMode::FORCE_ON)
		return "it writes what it draws to memory";
	return nullptr;
}

void GPUCommonHW::PspllrReplayWord(u32 op) {
	const u32 cmd = op >> 24;
	const CommandInfo &info = cmdInfo_[cmd];
	const u32 diff = op ^ gstate.cmdmem[cmd];
	if (diff && (info.flags & FLAG_FLUSHBEFOREONCHANGE)) drawEngineCommon_->Flush();
	gstate.cmdmem[cmd] = op;
	if ((info.flags & FLAG_EXECUTE) || (diff && (info.flags & FLAG_EXECUTEONCHANGE))) (this->*info.func)(op, diff);
	else if (diff) {
		if (const uint64_t dirty = info.flags >> 8) gstate_c.Dirty(dirty);
	}
}

void GPUCommonHW::PspllrReplayPalette(const void *data, u32 bytes) {
	if (!bytes || textureCache_->PspllrPaletteIs(data, bytes)) return;
	drawEngineCommon_->Flush();
	textureCache_->PspllrSetPalette(data, bytes);
	gstate_c.Dirty(DIRTY_TEXTURE_PARAMS);
}

// Draws `now` at a moment between it and the picture before, into the images its own went to: the caller has
// put others in their place. Everything of the emulated console is as before afterwards, and none of its memory
// is written.
void GPUCommonHW::PspllrReplay(const PspllrFrameReplay::Picture &before, const PspllrFrameReplay::Picture &now,
		const PspllrFrameReplay::Pairs &pairs, float phase) {
	using namespace PspllrFrameReplay;
	drawEngineCommon_->Flush();
	const auto keptState = std::make_unique<GEState>(gstate);
	const auto keptCache = std::make_unique<GPUStateCache>(gstate_c);
	const auto keptStats = std::make_unique<GPUStatistics>(gpuStats);
	const auto keptPalette = std::make_unique<TextureCacheCommon::PspllrPalette>();
	textureCache_->PspllrKeepPalette(*keptPalette);
	const int keptCycles = cyclesExecuted, keptDowncount = downcount, keptCost = vertexCost_, keptHold = PspllrWideScene::nativeHold;
	DisplayList *const keptList = currentList;
	const bool keptFast = useFastRunLoop_, keptActive = PspllrFrameMotion::active;

	PspllrFrameMotion::active = false;  // This is not the title drawing.
	PspllrFrameMotion::replaying = true;
	DisplayList list{};
	list.pc = PSP_GetUserMemoryBase();
	currentList = &list;
	useFastRunLoop_ = true;  // What follows a draw is in pspllrFollow_, not in guest memory.
	gstate_c.skipDrawReason = 0;
	gstate_c.Dirty(DIRTY_ALL);
	for (u32 cmd = 0; cmd < 256; ++cmd) if (Carried(cmd)) PspllrReplayWord((cmd << 24) | (now.start.value[cmd] & 0x00FFFFFF));
	TextureCacheCommon::PspllrPalette start = *keptPalette;
	memcpy(start.raw, now.start.palette.data(), sizeof(start.raw));
	start.total = now.start.paletteBytes;
	start.renderAddress = 0xFFFFFFFF;
	textureCache_->PspllrRestorePalette(start);

	const auto matrix = [&](float *to, const float *from, int size, u64 dirty) {
		if (!memcmp(to, from, size * sizeof(float))) return;
		drawEngineCommon_->Flush();
		memcpy(to, from, size * sizeof(float));
		gstate_c.Dirty(dirty);
	};
	// Draws that the title's list had joined are joined here too, as far as they move together: those are only
	// tested once, and how they are drawn hangs on that.
	std::vector<u32_le> follow;
	const auto together = [&](const Way &a, const Way &b) { return a.to == b.to && (phase >= 1.0f || a.from == b.from); };
	const auto joins = [&](size_t j, size_t head, const float *texture2D) {
		if (j >= now.draws.size() || !now.draws[j].extends || now.draws[j].splits || now.draws[j].words || now.draws[j].target != now.draws[head].target) return false;
		for (int k = 0; k < KindCount; ++k) if (!together(MatrixWay(before, now, pairs, j, k), MatrixWay(before, now, pairs, head, k))) return false;
		for (int b = 0; b < now.draws[j].bones; ++b) if (!together(BoneWay(before, now, pairs, j, b), BoneWay(before, now, pairs, head, b))) return false;
		float other[4];
		Texture2D(before, now, pairs, j, phase, other);
		return !memcmp(other, texture2D, sizeof(other));
	};
	size_t palette = 0, joined = 0;  // Up to there a run is known to move together.
	Way last[KindCount], lastBone[MaxBones];
	for (auto &way : last) way = {None, None};
	for (auto &way : lastBone) way = {None, None};
	for (size_t i = 0, next = 0; i < now.draws.size(); i = next) {
		const auto &d = now.draws[i];
		if (d.splits) drawEngineCommon_->Flush();
		for (u32 w = d.word; w < d.word + d.words; ++w) {
			const u32 op = now.words[w];
			if ((op >> 24) != GE_CMD_LOADCLUT) { PspllrReplayWord(op); continue; }
			gstate.cmdmem[GE_CMD_LOADCLUT] = op;
			while (palette < now.palettes.size() && now.palettes[palette].word < w) ++palette;
			if (palette < now.palettes.size() && now.palettes[palette].word == w)
				PspllrReplayPalette(now.data.data() + now.palettes[palette].at, now.palettes[palette].bytes);
		}
		float *const to[KindCount] = {gstate.worldMatrix, gstate.viewMatrix, gstate.projMatrix, gstate.tgenMatrix};
		constexpr u64 dirty[KindCount] = {DIRTY_WORLDMATRIX | DIRTY_WORLD_VIEW_PROJ_MATRIX | DIRTY_CULL_MATRIX,
			DIRTY_VIEWMATRIX | DIRTY_WORLD_VIEW_PROJ_MATRIX | DIRTY_VIEW_PROJ_MATRIX | DIRTY_CULL_MATRIX,
			DIRTY_PROJMATRIX | DIRTY_WORLD_VIEW_PROJ_MATRIX | DIRTY_VIEW_PROJ_MATRIX | DIRTY_CULL_MATRIX, DIRTY_TEXMATRIX | DIRTY_FRAGMENTSHADER_STATE};
		for (int k = 0; k < KindCount; ++k) if (const Way way = MatrixWay(before, now, pairs, i, k); way != last[k]) {
			float pose[16];
			Pose(before, now, last[k] = way, KindSize[k], phase, pose);
			matrix(to[k], pose, KindSize[k], dirty[k]);
		}
		// Skinning happens as a draw is taken in, so nothing has to be flushed for the bones.
		for (int b = 0; b < d.bones; ++b) if (const Way way = BoneWay(before, now, pairs, i, b); way != lastBone[b])
			Pose(before, now, lastBone[b] = way, 12, phase, gstate.boneMatrix + b * 12);
		float texture2D[4];
		Texture2D(before, now, pairs, i, phase, texture2D);
		for (int t = 0; t < 4; ++t) gstate.cmdmem[GE_CMD_TEXSCALEU + t] = ((GE_CMD_TEXSCALEU + t) << 24) | toFloat24(texture2D[t]);
		gstate_c.vertexAddr = d.vertexAddress;
		gstate_c.indexAddr = d.indexAddress;
		pspllrVertices_ = now.Vertices(d);
		pspllrIndices_ = now.Indices(d);
		pspllrFlipped_ = d.flipped;
		follow.clear();
		const u32 cull = gstate.cmdmem[GE_CMD_CULL];
		bool turned = false;
		const auto turn = [&](bool to) { if (turned != to) follow.push_back(cull ^ (turned = to)); };
		size_t j = i + 1;
		for (; j < joined || joins(j, i, texture2D); ++j) {
			turn(now.draws[j].flipped);
			follow.push_back(now.draws[j].op);
		}
		joined = j;
		turn(false);
		pspllrFollow_ = follow.data();
		pspllrFollowEnd_ = pspllrFollow_ + follow.size();
		list.pc = PSP_GetUserMemoryBase();
		Execute_Prim(d.op, 0);
		if (gstate.cmdmem[GE_CMD_CULL] != cull) {
			// It stopped halfway. The rest begins with the title's own.
			drawEngineCommon_->Flush();
			gstate.cmdmem[GE_CMD_CULL] = cull;
			gstate_c.Dirty(DIRTY_RASTER_STATE);
		}
		next = i + 1;
		for (u32 done = 0; done < (list.pc - PSP_GetUserMemoryBase()) / 4; ++done) next += (follow[done] >> 24) == GE_CMD_PRIM;
	}
	pspllrFlipped_ = false;
	pspllrFollow_ = pspllrFollowEnd_ = nullptr;
	drawEngineCommon_->Flush();
	pspllrVertices_ = pspllrIndices_ = nullptr;

	PspllrFrameMotion::replaying = false;
	PspllrFrameMotion::active = keptActive;
	PspllrWideScene::nativeHold = keptHold;
	useFastRunLoop_ = keptFast;
	currentList = keptList;
	cyclesExecuted = keptCycles; downcount = keptDowncount; vertexCost_ = keptCost;
	textureCache_->PspllrRestorePalette(*keptPalette);
	textureCache_->ForgetLastTexture();
	framebufferManager_->DiscardFramebufferCopy();
	gpuStats = *keptStats;
	gstate = *keptState;
	gstate_c = *keptCache;
	gstate_c.Dirty(DIRTY_ALL);
}
