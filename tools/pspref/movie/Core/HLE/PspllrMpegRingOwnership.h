// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <limits>

// CPU-thread-only ownership of guest callback writes. Host decoder storage is
// supplied separately: parser read-ahead must not refund a rejected write.
// There is at most one outstanding callback per ring. Reentrancy fails closed
// instead of overwriting that callback's grant. No guest payload is stored here.
class PspllrMpegRingOwnership {
public:
	struct Lease {
		uint64_t owner = 0, token = 0;
	};

	void NewOwner(uint64_t owner) { *this = {}; owner_ = owner; }
	bool Bind(uint32_t ring, uint32_t capacity) {
		if (!owner_ || !ring || !capacity || capacity > (INT32_MAX - 2048) / 2048)
			return false;
		if (ring_) return ring_ == ring && capacity_ == capacity;
		ring_ = ring; capacity_ = capacity;
		return true;
	}
	bool Free(uint32_t committedUnread, uint32_t &free) const {
		if (!Valid() || !ring_ || committedUnread > capacity_) return false;
		const uint64_t used = uint64_t(committedUnread) + rejected_ + grant_ + staged_ - published_;
		if (used > capacity_) return false;
		free = capacity_ - uint32_t(used);
		return true;
	}
	bool Begin(uint32_t committedUnread, uint32_t count, Lease &lease) {
		uint32_t free;
		if (active_ || !count || !Free(committedUnread, free) || count > free || serial_ == UINT64_MAX)
			return false;
		grant_ = count; active_ = ++serial_; lease = {owner_, active_};
		return true;
	}
	bool Matches(Lease lease) const { return owner_ == lease.owner && active_ && active_ == lease.token; }
	bool Acknowledge(Lease lease, int32_t count, uint32_t committedUnread) {
		uint32_t free;
		if (!Matches(lease) || !grant_ || staged_ || !Free(committedUnread, free)) return false;
		// An oversized acknowledgment is not evidence that those bytes were written.
		// Keep the original grant quarantined until full reset; never invent credits.
		if (count > 0 && uint32_t(count) > grant_) return false;
		staged_ = count > 0 ? uint32_t(count) : 0;
		grant_ = 0;
		if (!staged_) active_ = 0;
		return true;
	}
	bool Reject(Lease lease) {
		if (!Matches(lease) || !staged_ || published_) return false;
		rejected_ += staged_; staged_ = 0; active_ = 0;
		return true;
	}
	// Publish must be all-or-none, may not call guest code or query this ledger,
	// and must return true only after copying the entire exact input span.
	template<class AtomicPublish>
	bool Finish(Lease lease, bool parserOK, uint32_t processed, bool exactSpan, AtomicPublish publish) {
		if (!Matches(lease) || !staged_ || grant_ || published_) return false;
		if (!parserOK || processed != staged_ || !exactSpan || !publish()) {
			Reject(lease);
			return false;
		}
		published_ = staged_;
		return Finalize(lease, staged_);
	}
	bool Finalize(Lease lease, uint32_t count) {
		if (!Matches(lease) || !count || count != staged_ || published_ != staged_) return false;
		staged_ = published_ = 0; active_ = 0;
		return true;
	}
	void ResetStream() {
		// Keep owner/serial monotonic so a queued pre-reset action cannot match.
		rejected_ = grant_ = staged_ = published_ = 0; active_ = 0;
	}
	uint32_t Pending() const { return rejected_ + staged_ - published_; }
	uint32_t Rejected() const { return rejected_; }
	uint32_t Granted() const { return grant_; }
	uint32_t Capacity() const { return capacity_; }
	bool Valid() const {
		if (!owner_ || capacity_ > (INT32_MAX - 2048) / 2048 || bool(ring_) != bool(capacity_)) return false;
		if (uint64_t(rejected_) + grant_ + staged_ > capacity_ || (grant_ && staged_)) return false;
		if (published_ && published_ != staged_) return false;
		return bool(active_) == bool(grant_ || staged_) && active_ <= serial_;
	}
	// Explicit scalar visitation is shared by current-build serialization and
	// the source fixture. No padding bytes or host addresses enter a save state.
	template<class Visit> void VisitState(Visit visit) {
		visit(owner_); visit(serial_); visit(active_);
		visit(ring_); visit(capacity_); visit(rejected_); visit(grant_); visit(staged_); visit(published_);
	}
	static bool Span(uint32_t data, uint32_t capacity, uint32_t offset, uint32_t count,
		uint32_t &address, uint32_t &bytes) {
		if (!count || !capacity || capacity > (INT32_MAX - 2048) / 2048 || offset >= capacity || count > capacity - offset)
			return false;
		const uint64_t end = uint64_t(data) + uint64_t(capacity) * 2048;
		if (end > uint64_t(UINT32_MAX) + 1) return false;
		address = data + offset * 2048; bytes = count * 2048;
		return true;
	}

private:
	uint64_t owner_ = 0, serial_ = 0, active_ = 0;
	uint32_t ring_ = 0, capacity_ = 0, rejected_ = 0, grant_ = 0, staged_ = 0, published_ = 0;
};
