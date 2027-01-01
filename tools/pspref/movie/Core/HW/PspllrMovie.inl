
// PSPLLR integration over the existing PES parser and adopted AVC decoder.
// This owns no guest memory, kernel, UID or scheduler domain.
#include "Core/HW/AvcDecoder.h"
#include "Core/HW/SimpleAudioDec.h"
#include <array>
#include "Core/HW/PspllrMpegSource.h"
#include <memory>
#include <deque>
#include <map>
#include <limits>
#include <optional>
#include <vector>
#include <algorithm>
#include <cstdint>
namespace psp_native_mpeg {
struct AccessUnit final {
    SourceSpan source;
    std::vector<std::uint8_t> elementary_stream;
    std::int64_t pts_90khz{-1};
    std::int64_t dts_90khz{-1};
    std::uint8_t stream_id{};
    std::uint64_t sequence{};
};

enum class ParseResult { no_complete_unit, appended_unit, malformed };

// MPEG-PS/PES video extractor.  It accepts arbitrary ring-buffer chunk sizes,
// retains an incomplete PES between calls, skips the PSMF header and non-video
// PES packets, and never manufactures timestamps for packets without PTS/DTS.
class PesVideoParser final {
public:
    ParseResult append(const std::vector<std::uint8_t>& bytes);
    [[nodiscard]] bool empty() const noexcept { return units_.empty(); }
    [[nodiscard]] std::size_t pending_bytes() const noexcept {
        return input_.size() + video_input_.size();
    }
    [[nodiscard]] std::size_t queued_units() const noexcept { return units_.size(); }
    // Make the final complete NAL/AU visible when the source has reached EOF.
    // The adapter uses this only at stream teardown; it does not guess an AU
    // boundary while more ring-buffer bytes may still arrive.
    void flush_pending();
    AccessUnit pop();
    bool oldest_source(std::uint64_t &position) const;
    void clear() noexcept;
    std::size_t ready_bytes() const {std::size_t n=0;for(const auto &u:units_) n+=u.elementary_stream.size();return n;}

private:
    struct TimestampAnchor {std::size_t offset;std::int64_t pts,dts;};
    std::deque<TimestampAnchor> timestamp_anchors_;
    std::size_t video_origin_{};
    std::uint64_t input_origin_=0;
    bool source_valid_=true;
    SourceBytes video_sources_;
    void drop_input(std::size_t size) {
      if(size>input_.size() || size>UINT64_MAX-input_origin_) {source_valid_=false;return;}
      input_.erase(input_.begin(),input_.begin()+size);input_origin_+=size;
    }
    std::vector<std::uint8_t> input_;
    std::vector<std::uint8_t> video_input_;
    std::deque<AccessUnit> units_;
    std::optional<AccessUnit> pending_;
    std::int64_t video_input_pts_{-1};
    std::int64_t video_input_dts_{-1};
    std::uint8_t video_input_stream_{};
    bool pending_has_vcl_{};
    std::uint64_t next_sequence_{};

    void append_video_payload(const AccessUnit& packet);
    void append_nal(const std::uint8_t* nal, std::size_t size,
                    std::int64_t pts, std::int64_t dts,
                    std::uint8_t stream_id);
};


namespace {
[[nodiscard]] std::size_t find_start_code(
    const std::vector<std::uint8_t>& data, const std::size_t from) noexcept {
  if (data.size() < 3U) return std::numeric_limits<std::size_t>::max();
  for (std::size_t index = from; index + 3U <= data.size(); ++index) {
    if (data[index] == 0U && data[index + 1U] == 0U &&
        data[index + 2U] == 1U) {
      return index;
    }
  }
  return std::numeric_limits<std::size_t>::max();
}

[[nodiscard]] std::uint16_t be16(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint16_t>(
      (static_cast<std::uint16_t>(bytes[0]) << 8U) | bytes[1]);
}

[[nodiscard]] std::int64_t parse_timestamp(const std::uint8_t* bytes) noexcept {
  return (static_cast<std::int64_t>((bytes[0] >> 1U) & 0x07U) << 30U) |
         (static_cast<std::int64_t>(bytes[1]) << 22U) |
         (static_cast<std::int64_t>((bytes[2] >> 1U) & 0x7FU) << 15U) |
         (static_cast<std::int64_t>(bytes[3]) << 7U) |
         static_cast<std::int64_t>((bytes[4] >> 1U) & 0x7FU);
}

[[nodiscard]] bool is_video_stream(const std::uint8_t stream_id) noexcept {
  return stream_id >= 0xE0U && stream_id <= 0xEFU;
}

[[nodiscard]] std::size_t non_pes_size(
    const std::vector<std::uint8_t>& data, const std::size_t start) noexcept {
  const std::uint8_t id = data[start + 3U];
  if (id == 0xBAU) {
    if (data.size() < start + 14U) return 0U;
    return 14U + (data[start + 13U] & 0x07U);
  }
  if (id == 0xB9U) return 4U;
  if (data.size() < start + 6U) return 0U;
  return 6U + be16(data.data() + start + 4U);
}

// A VCL NAL begins a new picture when first_mb_in_slice is zero.  This is a
// deliberately small Exp-Golomb reader: only the first ue(v) is needed, and
// emulation-prevention bytes are ignored while counting the prefix.
[[nodiscard]] bool vcl_starts_picture(const std::uint8_t* nal,
                                      const std::size_t size) noexcept {
  if (size < 2U) return false;
  std::vector<std::uint8_t> rbsp;
  rbsp.reserve(size - 1U);
  for (std::size_t index = 1U; index < size; ++index) {
    if (index >= 3U && nal[index - 2U] == 0U && nal[index - 1U] == 0U &&
        nal[index] == 3U) {
      continue;
    }
    rbsp.push_back(nal[index]);
  }
  std::uint32_t zeroes = 0U;
  for (const std::uint8_t byte : rbsp) {
    for (int bit = 7; bit >= 0; --bit) {
      const bool one = ((byte >> bit) & 1U) != 0U;
      if (one) return zeroes == 0U;
      ++zeroes;
      if (zeroes > 31U) return false;
    }
  }
  return false;
}

[[nodiscard]] std::uint8_t nal_type(const std::uint8_t* nal,
                                    const std::size_t size) noexcept {
  if (size == 0U) return 0U;
  const std::size_t start = nal[0] == 0U ? 3U : 0U;
  return start < size ? static_cast<std::uint8_t>(nal[start] & 0x1FU) : 0U;
}


}
ParseResult PesVideoParser::append(const std::vector<std::uint8_t>& bytes) {
  if (!bytes.empty()) input_.insert(input_.end(), bytes.begin(), bytes.end());
  bool queued = false;
  bool malformed = false;
  for (;;) {
    const std::size_t start = find_start_code(input_, 0U);
    if (start == std::numeric_limits<std::size_t>::max()) {
      if (input_.size() > 2U) drop_input(input_.size()-2);
      break;
    }
    if (start != 0U) drop_input(start);
    if (input_.size() < 4U) break;

    const std::uint8_t stream_id = input_[3U];
    std::size_t record_size = 0U;
    if (is_video_stream(stream_id)) {
      if(stream_id!=0xE0U) return ParseResult::malformed; // Explicit bounded stream zero.
      if (input_.size() < 6U) break;
      const std::size_t packet_length = be16(input_.data() + 4U);
      if (packet_length == 0U) {
        const std::size_t next = find_start_code(input_, 4U);
        if (next == std::numeric_limits<std::size_t>::max()) break;
        record_size = next;
      } else {
        record_size = 6U + packet_length;
        if (input_.size() < record_size) break;
      }
      if (record_size < 9U) {
        malformed = true;
        drop_input(std::min(record_size,input_.size()));
        continue;
      }
      const std::uint8_t header_length = input_[8U];
      const std::size_t payload = 9U + header_length;
      if (payload > record_size) {
        malformed = true;
        drop_input(1);
        continue;
      }
      const std::uint8_t flags = input_[7U];
      AccessUnit unit;
      unit.stream_id = stream_id;
      if ((flags & 0xC0U) == 0x80U || (flags & 0xC0U) == 0xC0U) {
        if (header_length < 5U || 14U > record_size) {
          malformed = true;
          drop_input(1);
          continue;
        }
        unit.pts_90khz = parse_timestamp(input_.data() + 9U);
        if ((flags & 0xC0U) == 0xC0U) {
          if (header_length < 10U || 19U > record_size) {
            malformed = true;
            drop_input(1);
            continue;
          }
          unit.dts_90khz = parse_timestamp(input_.data() + 14U);
        }
      }
      if (payload < record_size) {
        unit.elementary_stream.assign(input_.begin() + payload,
                                      input_.begin() + record_size);
      }
      unit.source={input_origin_+payload,input_origin_+record_size,true};
      drop_input(record_size);
      if (!unit.elementary_stream.empty()) {
        append_video_payload(unit);
        queued = queued || !units_.empty();
      }
      continue;
    }

    record_size = non_pes_size(input_, 0U);
    if (record_size == 0U || input_.size() < record_size) break;
    drop_input(record_size);
  }
  if (malformed) return ParseResult::malformed;
  return queued ? ParseResult::appended_unit : ParseResult::no_complete_unit;
}

void PesVideoParser::append_video_payload(const AccessUnit& packet) {
  if (video_input_.empty()) {
    video_input_pts_ = packet.pts_90khz;
    video_input_dts_ = packet.dts_90khz;
    video_input_stream_ = packet.stream_id;
  }
  // A PES timestamp belongs to the first AU commencing at/after its source
  // position. Preserve the byte position across partial NALs and consume the
  // anchor once; do not stamp every tiny AU in one PES with the same time.
  if(packet.pts_90khz>=0 || packet.dts_90khz>=0)
    timestamp_anchors_.push_back({video_origin_+video_input_.size(),packet.pts_90khz,packet.dts_90khz});
  video_sources_.Append(packet.elementary_stream.size(),packet.source.begin);
  video_input_.insert(video_input_.end(), packet.elementary_stream.begin(),
                     packet.elementary_stream.end());
  for (;;) {
    const std::size_t start = find_start_code(video_input_, 0U);
    if (start == std::numeric_limits<std::size_t>::max()) {
      if (video_input_.size() > 2U) {
        video_sources_.Drop(video_input_.size()-2U);
        video_origin_+=video_input_.size()-2U;
        video_input_.erase(video_input_.begin(),video_input_.end()-2);
      }
      return;
    }
    if (start != 0U) {video_sources_.Drop(start);video_origin_+=start;video_input_.erase(video_input_.begin(), video_input_.begin() + start);}
    const std::size_t next = find_start_code(video_input_, 3U);
    if (next == std::numeric_limits<std::size_t>::max()) return;
    append_nal(video_input_.data(), next, video_input_pts_, video_input_dts_,
               video_input_stream_);
    video_sources_.Drop(next);
    video_input_.erase(video_input_.begin(), video_input_.begin() + next);
    video_origin_+=next;
    if (video_input_.empty()) {
      video_input_pts_ = -1;
      video_input_dts_ = -1;
    } else if (packet.pts_90khz >= 0) {
      // A PES can complete one NAL and begin the next AU.  Its timestamp
      // belongs to that next AU, while an incomplete NAL keeps the previous
      // packet's timestamp until its start code is seen.
      video_input_pts_ = packet.pts_90khz;
      video_input_dts_ = packet.dts_90khz;
      video_input_stream_ = packet.stream_id;
    }
  }
}

void PesVideoParser::append_nal(const std::uint8_t* nal, const std::size_t size,
                                const std::int64_t pts, const std::int64_t dts,
                                const std::uint8_t stream_id) {
  if (size < 4U) return;
  const std::uint8_t type = nal_type(nal, size);
  const bool vcl = type == 1U || type == 5U;
  const bool starts_picture = vcl_starts_picture(nal + 3U, size - 3U);
  if ((type == 9U && pending_has_vcl_) ||
      (vcl && starts_picture && pending_has_vcl_)) {
    if (pending_.has_value() && !pending_->elementary_stream.empty()) {
      units_.push_back(std::move(*pending_));
    }
    pending_.reset();
    pending_has_vcl_ = false;
  }
  if (!pending_.has_value()) {
    pending_ = AccessUnit{};
    (void)pts;(void)dts;
    std::int64_t source_pts=-1,source_dts=-1;
    while(!timestamp_anchors_.empty() && timestamp_anchors_.front().offset<=video_origin_) {
      source_pts=timestamp_anchors_.front().pts;source_dts=timestamp_anchors_.front().dts;
      timestamp_anchors_.pop_front();
    }
    pending_->pts_90khz = source_pts;
    pending_->dts_90khz = source_dts;
    pending_->stream_id = stream_id;
    pending_->sequence = next_sequence_++;
  }
  pending_->source.Include(video_sources_.Slice(0,size));
  pending_->elementary_stream.insert(pending_->elementary_stream.end(), nal,
                                     nal + size);
  pending_has_vcl_ = pending_has_vcl_ || vcl;
}

void PesVideoParser::flush_pending() {
  if (!video_input_.empty()) {
    for (;;) {
      const std::size_t start = find_start_code(video_input_, 0U);
      if (start == std::numeric_limits<std::size_t>::max()) break;
      if (start != 0U) {
        video_sources_.Drop(start);video_origin_+=start;video_input_.erase(video_input_.begin(), video_input_.begin() + start);
      }
      const std::size_t next = find_start_code(video_input_, 3U);
      if (next == std::numeric_limits<std::size_t>::max()) {
        append_nal(video_input_.data(), video_input_.size(), video_input_pts_,
                   video_input_dts_, video_input_stream_);
        break;
      }
      append_nal(video_input_.data(), next, video_input_pts_, video_input_dts_,
                 video_input_stream_);
      video_sources_.Drop(next);
    video_input_.erase(video_input_.begin(), video_input_.begin() + next);
    video_origin_+=next;
    }
    video_origin_+=video_input_.size();video_input_.clear();video_sources_.Clear();
    video_input_pts_ = -1;
    video_input_dts_ = -1;
  }
  if (pending_.has_value() && pending_has_vcl_ &&
      !pending_->elementary_stream.empty()) {
    units_.push_back(std::move(*pending_));
    pending_.reset();
    pending_has_vcl_ = false;
  }
}

bool PesVideoParser::oldest_source(std::uint64_t &position) const {
 const std::uint64_t frontier=input_origin_+input_.size();position=frontier;
 if(!source_valid_ || !video_sources_.Matches(video_input_.size()) ||
    !video_sources_.Slice(0,video_input_.size()).Before(frontier)) return false;
 if(!input_.empty()) position=std::min(position,input_origin_);
 position=std::min(position,video_sources_.Oldest(frontier));
 auto retain=[&](const AccessUnit &unit) {
  if(!unit.source.Before(frontier) || (!unit.elementary_stream.empty() && unit.source.empty())) return false;
  if(!unit.source.empty()) position=std::min(position,unit.source.begin);return true;
 };
 if(pending_ && !retain(*pending_)) return false;
 for(const auto &unit:units_) if(!retain(unit)) return false;
 return true;
}

AccessUnit PesVideoParser::pop() {
  if (units_.empty()) return {};
  AccessUnit result = std::move(units_.front());
  units_.pop_front();
  return result;
}

void PesVideoParser::clear() noexcept {
  timestamp_anchors_.clear();video_origin_=0;input_origin_=0;source_valid_=true;video_sources_.Clear();
  input_.clear();
  video_input_.clear();
  units_.clear();
  pending_.reset();
  pending_has_vcl_ = false;
  video_input_pts_ = -1;
  video_input_dts_ = -1;
  next_sequence_ = 0U;
}


}

#include "Core/HW/PspllrAudioPes.inl"

class PspllrMovie {
public:
 struct Picture { int width=0,height=0; s64 pts=-1; std::vector<u8> planes[3]; };
 psp_native_mpeg::PesVideoParser parser;
 AvcDecoder decoder;
 psp_native_mpeg::AtracPrivatePesParser audioParser;
 std::optional<psp_native_mpeg::AtracAccessUnit> activeAudio;
 u32 activeAudioAddress=0,activeAudioES=0;
 size_t audioUnits=0;
 std::map<int,s64> timestamps;
 std::deque<Picture> ready;
 Picture current;

 static constexpr size_t kMaxHistory=64*1024*1024;
 // Decoder internals are rebuilt with the same adopted codecs.  These are
 // state commands, not diagnostics: retain AU acquisition/discard and picture
 // delivery order, including a currently acquired but unsubmitted AU.
 enum class StateOp : u32 {Append,VideoAcquire,VideoSubmit,VideoDiscard,
  AudioAcquire,AudioSubmit,AudioDiscard,Take,FlushTail,Stop,DrainDecoder,
  Declare,EndSource};
 struct ReplayOp {StateOp kind;u32 a=0,b=0;};
 static constexpr size_t kMaxReplayOps=262144;
 struct Snapshot {std::vector<u8> history;std::vector<ReplayOp> replay;
  size_t units=0,outputs=0,audioUnits=0;bool finished=false;int pixelMode=3;};
 std::vector<u8> history;
 std::vector<ReplayOp> replay;
 bool finished=false;
 int pixelMode=3;
 size_t bytes=0, units=0, outputs=0, epochUnits=0;
 bool stateReplayable=true;
 // Program stream size from the PSMF header; zero when the header names none.
 u32 declared=0;
 bool sourceEnded=false;
 std::optional<psp_native_mpeg::AccessUnit> active;
 u32 activeAddress=0,activeEs=0;
 bool failed=false;
 void Record(StateOp kind,u32 a=0,u32 b=0) {
  if(replay.size()==kMaxReplayOps) {stateReplayable=false;return;}
  replay.push_back({kind,a,b});
 }
 void Declare(u32 size) {declared=size;Record(StateOp::Declare,size);}
 // The header names the last byte of the stream, so accepting that byte ends the
 // source. An empty ring alone never does. Nothing can follow to delimit the last
 // picture or complete a partial audio unit, and keeping either would hold ring
 // packets for good: titles wait for the ring to drain before they stop.
 void EndDeclaredSource() {
  if(sourceEnded || finished || failed || !declared || bytes!=declared) return;
  sourceEnded=true;parser.flush_pending();
  if(const size_t partial=audioParser.discard_partial())
   WARN_LOG(Log::ME,"PSPLLR movie: declared end leaves %d bytes of an audio unit",(int)partial);
  Record(StateOp::EndSource);
 }
 bool Append(const std::vector<u8> &data) {

  if(finished || data.size()>kMaxHistory-history.size()) {
   ERROR_LOG(Log::ME,"PSPLLR movie: closed stream or bounded history capacity exceeded");failed=true;return false;
  }
  history.insert(history.end(),data.begin(),data.end());
  bytes+=data.size();
  if(parser.append(data)==psp_native_mpeg::ParseResult::malformed) {
   ERROR_LOG(Log::ME,"PSPLLR movie: malformed PES input");failed=true;
  }
  if(!failed) {
   auto audio=audioParser.append(data.data(),data.size());
   if(audio.status==psp_native_mpeg::AudioPesStatus::malformed || audio.status==psp_native_mpeg::AudioPesStatus::limit_exceeded) {failed=true;std::fprintf(stderr,"PSPLLR movie audio input: %s\n",audio.error.c_str());}
  }
  if(!failed) Record(StateOp::Append,(u32)data.size());
  return !failed;
 }

 bool DecodeUnit(const psp_native_mpeg::AccessUnit &unit) {
  if(failed) return false;
  timestamps[(int)epochUnits++]=unit.pts_90khz;++units;
  if(decoder.DecodePictures(unit.elementary_stream.data(),(int)unit.elementary_stream.size())<0) {
   ERROR_LOG(Log::ME,"PSPLLR movie: AVC refused access unit");failed=true;return false;
  }
  CopyPictures();return !failed;
 }
 bool DecodeOne() {
  return AcquireVideo(0,0) && SubmitActive();
 }
 bool AcquireVideo(u32 address,u32 es) {
  if(failed || active || parser.empty()) return false;
  active=parser.pop();activeAddress=address;activeEs=es;
  Record(StateOp::VideoAcquire,address,es);return true;
 }
 bool AcquireAudio(u32 address,u32 es) {
  if(failed || activeAudio || !audioParser.queued_units()) return false;
  activeAudio=audioParser.pop();
  if(!activeAudio) return false;
  activeAudioAddress=address;activeAudioES=es;
  Record(StateOp::AudioAcquire,address,es);return true;
 }
 bool SubmitAudio(AudioDecoder &codec,int16_t *pcm) {
  if(failed || !activeAudio) return false;
  const auto &coded=activeAudio->coded;int consumed=0,samples=0;
  if(!codec.Decode(coded.data(),(int)coded.size(),&consumed,2,pcm,&samples) ||
     samples!=2048 || consumed!=(int)coded.size()) {failed=true;return false;}
  ++audioUnits;activeAudio.reset();activeAudioAddress=activeAudioES=0;
  Record(StateOp::AudioSubmit);return true;
 }
 void DiscardAudio() {
  activeAudio.reset();activeAudioAddress=activeAudioES=0;
  Record(StateOp::AudioDiscard);
 }
 bool SubmitActive() {
  if(failed || !active) return false;
  auto unit=std::move(*active);active.reset();activeAddress=activeEs=0;
  // The AU is consumed even if the working codec buffers its picture.
  if(!DecodeUnit(unit)) return false;
  Record(StateOp::VideoSubmit);return true;
 }
 void DiscardActive(u32 es=0) {
  if(active && (!es || activeEs==es)) {active.reset();activeAddress=activeEs=0;}
  Record(StateOp::VideoDiscard,es);
 }
 void FlushDecoder() {
  decoder.Flush();timestamps.clear();ready.clear();epochUnits=0;
  // Class05 replay describes one continuous decoder epoch. Refuse snapshots
  // across this new control operation until its replay representation is qualified.
  stateReplayable=false;
 }
 void CopyPictures() {
  // Every plane is copied before the next decoder call invalidates Pictures().
  for(const auto &p:decoder.Pictures()) {
   if(ready.size()>=8 || p.width<=0 || p.width>480 || p.height<=0 || p.height>272) {failed=true;return;}
   Picture copy;copy.width=p.width;copy.height=p.height;
   auto t=timestamps.find(p.decodeIndex);
   if(t!=timestamps.end()) {copy.pts=t->second;timestamps.erase(t);}
   for(int i=0;i<3;i++) {
    int width=i?(p.width+1)/2:p.width,height=i?(p.height+1)/2:p.height;
    copy.planes[i].resize((size_t)width*height);
    for(int y=0;y<height;y++) memcpy(copy.planes[i].data()+(size_t)y*width,p.planes[i]+(size_t)y*p.strides[i],width);
   }
   ready.push_back(std::move(copy));
  }
 }
 bool Take() {
  if(ready.empty()) return false;
  current=std::move(ready.front());ready.pop_front();++outputs;
  Record(StateOp::Take);return true;
 }
 bool ConsumedSourcePrefix(u64 &prefix) const {
  std::uint64_t video=0,audio=0;
  if(bytes!=history.size() || !parser.oldest_source(video) || !audioParser.oldest_source(audio) || video>bytes || audio>bytes) return false;
  prefix=std::min(video,audio);
  if(active) {if(!active->source.Before(bytes) || active->source.empty()) return false;prefix=std::min<u64>(prefix,active->source.begin);}
  if(activeAudio) {if(!activeAudio->source.Before(bytes) || activeAudio->source.empty()) return false;prefix=std::min<u64>(prefix,activeAudio->source.begin);}
  return true;
 }
 size_t ReadyBytes() const {
  return parser.ready_bytes()+ready.size()*2048+audioParser.queued_units()*psp_native_mpeg::kAtracAccessUnitBytes+
    (active?active->elementary_stream.size():0)+(activeAudio?activeAudio->header.size()+activeAudio->coded.size():0);
 }
 bool DrainDecoder() {
  if(failed) return false;
  // Stop only submitted decoder work. Never flush the PES parser, acquire a
  // queued AU, consume an outstanding caller AU or declare the source ended.
  decoder.StopPictures();CopyPictures();decoder.Flush();
  timestamps.clear();epochUnits=0;Record(StateOp::DrainDecoder);
  return !failed;
 }
 void Finish() {
  // Only an explicit guest stop calls this; an empty ring is never EOS.

  if(finished || failed) return;
  parser.flush_pending();Record(StateOp::FlushTail);while(DecodeOne()) {}
  decoder.StopPictures();CopyPictures();finished=true;Record(StateOp::Stop);
 }

 Snapshot Save() const {return {history,replay,units,outputs,audioUnits,finished,pixelMode};}
 static std::unique_ptr<PspllrMovie> Restore(const Snapshot &s,AudioDecoder *audio=nullptr) {
  if(s.pixelMode<0 || s.pixelMode>3 || s.history.size()>kMaxHistory ||
     s.replay.size()>kMaxReplayOps || s.units>s.history.size()/4+1 ||
     s.audioUnits>s.history.size()/psp_native_mpeg::kAtracAccessUnitBytes+1 ||
     s.outputs>s.units+1) return nullptr;
  auto next=std::make_unique<PspllrMovie>();
  next->pixelMode=s.pixelMode;
  size_t at=0;std::array<int16_t,4096> scratch{};
  for(const auto &op:s.replay) {
   if(op.kind!=StateOp::VideoAcquire && op.kind!=StateOp::AudioAcquire && op.b) return nullptr;
   switch(op.kind) {
   case StateOp::Append:
    if(op.a>s.history.size()-at) return nullptr;
    if(!next->Append(std::vector<u8>(s.history.begin()+at,s.history.begin()+at+op.a))) return nullptr;
    at+=op.a;break;
   case StateOp::VideoAcquire:if(!next->AcquireVideo(op.a,op.b)) return nullptr;break;
   case StateOp::VideoSubmit:if(op.a || !next->SubmitActive()) return nullptr;break;
   case StateOp::VideoDiscard:next->DiscardActive(op.a);break;
   case StateOp::AudioAcquire:if(!next->AcquireAudio(op.a,op.b)) return nullptr;break;
   case StateOp::AudioSubmit:if(op.a || !audio || !next->SubmitAudio(*audio,scratch.data())) return nullptr;break;
   case StateOp::AudioDiscard:if(op.a) return nullptr;next->DiscardAudio();break;
   case StateOp::Take:if(op.a || !next->Take()) return nullptr;break;
   case StateOp::FlushTail:if(op.a || next->finished) return nullptr;next->parser.flush_pending();next->Record(op.kind);break;
   case StateOp::Stop:
    if(op.a || next->finished) return nullptr;
    next->decoder.StopPictures();next->CopyPictures();next->finished=true;next->Record(op.kind);break;
   case StateOp::DrainDecoder:if(op.a || !next->DrainDecoder()) return nullptr;break;
   case StateOp::Declare:if(next->declared || next->bytes) return nullptr;next->Declare(op.a);break;
   case StateOp::EndSource:if(op.a) return nullptr;next->EndDeclaredSource();if(!next->sourceEnded) return nullptr;break;
   default:return nullptr;
   }
   if(next->failed || !next->stateReplayable) return nullptr;
  }
  if(at!=s.history.size() || next->units!=s.units || next->outputs!=s.outputs ||
     next->audioUnits!=s.audioUnits || next->finished!=s.finished) return nullptr;
  return next;
 }
 ~PspllrMovie() {
  std::fprintf(stderr,"PSPLLR movie frontend: bytes=%llu units=%llu outputs=%llu queued=%d failed=%d",(unsigned long long)bytes,(unsigned long long)units,(unsigned long long)outputs,(int)ready.size(),failed);
 }
};
