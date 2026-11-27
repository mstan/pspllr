// SPDX-License-Identifier: GPL-2.0-or-later
// Native PPREPLAY/checkpoint encoding; the shared owner has the only worker.
#pragma once
#include <recomp_diagnostics/opaque_writer.hpp>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <locale>
#include <vector>
namespace PspllrPlaytest {
struct Checkpoint {
 uint64_t seq=0,us=0,host_us=0;
 uint32_t buttons=0,analog=0,ram=0,regs=0;
};
class Writer {
 // Preserve the existing logical byte charge on every supported host ABI.
 struct LegacyRowCharge {std::vector<uint8_t> events;Checkpoint checkpoint;bool frame=false;};
 recomp::diagnostics::OpaqueWriter owner;
public:
 bool Open(const std::filesystem::path &root,const std::vector<uint8_t>&header) {
  return owner.open(root,recomp::diagnostics::OpaqueProfile::psp(),
    {{"events.pprec",header,false},{"checkpoints.jsonl",{},false}});
 }
 bool Push(std::vector<uint8_t> &&data,const Checkpoint &c,bool frame) {
  const auto size=data.size();
  if(size>SIZE_MAX-sizeof(LegacyRowCharge)){owner.invalidate();return false;}
  try {
   return owner.push([data=std::move(data),c,frame](recomp::diagnostics::OpaqueSink& sink) {
    if(!sink.write(0,data.data(),data.size()))return false;
    if(frame) {
     std::ostringstream checks;
     checks.imbue(std::locale::classic());
     checks<<"{\"seq\":"<<c.seq<<",\"guest_us\":"<<c.us<<",\"buttons\":"<<c.buttons
       <<",\"analog\":"<<c.analog<<",\"ram\":"<<c.ram<<",\"regs\":"<<c.regs
       <<",\"host_interval_us\":"<<c.host_us<<"}\n";
     const auto text=checks.str();return sink.write(1,text.data(),text.size());
    }
    return true;
   },{size+sizeof(LegacyRowCharge),size,frame?1u:0u});
  } catch(...) {owner.invalidate();return false;}
 }
 bool Good()const{return owner.good();}
 void Close(){owner.close();}
};
}
