// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Edited members of a CPK archive, presented without changing the disc. tools/pspref/pspllr_archive.py
// is the reference: both turn the same archive and the same pack into the same bytes. No emulator
// types, so pspllr_archive_test.py can compile this alone. The caller serialises access.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace PspllrArchive {
using Bytes = std::vector<uint8_t>;
using Digest = std::array<uint8_t, 32>;
using Hasher = Digest (*)(const uint8_t *, size_t);
// Copies up to size bytes from a position and returns how many there were.
using Reader = std::function<size_t(uint64_t at, uint8_t *out, size_t size)>;
constexpr uint64_t Sector = 2048, Limit = 0x7fffffff;
constexpr size_t CacheBytes = 32 * 1024 * 1024;
constexpr uint32_t TocSeed = 0xdeadbeef;

struct Error : std::runtime_error {
	using std::runtime_error::runtime_error;
};
inline void Need(bool condition, const char *message) {
	if (!condition) throw Error(message);
}
inline void Need(bool condition, const char *message, const std::string &name) {
	if (!condition) throw Error(message + name);
}
inline uint32_t Little32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
inline uint64_t Big(const uint8_t *p, size_t width) {
	uint64_t value = 0;
	while (width--) value = value << 8 | *p++;
	return value;
}
inline uint64_t Aligned(uint64_t at) { return (at + Sector - 1) / Sector * Sector; }
inline Bytes ReadExactly(const Reader &read, uint64_t at, size_t size) {
	Bytes out(size);
	Need(read(at, out.data(), size) == size, "Short archive read");
	return out;
}

// The archive library's sum. A file starts from its length, the index from TocSeed.
inline uint32_t Checksum(const uint8_t *data, size_t size, uint32_t seed) {
	uint32_t h = seed;
	for (size_t i = 0; i < size; ++i) h = h * 769 + data[i];
	return h ? ~h : 0xfffffffeu;
}

// CRILAYLA: 256 plain bytes, then a bit stream read from the end backwards. Other data is returned as it is.
inline Bytes Unpack(const Bytes &data) {
	if (data.size() < 8 || std::memcmp(data.data(), "CRILAYLA", 8)) return data;
	Need(data.size() >= 16, "Short packed member");
	const uint64_t size = Little32(&data[8]), stream = Little32(&data[12]);
	Need(16 + stream + 256 <= data.size() && size <= Limit, "Invalid packed member");
	const uint8_t *source = &data[16];
	size_t at = (size_t)stream;
	uint32_t pool = 0;
	unsigned left = 0;
	const auto bits = [&](unsigned count) -> uint32_t {
		while (left < count) {
			Need(at > 0, "Truncated packed member");
			pool = pool << 8 | source[--at];
			left += 8;
		}
		left -= count;
		return pool >> left & ((1u << count) - 1);
	};
	Bytes out((size_t)size + 256);
	std::memcpy(out.data(), source + stream, 256);
	uint8_t *body = out.data() + 256;
	size_t to = (size_t)size;
	while (to) {
		if (!bits(1)) {
			body[--to] = (uint8_t)bits(8);
			continue;
		}
		const size_t distance = bits(13) + 3;
		size_t length = 3;
		uint32_t step = 0;
		bool more = true;
		for (const unsigned width : {2u, 3u, 5u}) {
			step = bits(width);
			length += step;
			if (step != (1u << width) - 1) {
				more = false;
				break;
			}
		}
		while (more) {
			step = bits(8);
			length += step;
			more = step == 255;
		}
		Need(length <= to && to - 1 + distance < size, "Invalid packed reference");
		for (; length; --length) {
			--to;
			body[to] = body[to + distance];
		}
	}
	return out;
}

// One @UTF table, big-endian, with its fixed-width cells writable in place.
class Table {
public:
	uint32_t count = 0;

	explicit Table(Bytes bytes) : data_(std::move(bytes)) {
		masked_ = data_.size() < 4 || std::memcmp(data_.data(), "@UTF", 4);
		if (masked_) Mask(data_);
		Need(data_.size() >= 32 && !std::memcmp(data_.data(), "@UTF", 4), "Unknown archive table");
		const uint64_t size = Big(&data_[4], 4), rows = Big(&data_[8], 4);
		strings_ = Big(&data_[12], 4) + 8;
		const size_t columns = (size_t)Big(&data_[24], 2);
		width_ = Big(&data_[26], 2);
		count = (uint32_t)Big(&data_[28], 4);
		rows_ = rows + 8;
		Need(size + 8 <= data_.size() && rows + width_ * count <= size, "Invalid archive table");
		size_t at = 32, cell = 0;
		for (size_t i = 0; i < columns; ++i) {
			Need(at + 5 <= data_.size(), "Truncated archive table");
			const uint8_t flags = data_[at], kind = flags & 15, storage = flags & 0xf0;
			const uint64_t name = Big(&data_[at + 1], 4);
			at += 5;
			Need(Width(kind) && (storage == 0x10 || storage == 0x30 || storage == 0x50), "Unknown archive column");
			Column column{kind, storage != 0x10, storage == 0x50, storage == 0x50 ? cell : at};
			if (storage == 0x30) at += Width(kind);
			if (storage == 0x50) cell += Width(kind);
			columns_[Text(name)] = column;
		}
		Need(at <= data_.size() && cell <= width_, "Invalid archive row");
	}
	// A cell of its own in every row, so that one row can change.
	bool Own(const std::string &name) const {
		const auto it = columns_.find(name);
		return it != columns_.end() && it->second.own;
	}
	bool Has(const std::string &name) const { return Get(name).stored; }
	uint64_t Number(const std::string &name, uint32_t row = 0) const {
		const Column &column = Get(name);
		Need(column.stored && column.kind < 8, "Unexpected archive column type: ", name);
		return Big(&data_[Place(column, row)], Width(column.kind));
	}
	std::string String(const std::string &name, uint32_t row) const {
		const Column &column = Get(name);
		if (!column.stored) return {};
		Need(column.kind == 10, "Unexpected archive column type: ", name);
		return Text(Big(&data_[Place(column, row)], 4));
	}
	void Set(const std::string &name, uint32_t row, uint64_t value) {
		const Column &column = Get(name);
		Need(column.own && column.kind < 8, "Archive column cannot change: ", name);
		const size_t width = Width(column.kind), at = Place(column, row);
		Need(width == 8 || value < 1ull << 8 * width, "Archive value does not fit: ", name);
		for (size_t i = 0; i < width; ++i) data_[at + i] = (uint8_t)(value >> 8 * (width - 1 - i));
	}
	Bytes Stored() const {
		Bytes out = data_;
		if (masked_) Mask(out);
		return out;
	}

private:
	struct Column {
		uint8_t kind;
		bool stored, own;
		size_t at;
	};
	static size_t Width(uint8_t kind) {
		static constexpr uint8_t widths[16] = {1, 1, 2, 2, 4, 4, 8, 8, 4, 0, 4, 8, 0, 0, 0, 0};
		return widths[kind & 15];
	}
	static void Mask(Bytes &data) {
		uint32_t key = 0x655f;
		for (auto &byte : data) {
			byte ^= (uint8_t)key;
			key *= 0x4115;
		}
	}
	const Column &Get(const std::string &name) const {
		const auto it = columns_.find(name);
		Need(it != columns_.end(), "Missing archive column: ", name);
		return it->second;
	}
	size_t Place(const Column &column, uint32_t row) const {
		Need(row < count, "Invalid archive row");
		const size_t at = column.own ? (size_t)(rows_ + row * width_ + column.at) : column.at;
		Need(at + Width(column.kind) <= data_.size(), "Invalid archive row");
		return at;
	}
	std::string Text(uint64_t offset) const {
		const uint64_t start = strings_ + offset;
		Need(start < data_.size(), "Invalid archive string");
		const auto end = std::find(data_.begin() + (size_t)start, data_.end(), (uint8_t)0);
		Need(end != data_.end(), "Invalid archive string");
		return std::string(data_.begin() + (size_t)start, end);
	}
	Bytes data_;
	bool masked_ = false;
	uint64_t strings_ = 0, rows_ = 0, width_ = 0;
	std::map<std::string, Column> columns_;
};

struct Edit {
	uint32_t offset, removed, size;
	const uint8_t *data;
};
struct Change {
	uint32_t storedSize = 0, resultSize = 0;
	Digest storedHash{}, resultHash{};
	std::vector<Edit> edits;
};

// The members one mod changes. Edits point into the pack's own bytes.
class Pack {
public:
	std::string image;
	std::map<std::string, Change> members;

	explicit Pack(Bytes bytes) : bytes_(std::move(bytes)) {
		Need(!std::memcmp(Take(8), "PSPARC01", 8), "Unknown archive pack");
		const uint8_t *digest = Take(32);
		for (int i = 0; i < 32; ++i) {
			image += "0123456789abcdef"[digest[i] >> 4];
			image += "0123456789abcdef"[digest[i] & 15];
		}
		for (uint32_t left = Number(); left; --left) {
			const uint32_t length = Number();
			const auto *text = (const char *)Take(length);
			const std::string name(text, length);
			Change change;
			change.storedSize = Number();
			std::memcpy(change.storedHash.data(), Take(32), 32);
			change.resultSize = Number();
			std::memcpy(change.resultHash.data(), Take(32), 32);
			uint64_t end = 0;
			for (uint32_t edits = Number(); edits; --edits) {
				Edit edit{};
				edit.offset = Number();
				edit.removed = Number();
				edit.size = Number();
				edit.data = Take(edit.size);
				Need(edit.offset >= end, "Overlapping edits");
				end = (uint64_t)edit.offset + edit.removed;
				change.edits.push_back(edit);
			}
			Need(!name.empty() && members.emplace(name, std::move(change)).second, "Invalid archive pack member");
		}
		Need(at_ == bytes_.size(), "Trailing archive pack data");
	}
	Pack(const Pack &) = delete;
	Pack &operator=(const Pack &) = delete;

private:
	const uint8_t *Take(size_t size) {
		Need(size <= bytes_.size() - at_, "Truncated archive pack");
		at_ += size;
		return bytes_.data() + at_ - size;
	}
	uint32_t Number() { return Little32(Take(4)); }
	const Bytes bytes_;
	size_t at_ = 0;
};

inline Bytes Apply(const Bytes &original, const std::vector<Edit> &edits) {
	Bytes out;
	size_t at = 0;
	for (const auto &edit : edits) {
		Need(edit.offset >= at && (uint64_t)edit.offset + edit.removed <= original.size(), "Edit outside its member");
		out.insert(out.end(), original.begin() + at, original.begin() + edit.offset);
		out.insert(out.end(), edit.data, edit.data + edit.size);
		at = (size_t)edit.offset + edit.removed;
	}
	out.insert(out.end(), original.begin() + at, original.end());
	return out;
}

// The archive as the title reads it. Original bytes keep their places; the index rows of edited
// members point past the end of the original, where the edited bytes stand unpacked. A member
// whose guard fails keeps its original row and is named in faults. Every member is made once
// here, to check it and to fill in its row, and again when it is read.
class View {
public:
	std::vector<std::pair<std::string, std::string>> faults;
	uint64_t baseSize = 0, size = 0;
	size_t edited = 0;

	View(const Reader &disc, uint64_t originalSize, std::vector<std::shared_ptr<const Pack>> packs, Hasher hash)
	    : baseSize(originalSize), size(originalSize), packs_(std::move(packs)), hash_(hash) {
		Table header = TableAt(disc, 0, "CPK ");
		const uint64_t tocAt = header.Has("TocOffset") ? header.Number("TocOffset") : 0;
		const uint64_t content = header.Has("ContentOffset") ? header.Number("ContentOffset") : 0;
		Need(tocAt && content, "The archive has no name index");
		Table toc = TableAt(disc, tocAt, "TOC ");
		const uint64_t base = std::min(tocAt, content);
		const Bytes originalHeader = header.Stored(), originalToc = toc.Stored();
		std::map<std::string, uint32_t> rows;
		for (uint32_t row = 0; row < toc.count; ++row) {
			const std::string folder = toc.String("DirName", row), file = toc.String("FileName", row);
			Need(rows.emplace(folder.empty() ? file : folder + '/' + file, row).second, "Duplicate archive member");
		}
		std::map<std::string, const Change *> wanted;
		for (const auto &pack : packs_)
			for (const auto &item : pack->members)
				Need(wanted.emplace(item.first, &item.second).second, "Two mods change ", item.first);
		uint64_t end = Aligned(originalSize);
		int64_t packed = 0, unpacked = 0;
		for (const auto &item : wanted) {
			const Change &change = *item.second;
			Member member{&change, 0};
			uint32_t row = 0;
			Bytes result;
			size_t originalLength = 0;
			try {
				const auto found = rows.find(item.first);
				Need(found != rows.end(), "not in the archive");
				row = found->second;
				member.source = base + toc.Number("FileOffset", row);
				const uint64_t stored = toc.Number("FileSize", row);
				Need(member.source <= originalSize && stored <= originalSize - member.source, "Member outside the archive");
				Need(stored == change.storedSize, "original bytes differ");
				const Bytes original = Original(disc, member);
				originalLength = original.size();
				Need(originalLength == toc.Number("ExtractSize", row), "unpacked size differs");
				result = PspllrArchive::Apply(original, change.edits);
				Need(result.size() == change.resultSize && hash_(result.data(), result.size()) == change.resultHash, "edited bytes differ");
				Need(end + result.size() <= Limit, "archive would pass 2 GiB");
			} catch (const Error &error) {
				faults.emplace_back(item.first, error.what());
				continue;
			}
			toc.Set("FileSize", row, result.size());
			toc.Set("ExtractSize", row, result.size());
			toc.Set("FileOffset", row, end - base);
			if (toc.Own("CRC")) toc.Set("CRC", row, Checksum(result.data(), result.size(), (uint32_t)result.size()));
			packed += (int64_t)result.size() - change.storedSize;
			unpacked += (int64_t)result.size() - (int64_t)originalLength;
			members_.emplace(end, member);
			end = size = Aligned(end + result.size());
		}
		edited = members_.size();
		if (!edited) return;
		const Bytes index = toc.Stored();
		header.Set("ContentSize", 0, size - content);
		for (const auto &total : {std::make_pair("EnabledPackedSize", packed), std::make_pair("EnabledDataSize", unpacked)})
			if (header.Own(total.first)) header.Set(total.first, 0, (uint64_t)std::max<int64_t>(0, (int64_t)header.Number(total.first) + total.second));
		if (header.Own("TocCrc")) header.Set("TocCrc", 0, Checksum(index.data(), index.size(), TocSeed));
		patches_ = {{16, header.Stored(), originalHeader}, {tocAt + 16, index, originalToc}};
	}

	// base holds the original archive's bytes, from the disc or an installed copy; disc is the disc's
	// own, from which edited members are made. Throws Error if a member no longer passes its guard.
	size_t Read(const Reader &base, const Reader &disc, uint64_t at, uint8_t *out, size_t length) {
		if (at >= size) return 0;
		length = (size_t)std::min<uint64_t>(length, size - at);
		size_t filled = 0;
		if (at < baseSize) {
			const size_t want = (size_t)std::min<uint64_t>(length, baseSize - at);
			filled = base(at, out, want);
			for (const auto &patch : patches_) Lay(out, at, filled, patch.start, patch.data);
			if (filled < want) return filled;
		}
		std::memset(out + filled, 0, length - filled);
		auto it = members_.upper_bound(at);
		if (it != members_.begin()) --it;
		for (; it != members_.end() && it->first < at + length; ++it)
			if (at < it->first + it->second.change->resultSize) Lay(out, at, length, it->first, *Made(disc, it->first, it->second));
		return length;
	}
	// Index bytes the title took from this view, on their way into an installed copy, become the
	// original's again. Bytes the title made itself stay. Returns whether anything was changed.
	bool Restore(uint64_t at, uint8_t *data, size_t length) const {
		bool changed = false;
		for (const auto &patch : patches_) {
			const uint64_t from = std::max(at, patch.start), to = std::min<uint64_t>(at + length, patch.start + patch.data.size());
			if (from >= to) continue;
			const size_t offset = (size_t)(from - patch.start), count = (size_t)(to - from);
			if (std::memcmp(data + (from - at), patch.data.data() + offset, count)) continue;
			std::memcpy(data + (from - at), patch.original.data() + offset, count);
			changed = true;
		}
		return changed;
	}
	bool Indexed(uint64_t at, size_t length) const {
		for (const auto &patch : patches_)
			if (at < patch.start + patch.data.size() && patch.start < at + length) return true;
		return false;
	}

private:
	struct Member {
		const Change *change;
		uint64_t source;
	};
	struct Patch {
		uint64_t start;
		Bytes data, original;
	};
	Table TableAt(const Reader &disc, uint64_t at, const char *magic) const {
		Need(at <= baseSize && baseSize - at >= 16, "Unknown archive chunk");
		const Bytes head = ReadExactly(disc, at, 16);
		const uint64_t length = Little32(&head[8]) | (uint64_t)Little32(&head[12]) << 32;
		Need(!std::memcmp(head.data(), magic, 4), "Unknown archive chunk");
		Need(length <= 64u << 20 && length <= baseSize - at - 16, "Invalid archive chunk");
		return Table(ReadExactly(disc, at + 16, (size_t)length));
	}
	Bytes Original(const Reader &disc, const Member &member) const {
		const Bytes stored = ReadExactly(disc, member.source, member.change->storedSize);
		Need(hash_(stored.data(), stored.size()) == member.change->storedHash, "original bytes differ");
		return Unpack(stored);
	}
	std::shared_ptr<const Bytes> Made(const Reader &disc, uint64_t at, const Member &member) {
		for (auto it = cache_.begin(); it != cache_.end(); ++it)
			if (it->first == at) {
				cache_.splice(cache_.begin(), cache_, it);
				return cache_.front().second;
			}
		auto made = std::make_shared<const Bytes>(PspllrArchive::Apply(Original(disc, member), member.change->edits));
		Need(made->size() == member.change->resultSize, "edited bytes differ");
		cache_.emplace_front(at, made);
		cached_ += made->size();
		while (cached_ > CacheBytes && cache_.size() > 1) {
			cached_ -= cache_.back().second->size();
			cache_.pop_back();
		}
		return made;
	}
	static void Lay(uint8_t *out, uint64_t at, size_t length, uint64_t start, const Bytes &data) {
		const uint64_t from = std::max(at, start), to = std::min<uint64_t>(at + length, start + data.size());
		if (from < to) std::memcpy(out + (from - at), data.data() + (from - start), (size_t)(to - from));
	}
	std::vector<std::shared_ptr<const Pack>> packs_;
	Hasher hash_;
	std::map<uint64_t, Member> members_;
	std::vector<Patch> patches_;
	std::list<std::pair<uint64_t, std::shared_ptr<const Bytes>>> cache_;
	size_t cached_ = 0;
};

// One open file: the archive on the disc, or a copy the title installs. A copy holds the original
// archive, always: what a title reads is the view, what it stores is the original, so turning the
// mod off or changing it needs no new installation. A copy of another size is not one of this
// archive, or not finished, and reads as it is.
struct Under {
	std::function<size_t(uint64_t at, uint8_t *out, size_t size)> read;
	std::function<size_t(uint64_t at, const uint8_t *data, size_t size)> write;
	std::function<uint64_t()> size;
};
struct Counters {
	uint64_t restored = 0, dropped = 0;
};
inline uint64_t SeenSize(const View &view, uint64_t stored) { return stored == view.baseSize ? view.size : stored; }
inline size_t ReadFile(View &view, const Under &under, const Reader &disc, uint64_t at, uint8_t *out, size_t length) {
	return under.size() == view.baseSize ? view.Read(under.read, disc, at, out, length) : under.read(at, out, length);
}
inline size_t WriteCopy(const View &view, const Under &under, uint64_t at, const uint8_t *data, size_t length, Counters &counters) {
	const size_t kept = at < view.baseSize ? (size_t)std::min<uint64_t>(length, view.baseSize - at) : 0;
	if (kept) {
		size_t written;
		if (view.Indexed(at, kept)) {
			Bytes own(data, data + kept);
			counters.restored += view.Restore(at, own.data(), kept);
			written = under.write(at, own.data(), kept);
		} else
			written = under.write(at, data, kept);
		if (written != kept) return written;
	}
	// Past the original's end stand edited members only; they are made from the pack when read.
	counters.dropped += length - kept;
	return length;
}
} // namespace PspllrArchive
