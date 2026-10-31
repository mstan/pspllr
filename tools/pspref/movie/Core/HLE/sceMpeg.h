// Copyright (c) 2012- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#pragma once

#include <map>
#include <array>
#include "Core/HLE/PspllrMpegRingOwnership.h"

#include "Common/CommonTypes.h"
#include "Common/Swap.h"

class PointerWrap;

// MPEG statics.
static const u32 PSMF_MAGIC = 0x464D5350;
static const int PSMF_STREAM_VERSION_OFFSET = 0x4;
static const int PSMF_STREAM_OFFSET_OFFSET = 0x8;
static const int PSMF_STREAM_SIZE_OFFSET = 0xC;
static const int PSMF_FIRST_TIMESTAMP_OFFSET = 0x54;
static const int PSMF_LAST_TIMESTAMP_OFFSET = 0x5A;

static const int PSMF_VIDEO_STREAM_ID = 0xE0;
static const int PSMF_AUDIO_STREAM_ID = 0xBD;

struct SceMpegAu {
	s64_le pts;  // presentation time stamp
	s64_le dts;  // decode time stamp
	u32_le esBuffer;  // WARNING: We abuse this to keep track of the stream number!
	u32_le esSize;

	void read(u32 addr);
	void write(u32 addr);
};

// As native in PSP ram
struct SceMpegRingBuffer {
	// PSP info
	s32_le packets;
	// Misused: this is used as total read, but should be read offset (within ring.)
	s32_le packetsRead;
	s32_le packetsWritePos;
	s32_le packetsAvail; // pspsdk: unk2, noxa: iUnk0
	s32_le packetSize; // 2048
	u32_le data; // address, ring buffer
	u32_le callback_addr; // see sceMpegRingbufferPut
	s32_le callback_args;
	s32_le dataUpperBound;
	s32_le semaID; // unused? No, probably not, see #20084. Though when should we signal it? create it?
	u32_le mpeg; // pointer to mpeg struct, fixed up in sceMpegCreate
	// Note: not available in all versions.
	u32_le gp;
};

// Internal structure
struct AvcContext {
	int avcDetailFrameWidth;
	int avcDetailFrameHeight;
	int avcDecodeResult;
	int avcFrameStatus;
};

struct StreamInfo {
	int type;
	int num;
	int sid;
	bool needsReset;
};

static const int MPEG_DATA_ES_BUFFERS = 2;
typedef std::map<u32, StreamInfo> StreamInfoMap;
class MediaEngine;

// Internal structure
struct MpegContext {
	MpegContext();
	~MpegContext();

	MpegContext(const MpegContext &) = delete;
	void operator=(const MpegContext &) = delete;

	void DoState(PointerWrap &p);

	u8 mpegheader[2048];
	u32 defaultFrameWidth;
	int videoFrameCount;
	int audioFrameCount;
	bool endOfAudioReached;
	bool endOfVideoReached;
	int videoPixelMode;
	u32 mpegMagic;
	int mpegVersion;
	u32 mpegRawVersion;
	u32 mpegOffset;
	u32 mpegStreamSize;
	s64 mpegFirstTimestamp;
	s64 mpegLastTimestamp;
	u32 mpegFirstDate;
	u32 mpegLastDate;
	u32 mpegRingbufferAddr;
	int mpegwarmUp;
	bool esBuffers[MPEG_DATA_ES_BUFFERS];
	AvcContext avc;

	bool avcRegistered;
	bool atracRegistered;
	bool pcmRegistered;
	bool dataRegistered;

	bool ignoreAtrac;
	bool ignorePcm;
	bool ignoreAvc;

	bool isAnalyzed = false;
	bool ringbufferNeedsReverse = false;

	StreamInfoMap streamMap;
	std::map<u32, bool> streamIgnoreMap;
	MediaEngine *mediaengine = nullptr;
	PspllrMpegRingOwnership ringOwnership;
};

void __MpegInit();
void __MpegDoState(PointerWrap &p);
void __MpegShutdown();

void __MpegLoadModule(int version, u32 crc);

void Register_sceMpeg();

// One block of the scatter-gather list sceMpegBasePESpacketCopy walks. Shared because the PMP
// video path reads the same list back.
struct SceMpegLLI {
	u32 pSrc;
	u32 pDst;
	u32 Next;
	int iSize;
};

// sceMpegBasePESpacketCopy hands the list it just walked to the PMP path, which decodes from it.
// The two values live in sceMpeg.cpp rather than with the copy itself because __VideoPmpDoState
// serializes them as part of sceMpeg's savestate section.
void MpegSetPmpVideoSource(u32 addr, int blocks);

void __VideoPmpInit();
void __VideoPmpDoState(PointerWrap &p);
void __VideoPmpShutdown();

const std::map<u32, MpegContext *> &__MpegGetContexts();


// Private observational snapshot, separate from serialized simulation state.
// Call only on the CPU thread. Fixed arrays retain first errors without allocation.
struct PspllrMpegOwnershipRow {
 bool validRing = false, hasMedia = false, analyzed = false, combinedRejected = false;
 u32 contextKey = 0, mpegArgument = 0, ringAddress = 0, thread = 0, returnPC = 0;
 u64 us = 0;
 s32 capacity = 0, guestUsed = 0, readCursor = 0, writeCursor = 0;
 s64 committedUnread = -1, reportedHostFree = -1;
 u32 pending = 0, rejected = 0, grant = 0;
 bool mediaLoaded = false, activeVideo = false, activeAudio = false;
 s32 queuedBytes = -1, rawFreeBytes = -1, ringBytes = 0;
 u64 readyBytes = 0, videoUnits = 0, videoOutputs = 0, audioUnits = 0;
 u32 videoAuAddress = 0, videoEs = 0, audioAuAddress = 0, audioEs = 0;
};
struct PspllrMpegOwnershipSnapshot {
 u32 failures = 0, live = 0; u64 droppedFailures = 0, droppedLive = 0;
 std::array<PspllrMpegOwnershipRow, 32> failureRows{};
 std::array<PspllrMpegOwnershipRow, 8> liveRows{};
};
PspllrMpegOwnershipSnapshot __MpegGetOwnershipDiagnostic();
