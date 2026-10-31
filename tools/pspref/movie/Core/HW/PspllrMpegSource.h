// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>

namespace psp_native_mpeg {
// Byte positions in one admitted source epoch, before PES/ES transformations.
// An AU may cover several disjoint PES payloads; its envelope retains their
// oldest source byte. The ring retires only the common consumed prefix, so holes
// and shared audio/video intervals are never refunded or counted twice.
struct SourceSpan {
 std::uint64_t begin=0,end=0;bool valid=true;
 bool empty() const { return begin==end; }
 void Include(const SourceSpan &other) {
  if(!other.valid || other.begin>other.end) {valid=false;return;}
  if(other.empty()) return;
  if(empty()) {begin=other.begin;end=other.end;}
  else {begin=std::min(begin,other.begin);end=std::max(end,other.end);}
 }
 bool Before(std::uint64_t frontier) const {return valid && begin<=end && end<=frontier;}
};

// Parallel metadata only: no guest/encoded bytes or decoder state live here.
// Consuming/transferring a slice preserves its original transport positions.
class SourceBytes {
 struct Piece {std::size_t size;std::uint64_t begin;};
 std::deque<Piece> pieces_;
 std::size_t bytes_=0;bool valid_=true;
public:
 void Append(std::size_t size,std::uint64_t begin) {
  if(!size) return;
  if(size>std::numeric_limits<std::size_t>::max()-bytes_ ||
     size>std::numeric_limits<std::uint64_t>::max()-begin) {valid_=false;return;}
  if(!pieces_.empty() && pieces_.back().begin+pieces_.back().size==begin) pieces_.back().size+=size;
  else pieces_.push_back({size,begin});
  bytes_+=size;
 }
 SourceSpan Slice(std::size_t offset,std::size_t size) const {
  SourceSpan span;
  if(!valid_ || offset>bytes_ || size>bytes_-offset) {span.valid=false;return span;}
  for(const auto &piece:pieces_) {
   if(offset>=piece.size) {offset-=piece.size;continue;}
   const std::size_t take=std::min(size,piece.size-offset);
   span.Include({piece.begin+offset,piece.begin+offset+take,true});
   size-=take;offset=0;if(!size) break;
  }
  return span;
 }
 void Drop(std::size_t size) {
  if(size>bytes_) {valid_=false;return;}
  bytes_-=size;
  while(size) {
   auto &piece=pieces_.front();const auto take=std::min(size,piece.size);
   piece.begin+=take;piece.size-=take;size-=take;
   if(!piece.size) pieces_.pop_front();
  }
 }
 bool Matches(std::size_t bytes) const {return valid_ && bytes_==bytes;}
 std::uint64_t Oldest(std::uint64_t fallback) const {return pieces_.empty()?fallback:pieces_.front().begin;}
 void Clear() {*this={};}
};
} // namespace psp_native_mpeg
