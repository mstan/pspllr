// SPDX-License-Identifier: GPL-2.0-or-later
// Original PSPLLR implementation; other recompilers' user flows informed requirements.
// One CPU-thread producer. Worker owns only byte copies, never guest APIs.
#pragma once
#include <atomic>
#include <cstdint>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>
#include <utility>
namespace PspllrPlaytest {
struct Checkpoint {
 uint64_t seq=0,us=0,host_us=0;
 uint32_t buttons=0,analog=0,ram=0,regs=0;
};
class Writer {
 struct Row {std::vector<uint8_t> events;Checkpoint checkpoint;bool frame=false;};
 std::mutex mutex;
 std::condition_variable wake;
 std::deque<Row> queue;
 size_t queuedBytes=0;
 uint64_t acceptedEventBytes=0,acceptedFrames=0;
 bool stopping=false;
 std::thread thread;
 std::ofstream events,checks;
 std::atomic<bool> error{false};
 static constexpr size_t Limit=16*1024*1024, Rows=4096;
 void Run() {
  auto flushed=std::chrono::steady_clock::now();
  for(;;) {
   Row row;bool have=false,done=false;
   {
    std::unique_lock<std::mutex> lock(mutex);
    wake.wait_for(lock,std::chrono::milliseconds(20),[&]{return stopping||!queue.empty();});
    if(!queue.empty()) {row=std::move(queue.front());queue.pop_front();have=true;}
    done=stopping&&queue.empty();
   }
   if(have) {
    if(!row.events.empty()) events.write((const char*)row.events.data(),row.events.size());
    if(row.frame) {const auto &c=row.checkpoint;
     checks<<"{\"seq\":"<<c.seq<<",\"guest_us\":"<<c.us<<",\"buttons\":"<<c.buttons
       <<",\"analog\":"<<c.analog<<",\"ram\":"<<c.ram<<",\"regs\":"<<c.regs
       <<",\"host_interval_us\":"<<c.host_us<<"}\n";
    }
    {std::lock_guard<std::mutex> lock(mutex);queuedBytes-=row.events.size()+sizeof(Row);}
    if(!events||!checks) error=true;
   }
   const auto now=std::chrono::steady_clock::now();
   if(done||now-flushed>=std::chrono::milliseconds(100)) {
    events.flush();checks.flush();flushed=now;
    if(!events||!checks) error=true;
   }
   if(done) break;
  }
  events.close();checks.close();if(events.fail()||checks.fail())error=true;
 }
public:
 ~Writer(){Close();}
 bool Open(const std::filesystem::path &root,const std::vector<uint8_t>&header) {
  // A state restore starts a new segment, with a fresh queue/stream lifetime.
  Close();
  if(events.is_open())events.close();if(checks.is_open())checks.close();
  events.clear();checks.clear();
  {std::lock_guard<std::mutex> lock(mutex);queue.clear();queuedBytes=0;
   acceptedEventBytes=0;acceptedFrames=0;stopping=false;error=false;}
  events.open(root/"events.pprec",std::ios::binary|std::ios::trunc);
  checks.open(root/"checkpoints.jsonl",std::ios::binary|std::ios::trunc);
  events.write((const char*)header.data(),header.size());events.flush();
  if(!events||!checks)return false;
  try {thread=std::thread([this]{Run();});}catch(...){return false;}
  return true;
 }
 bool Push(std::vector<uint8_t> &&data,const Checkpoint &c,bool frame) {
  if(error)return false;
  std::lock_guard<std::mutex> lock(mutex);
  if(stopping||data.size()>Limit-sizeof(Row)||queuedBytes>Limit-data.size()-sizeof(Row)||queue.size()>=Rows||
     data.size()>64ull*1024*1024-acceptedEventBytes||(frame&&acceptedFrames>=216000)) {error=true;return false;}
  acceptedEventBytes+=data.size();if(frame)++acceptedFrames;
  queuedBytes+=data.size()+sizeof(Row);
  queue.push_back({std::move(data),c,frame});wake.notify_one();return true;
 }
 bool Good()const{return !error.load();}
 void Close() {
  {std::lock_guard<std::mutex> lock(mutex);stopping=true;}wake.notify_all();
  if(thread.joinable())thread.join();
 }
};
}
