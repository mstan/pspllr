// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <limits>
#include <utility>
#include <vector>

#include "Common/Serialize/Serializer.h"
#include "Common/Serialize/SerializeFuncs.h"
#include "Core/HW/AvcDecoder.h"

#ifdef USE_FFMPEG
bool InitFFmpeg();
#endif

// Reconstruct only the adopted decoder. Replaying never publishes pictures,
// allocates ME buffers, touches guest memory or advances the emulated clock.
class PspllrVideocodecReplay {
public:
	enum class Op : u32 { Decode = 1, Pictures, Stop, Flush };
	static constexpr u64 MAX_BYTES = 64ULL * 1024 * 1024;
	static constexpr u64 MAX_LIVE_BYTES = 128ULL * 1024 * 1024;
	static constexpr u32 MAX_COMMANDS = 16384;
	PspllrVideocodecReplay() = default;
	~PspllrVideocodecReplay() { Reset(); }
	PspllrVideocodecReplay(const PspllrVideocodecReplay &) = delete;
	PspllrVideocodecReplay &operator=(const PspllrVideocodecReplay &) = delete;
	PspllrVideocodecReplay(PspllrVideocodecReplay &&other) noexcept { *this = std::move(other); }
	PspllrVideocodecReplay &operator=(PspllrVideocodecReplay &&other) noexcept {
		if (this != &other) {
			Reset();
			records_ = std::move(other.records_);
			bytes_ = other.bytes_;
			complete_ = other.complete_;
			other.bytes_ = 0;
			other.complete_ = true;
		}
		return *this;
	}

	static bool ValidDeadline(s64 deadline, s64 now) {
		// Leave timestamp headroom for any int-sized service job, and delay
		// headroom for the bounded service jobs that share the adopted ME.
		return now >= 0 && deadline >= 0 &&
			now <= std::numeric_limits<s64>::max() - std::numeric_limits<int>::max() &&
			deadline <= std::numeric_limits<s64>::max() - std::numeric_limits<int>::max() &&
			(deadline <= now || deadline - now <= std::numeric_limits<int>::max() / 2);
	}

	void Reset() {
		liveBytes_ -= bytes_;
		records_.clear();
		bytes_ = 0;
		complete_ = true;
	}

	int Execute(AvcDecoder &decoder, Op op, const u8 *data = nullptr, int size = 0) {
		Record record{op};
		const bool retain = complete_ && size >= 0 && records_.size() < MAX_COMMANDS &&
			(u64)size <= MAX_BYTES - bytes_ && (u64)size <= MAX_LIVE_BYTES - liveBytes_;
		// Own the exact submitted bytes before calling the decoder.
		if (retain && size)
			record.data.assign(data, data + size);
		const int result = Run(decoder, op, data, size);
		if (retain) {
			record.result = result;
			bytes_ += record.data.size();
			liveBytes_ += record.data.size();
			records_.push_back(std::move(record));
		} else {
			// Playback keeps its original behavior. Unsupported snapshots fail
			// during measurement, before allocating/writing a state file.
			complete_ = false;
		}
		return result;
	}

	void DoState(PointerWrap &p, AvcDecoder *&decoder, u64 &remainingBytes) {
		if (p.mode != p.MODE_READ && !complete_) {
			p.SetError(p.ERROR_FAILURE);
			return;
		}
		bool present = decoder != nullptr;
		u32 count = (u32)records_.size();
		Do(p, present);
		Do(p, count);
		if (p.Failed() || count > MAX_COMMANDS || (!present && count)) {
			p.SetError(p.ERROR_FAILURE);
			return;
		}
		std::vector<Record> incoming;
		const u64 liveCapacity = MAX_LIVE_BYTES - (liveBytes_ - bytes_);
		if (p.mode == p.MODE_READ)
			incoming.resize(count);
		u64 total = 0;
		for (u32 i = 0; i < count; ++i) {
			Record &record = p.mode == p.MODE_READ ? incoming[i] : records_[i];
			u32 op = (u32)record.op;
			u32 size = (u32)record.data.size();
			Do(p, op);
			Do(p, record.result);
			Do(p, size);
			if (p.Failed() || op < (u32)Op::Decode || op > (u32)Op::Flush ||
				size > MAX_BYTES - total || size > remainingBytes ||
				(p.mode == p.MODE_READ && size > liveCapacity - total) ||
				((op <= (u32)Op::Pictures) != (size != 0))) {
				p.SetError(p.ERROR_FAILURE);
				return;
			}
			total += size;
			remainingBytes -= size;
			if (p.mode == p.MODE_READ) {
				record.op = (Op)op;
				record.data.resize(size);
			}
			DoArray(p, record.data.data(), size);
			if (p.Failed())
				return;
		}
		if (p.mode != p.MODE_READ)
			return;
		std::unique_ptr<AvcDecoder> restored;
		if (present) {
#ifdef USE_FFMPEG
			if (!InitFFmpeg() || !AvcDecoder::IsAvailable()) {
				p.SetError(p.ERROR_FAILURE);
				return;
			}
			restored = std::make_unique<AvcDecoder>();
			for (const Record &record : incoming) {
				const int result = Run(*restored, record.op, record.data.data(), (int)record.data.size());
				if (result != record.result) {
					p.SetError(p.ERROR_FAILURE);
					return;
				}
			}
#else
			p.SetError(p.ERROR_FAILURE);
			return;
#endif
		}
		delete decoder;
		decoder = restored.release();
		Reset();
		records_ = std::move(incoming);
		bytes_ = total;
		liveBytes_ += total;
		complete_ = true;
	}

private:
	struct Record {
		Op op = Op::Decode;
		int result = 0;
		std::vector<u8> data;
	};
	static int Run(AvcDecoder &decoder, Op op, const u8 *data, int size) {
		switch (op) {
		case Op::Decode: return decoder.Decode(data, size) ? 1 : 0;
		case Op::Pictures: return decoder.DecodePictures(data, size);
		case Op::Stop: return decoder.StopPictures();
		case Op::Flush: decoder.Flush(); return 0;
		}
		return -1;
	}
	std::vector<Record> records_;
	// All adopted HLE calls and state processing use the emulation thread.
	// One temporary decoder journal (at most MAX_BYTES) can coexist while a
	// replacement is reconstructed; retained journals share this live bound.
	inline static u64 liveBytes_ = 0;
	u64 bytes_ = 0;
	bool complete_ = true;
};
