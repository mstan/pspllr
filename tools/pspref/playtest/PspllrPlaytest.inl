// SPDX-License-Identifier: GPL-2.0-or-later
// Included once, at the end of adopted Core/Replay.cpp. No second replay engine.
#include "Core/PspllrPlaytest.h"
#include "Core/PspllrPlaytestWriter.h"
#include "Common/Crypto/sha256.h"
#include "Core/PspllrDigest.h"
#include "Core/Core.h"
#include "Core/CoreTiming.h"
#include "Core/Config.h"
#include "Core/MemMap.h"
#include "Core/MIPS/MIPS.h"
#include "Core/SaveState.h"
#include "Core/HLE/sceCtrl.h"
#include "Core/PspllrMods.h"
#if @WINDOW@
#include "headless/PspllrWindow.h"
#endif
#include "ext/gason/gason.h"
#include <filesystem>
#include <sstream>
#include <set>
#include <map>
#include <limits>
#include <array>
#include <cmath>
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#endif

namespace PspllrPlaytest {
namespace fs=std::filesystem;
static constexpr uint64_t FileLimit=64ull*1024*1024, TotalLimit=192ull*1024*1024;
static constexpr uint64_t FrameLimit=216000;
static const char *Policy="pspllr-playtest-diagnostics-v1";
static const char *Runtime="@RUNTIME@";
static std::string mode="off",reason,status="incomplete",exeHash,imageHash,settingsHash;
static uint64_t exeBytes=0,imageBytes=0,settingsBytes=0,rtc=0,frames=0,lastUs=0,endUs=0,endFrames=0;
static fs::path folder,resultPath;
static std::atomic<bool> configured{false},started{false},failed{false},complete{false};
static bool candidate=false;
static std::string origin="boot",recordSession;
static fs::path recordRoot,liveSettings,liveMemstick,liveNand;
static std::vector<fs::path> recordProtected;
static uint64_t beginUs=0,baselineBytes=0;
static std::string baselineHash;
static uint32_t initialButtons=0,initialAnalog=0;
static std::atomic<bool> transitioning{false},restartPending{false};
static bool expectedBaselineRead=false;
static std::atomic<int> indicator{0};
static Writer writer;
static std::ifstream checkpoints;
static uint32_t latchedButtons=0,latchedAnalog=0;
static uint64_t lastHost=0;
static std::string modsJSON,modsHash;
static uint64_t modsBytes=0,presentationBoundary=0;
static int presentationWidth=0,presentationHeight=0;
static bool presentationPrepared=false;
static bool finalCheckpointPending=false;

static std::string Quote(const std::string &s) {
 std::string out="\"";const char *hex="0123456789abcdef";
 for(unsigned char c:s) {if(c=='"'||c=='\\'){out+='\\';out+=char(c);}else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=char(c);}
 return out+'"';
}
static std::string Hash(const void *bytes,size_t size) {
 sha256_context ctx;sha256_starts(&ctx);const uint8_t *p=(const uint8_t*)bytes;
 while(size) {const uint32_t n=(uint32_t)std::min<size_t>(size,1048576);sha256_update(&ctx,p,n);p+=n;size-=n;}
 uint8_t digest[32];sha256_finish(&ctx,digest);std::string out;const char *hex="0123456789abcdef";
 for(auto c:digest){out+=hex[c>>4];out+=hex[c&15];}return out;
}
static std::string HashFile(const fs::path &p,uint64_t &bytes,uint64_t limit) {
 std::ifstream in(p,std::ios::binary);if(!in)throw std::runtime_error("cannot read diagnostic input");
 PspllrDigest::Stream ctx(PspllrDigest::Native);std::array<uint8_t,65536>b{};bytes=0;
 while(in) {in.read((char*)b.data(),b.size());auto n=in.gcount();if(n<0||uint64_t(n)>limit-bytes)throw std::runtime_error("diagnostic file limit");bytes+=n;if(n && !ctx.update(b.data(),(uint32_t)n))throw std::runtime_error("diagnostic file hash failed");}
 if(!in.eof())throw std::runtime_error("diagnostic file read failed");
 std::array<uint8_t,32> digest{};if(!ctx.finish(digest))throw std::runtime_error("diagnostic file hash finalization failed");std::string out;const char *hex="0123456789abcdef";
 for(auto c:digest){out+=hex[c>>4];out+=hex[c&15];}return out;
}
struct JSON {
 std::string text;JsonAllocator allocator;JsonValue value;
 explicit JSON(std::string data):text(std::move(data)) {
  if(text.empty()||text.size()>262144||text.find('\0')!=std::string::npos||text.find("\\u0000")!=std::string::npos)throw std::runtime_error("invalid diagnostic JSON");
  char *end=nullptr;if(jsonParse(&text[0],&end,&value,allocator)!=JSON_OK||value.getTag()!=JSON_OBJECT)throw std::runtime_error("invalid diagnostic JSON");
  while(*end==' '||*end=='\r'||*end=='\n'||*end=='\t')++end;if(*end)throw std::runtime_error("trailing diagnostic JSON");
 }
};
static JsonValue Member(const JsonValue &object,const char *key) {
 if(object.getTag()!=JSON_OBJECT)throw std::runtime_error("diagnostic object required");
 JsonValue result;unsigned found=0;
 for(auto n:object)if(!strcmp(n->key,key)){result=n->value;++found;}
 if(found!=1)throw std::runtime_error("missing/duplicate diagnostic field");return result;
}
static std::string String(const JsonValue &object,const char *key) {
 auto v=Member(object,key);if(v.getTag()!=JSON_STRING)throw std::runtime_error("diagnostic string required");return v.toString();
}
static uint64_t Number(const JsonValue &object,const char *key) {
 auto v=Member(object,key);if(v.getTag()!=JSON_NUMBER)throw std::runtime_error("diagnostic integer required");
 double x=v.toNumber();if(!std::isfinite(x)||x<0||x>9007199254740991.0||std::floor(x)!=x)throw std::runtime_error("invalid diagnostic integer");return (uint64_t)x;
}
static std::string Read(const fs::path &p,size_t bound) {
 std::ifstream in(p,std::ios::binary|std::ios::ate);if(!in||in.tellg()<0||(uint64_t)in.tellg()>bound)throw std::runtime_error("diagnostic metadata limit/read");
 std::string data((size_t)in.tellg(),'\0');in.seekg(0);if(!data.empty()&&!in.read(&data[0],data.size()))throw std::runtime_error("diagnostic metadata read");return data;
}
static void Write(const fs::path &p,const std::string &text) {
 std::ofstream out(p,std::ios::binary|std::ios::trunc);out<<text<<'\n';out.close();if(out.fail())throw std::runtime_error("diagnostic metadata write");
}
static bool Reparse(const fs::path &p) {
 if(fs::is_symlink(fs::symlink_status(p)))return true;
#ifdef _WIN32
 const DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT);
#else
 return false;
#endif
}
static void SafeParents(fs::path p) {
 while(!p.empty()){if(fs::exists(p)&&Reparse(p))throw std::runtime_error("diagnostic reparse path");auto parent=p.parent_path();if(parent==p)break;p=parent;}
}
static bool Within(const fs::path &a,const fs::path &b) {
 auto x=fs::weakly_canonical(a),y=fs::weakly_canonical(b);auto i=x.begin(),j=y.begin();
 for(;j!=y.end();++i,++j) {
  if(i==x.end())return false;
#ifdef _WIN32
  if(CompareStringOrdinal(i->c_str(),-1,j->c_str(),-1,TRUE)!=CSTR_EQUAL)return false;
#else
  if(*i!=*j)return false;
#endif
 }
 return true;
}
static void Output(const fs::path &path,const std::vector<fs::path>&inputs) {
 if(!path.is_absolute()||fs::exists(path))throw std::runtime_error("diagnostic/report output must be a new absolute file");
 SafeParents(path);
 for(auto &in:inputs)if(Within(path,in)||Within(in,path))throw std::runtime_error("diagnostic/report output overlaps a protected input namespace");
}
static void CopyTree(const fs::path &source,const fs::path &target,uint64_t &total,unsigned &count) {
 SafeParents(source);fs::create_directory(target);
 if(!fs::exists(source))return;
 if(!fs::is_directory(source))throw std::runtime_error("profile is not a directory");
 for(auto &e:fs::recursive_directory_iterator(source)) {
  if(Reparse(e.path()))throw std::runtime_error("profile contains a link/reparse point");
  const auto dst=target/e.path().lexically_relative(source);
  if(e.is_directory()){fs::create_directory(dst);continue;}
  if(!e.is_regular_file()||++count>4096)throw std::runtime_error("profile entry limit/type");
  const uint64_t size=e.file_size();if(size>FileLimit||total>FileLimit-size)throw std::runtime_error("initial profile exceeds 64 MiB");total+=size;
  fs::copy_file(e.path(),dst,fs::copy_options::none);
 }
}
static std::map<std::string,std::pair<uint64_t,std::string>> Profile(const fs::path &root,bool privateCopy) {
 SafeParents(root);if(!fs::is_directory(root))throw std::runtime_error("starting profile directory missing");
 std::map<std::string,std::pair<uint64_t,std::string>> files;uint64_t total=0;
 for(auto &e:fs::recursive_directory_iterator(root)) {
  if(Reparse(e.path()))throw std::runtime_error("starting profile has a link/reparse point");
  if(e.is_directory())continue;
  if(!e.is_regular_file()||files.size()>=4096||(privateCopy&&fs::hard_link_count(e.path())!=1))throw std::runtime_error("starting profile is not an exclusive bounded copy");
  uint64_t bytes=0;auto sha=HashFile(e.path(),bytes,FileLimit);if(total>FileLimit-bytes)throw std::runtime_error("starting profile budget");total+=bytes;
  files.emplace(e.path().lexically_relative(root).generic_u8string(),std::make_pair(bytes,sha));
 }
 return files;
}
static std::string PinJSON(const fs::path &p,const std::string &name) {
 uint64_t bytes=0;auto sha=HashFile(p,bytes,FileLimit);return "{\"path\":"+Quote(name)+",\"bytes\":"+std::to_string(bytes)+",\"sha256\":"+Quote(sha)+"}";
}
static std::string Identity() {
 return "{\"executable\":{\"sha256\":"+Quote(exeHash)+",\"bytes\":"+std::to_string(exeBytes)+"},\"image\":{\"sha256\":"+Quote(imageHash)+",\"bytes\":"+std::to_string(imageBytes)+"},\"settings\":{\"sha256\":"+Quote(settingsHash)+",\"bytes\":"+std::to_string(settingsBytes)+"},\"mods\":{\"sha256\":"+Quote(modsHash)+",\"bytes\":"+std::to_string(modsBytes)+"},\"runtime\":"+Quote(Runtime)+",\"model\":\"PSP1000\",\"cpu_policy\":\"aot-with-residual\",\"backends\":{\"cpu\":\"aot-with-residual\",\"atrac\":\"native\",\"movie\":\"native\",\"controller\":\"native\"}}";
}
static void Manifest(const std::string &state) {
 std::string files="[";bool first=true;
 if(started) {
  std::vector<fs::path> paths;
  for(auto &e:fs::recursive_directory_iterator(folder))if(e.is_regular_file()&&e.path()!=folder/"manifest.json"&&e.path()!=resultPath)paths.push_back(e.path());
  const auto profile=recomp::diagnostics::OpaqueProfile::psp();
  recomp::diagnostics::ArtifactBudget budget(profile.file_bytes,profile.session_bytes);
  if(paths.size()>4096)throw std::runtime_error("recording file count bound");
  for(auto &p:paths)if(!budget.charge(fs::file_size(p)))throw std::runtime_error("recording total/file bound");
  std::sort(paths.begin(),paths.end());
  for(auto &p:paths){if(!first)files+=',';first=false;files+=PinJSON(p,p.lexically_relative(folder).generic_u8string());}
 }
 files+=']';
 const std::string baseline=origin=="state" ? ",\"baseline\":{\"path\":\"baseline.ppst\",\"bytes\":"+std::to_string(baselineBytes)+",\"sha256\":"+Quote(baselineHash)+",\"guest_us\":"+std::to_string(beginUs)+",\"buttons\":"+std::to_string(initialButtons)+",\"analog\":"+std::to_string(initialAnalog)+"}" : "";
 Write(folder/"manifest.json","{\"schema\":\"pspllr.playtest-diagnostic.v1\",\"policy\":"+Quote(Policy)+",\"status\":"+Quote(state)+",\"reason\":"+Quote(reason)+",\"origin\":"+Quote(origin)+baseline+",\"event_format\":\"PPREPLAY-2\",\"identity\":"+Identity()+",\"rtc_origin\":"+std::to_string(rtc)+",\"frame_end\":"+std::to_string(frames)+",\"guest_us_end\":"+std::to_string(lastUs)+",\"checkpoint\":{\"kind\":\"sampled-ram-v1\",\"bytes_per_frame\":16384,\"full_machine\":false},\"files\":"+files+"}");
}
static void Result() {
 if(resultPath.empty())return;
 Write(resultPath,"{\"schema\":\"pspllr.playtest-result.v1\",\"policy\":"+Quote(Policy)+",\"status\":"+Quote(status)+",\"reason\":"+Quote(reason)+",\"origin\":"+Quote(origin)+",\"candidate\":"+(candidate?"true":"false")+",\"actual_executable\":{\"sha256\":"+Quote(exeHash)+",\"bytes\":"+std::to_string(exeBytes)+"},\"actual_runtime\":"+Quote(Runtime)+",\"frames\":"+std::to_string(frames)+",\"guest_us\":"+std::to_string(lastUs)+",\"checkpoint_scope\":\"sampled RAM and CPU registers; not full-machine equivalence\",\"io_scope\":\"recorded external filesystem and CMD14 entropy responses; request/order/write-content checks, not independent live host-filesystem agreement\"}");
}
bool Active(){return configured&&mode!="off"&&!failed&&!complete&&!transitioning;}
bool Replaying(){return configured&&mode=="replay";}
const char *Indicator(){switch(indicator.load()){case 1:return "REC";case 2:return "ERROR";case 3:return "REPLAY";default:return "";}}
void Error(const char *why) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(!configured||failed||complete)return;
 failed=true;reason=why;status=mode=="replay"?"diverged":"incomplete";indicator=2;
 fprintf(stderr,"PSPLLR DIAGNOSTICS ERROR: %s (sequence %llu)\n",why,(unsigned long long)frames);fflush(stderr);
 ReplayAbort();if(mode=="replay")Core_Stop();
}
void Discontinuity(){Error("state load/rewind baseline unsupported; recording is incomplete");}
static void Admit(const fs::path &source) {
 JSON manifest(Read(source/"manifest.json",262144));auto &m=manifest.value;
 if(String(m,"schema")!="pspllr.playtest-diagnostic.v1"||String(m,"policy")!=Policy||String(m,"status")!="complete"||String(m,"event_format")!="PPREPLAY-2")throw std::runtime_error("incompatible/incomplete replay manifest");
 origin=String(m,"origin");if(origin!="boot"&&origin!="state")throw std::runtime_error("unsupported replay origin");
 if(origin=="state") {
  if(candidate)throw std::runtime_error("candidate replay is boot-only; state requires exact build");
  auto b=Member(m,"baseline");if(String(b,"path")!="baseline.ppst")throw std::runtime_error("invalid state baseline path");
  baselineBytes=Number(b,"bytes");baselineHash=String(b,"sha256");beginUs=Number(b,"guest_us");
  auto buttons=Number(b,"buttons"),analog=Number(b,"analog");
  if(!baselineBytes||baselineBytes>FileLimit||buttons>UINT32_MAX||analog>UINT32_MAX)throw std::runtime_error("invalid state baseline bounds/input");
  initialButtons=(uint32_t)buttons;initialAnalog=(uint32_t)analog;
 }
 auto id=Member(m,"identity"),ex=Member(id,"executable"),im=Member(id,"image"),settings=Member(id,"settings"),mods=Member(id,"mods"),back=Member(id,"backends");
 if(String(mods,"sha256")!=modsHash||Number(mods,"bytes")!=modsBytes)throw std::runtime_error("replay effective mod selection identity mismatch");
 if((!candidate&&(String(ex,"sha256")!=exeHash||Number(ex,"bytes")!=exeBytes||String(id,"runtime")!=Runtime))||String(im,"sha256")!=imageHash||Number(im,"bytes")!=imageBytes||String(settings,"sha256")!=settingsHash||Number(settings,"bytes")!=settingsBytes||String(id,"model")!="PSP1000"||String(id,"cpu_policy")!="aot-with-residual"||String(back,"cpu")!="aot-with-residual"||String(back,"atrac")!="native"||String(back,"movie")!="native"||String(back,"controller")!="native")throw std::runtime_error("replay build/image/profile identity mismatch");
 auto ck=Member(m,"checkpoint");if(String(ck,"kind")!="sampled-ram-v1"||Number(ck,"bytes_per_frame")!=16384||Member(ck,"full_machine").getTag()!=JSON_FALSE)throw std::runtime_error("replay checkpoint format mismatch");
 rtc=Number(m,"rtc_origin");endFrames=Number(m,"frame_end");endUs=Number(m,"guest_us_end");
 if(rtc>INT32_MAX||!endFrames||endFrames>FrameLimit||!endUs)throw std::runtime_error("replay bounds invalid");
 auto files=Member(m,"files");if(files.getTag()!=JSON_ARRAY)throw std::runtime_error("replay file list required");
 uint64_t total=0;std::set<std::string> names;
 for(auto n:files) {
  auto row=n->value;const auto name=String(row,"path");const auto path=fs::u8path(name);
  if(name.empty()||name.find('\\')!=std::string::npos||path.is_absolute()||path.has_root_name()||name.find(':')!=std::string::npos)throw std::runtime_error("unsafe replay relative path");
  for(auto &part:path)if(part==".."||part==".")throw std::runtime_error("unsafe replay path component");
  if(!names.insert(name).second||names.size()>4096)throw std::runtime_error("duplicate/too many replay files");
  const fs::path q=source/path;SafeParents(q);if(!fs::is_regular_file(q))throw std::runtime_error("replay file missing");
  uint64_t bytes=0;const auto sha=HashFile(q,bytes,FileLimit);
  if(bytes!=Number(row,"bytes")||sha!=String(row,"sha256")||total>TotalLimit-bytes)throw std::runtime_error("replay file integrity/budget mismatch");total+=bytes;
  if(name=="initial/settings.ini"&&(sha!=settingsHash||bytes!=settingsBytes))throw std::runtime_error("initial settings identity mismatch");
  if(name=="initial/mod-selection.json"&&(sha!=modsHash||bytes!=modsBytes))throw std::runtime_error("initial mod selection identity mismatch");
  if(name=="baseline.ppst"&&(origin!="state"||sha!=baselineHash||bytes!=baselineBytes))throw std::runtime_error("state baseline identity mismatch");
 }
 for(auto name:{"events.pprec","checkpoints.jsonl","record-session.json","initial/settings.ini","initial/mod-selection.json"})if(!names.count(name))throw std::runtime_error("missing replay core file pin");
 if(origin=="state"&&(!names.count("baseline.ppst")||endUs<=beginUs))throw std::runtime_error("missing/nonadvancing state baseline");
 std::set<std::string> found;
 for(auto &e:fs::recursive_directory_iterator(source)) {
  if(Reparse(e.path()))throw std::runtime_error("replay contains a link/reparse point");
  if(e.is_regular_file()) {
   const auto name=e.path().lexically_relative(source).generic_u8string();
   if(name!="manifest.json")found.insert(name);
   if(found.size()>4096)throw std::runtime_error("replay file count bound");
  }else if(!e.is_directory())throw std::runtime_error("unsupported replay file type");
 }
 if(found!=names)throw std::runtime_error("replay inventory differs from integrity pins");
 if(!fs::is_directory(source/"initial/memstick")||!fs::is_directory(source/"initial/nand"))throw std::runtime_error("initial profile directories missing");
}
bool Configure(const std::string &session,const std::string &executable,const std::string &image,const std::string &settings,const std::string &memstick,const std::string &nand,const std::string &selected,const std::string &record,const std::string &replay,const std::string &result,bool allowCandidate,const std::string &cpuReport,const std::string &entryReport,const std::string &sessionFile) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 mode=PspllrMods::DiagnosticMode(selected);candidate=allowCandidate;
 if(mode=="off")return !candidate;
 configured=true;reason.clear();bool unsafe=true;
 try {
  if(mode!="record"&&mode!="replay")throw std::runtime_error("invalid diagnostic mode");
  if(!fs::u8path(settings).is_absolute()||!fs::u8path(memstick).is_absolute()||!fs::u8path(nand).is_absolute())throw std::runtime_error("diagnostics require absolute initial profile paths");
  std::vector<fs::path> protectedInputs={fs::u8path(image),fs::u8path(settings),fs::u8path(sessionFile),fs::u8path(memstick),fs::u8path(nand)};
  if(!PspllrMods::GetConfigPath().empty())protectedInputs.push_back(fs::u8path(PspllrMods::GetConfigPath()));
  if(mode=="replay") {
   const auto input=fs::u8path(replay);if(!input.is_absolute())throw std::runtime_error("replay folder must be absolute");SafeParents(input);
   protectedInputs.push_back(input);
   JSON old(Read(input/"record-session.json",65536));
   protectedInputs.push_back(fs::u8path(String(old.value,"memstick")));protectedInputs.push_back(fs::u8path(String(old.value,"nand")));
   if(!record.empty())throw std::runtime_error("replay cannot specify a recording destination");
  }else if(!replay.empty())throw std::runtime_error("recording cannot specify a replay input");
  const auto cpu=fs::u8path(cpuReport),entry=fs::u8path(entryReport);
  Output(cpu,protectedInputs);protectedInputs.push_back(cpu);Output(entry,protectedInputs);protectedInputs.push_back(entry);
  fs::path proposedResult;
  if(!result.empty()){proposedResult=fs::u8path(result);Output(proposedResult,protectedInputs);}
  unsafe=false;
  exeHash=HashFile(fs::u8path(executable),exeBytes,256ull*1024*1024);imageHash=HashFile(fs::u8path(image),imageBytes,8ull*1024*1024*1024);settingsHash=HashFile(fs::u8path(settings),settingsBytes,65536);
  modsJSON=PspllrMods::GetConfigJSON();const auto capturedMods=modsJSON+'\n';modsBytes=capturedMods.size();modsHash=Hash(capturedMods.data(),capturedMods.size());
  // Publish a writable result path only after every protected-input check.
  resultPath=proposedResult;
  if(mode=="replay") {
   folder=fs::u8path(replay);if(!folder.is_absolute())throw std::runtime_error("replay folder must be absolute");SafeParents(folder);Admit(folder);
   JSON recorded(Read(folder/"record-session.json",65536));
   const auto ms=fs::u8path(memstick),nd=fs::u8path(nand);
   for(auto &path:{ms,nd})if(!path.is_absolute()||Within(path,folder)||Within(folder,path))throw std::runtime_error("replay profile overlaps immutable recording");
   if(Within(ms,nd)||Within(nd,ms))throw std::runtime_error("replay profiles overlap");
   for(auto &old:{fs::u8path(String(recorded.value,"memstick")),fs::u8path(String(recorded.value,"nand"))})
    for(auto &path:{ms,nd})if(Within(path,old)||Within(old,path))throw std::runtime_error("replay cannot reuse original live profile");
   if(Profile(ms,true)!=Profile(folder/"initial/memstick",false)||Profile(nd,true)!=Profile(folder/"initial/nand",false))throw std::runtime_error("actual starting profile differs from pinned initial copy");
   indicator=3;return true;
  }
  if(candidate)throw std::runtime_error("candidate is replay-only");
  recordSession=session;liveSettings=fs::u8path(settings);liveMemstick=fs::u8path(memstick);liveNand=fs::u8path(nand);recordProtected=protectedInputs;
  fs::path root=record.empty()?fs::absolute(fs::u8path(executable)).parent_path()/"diagnostics":fs::u8path(record);
  if(!root.is_absolute()||Within(root,fs::u8path(memstick))||Within(root,fs::u8path(nand)))throw std::runtime_error("diagnostic root overlaps live profile");SafeParents(root);
  for(auto &in:protectedInputs)if(!fs::is_directory(in)&&Within(root,in))throw std::runtime_error("recording destination overlaps an input/report file");
  if(!proposedResult.empty()&&Within(root,proposedResult))throw std::runtime_error("recording destination overlaps result file");
  recordRoot=root;
  fs::create_directories(root);auto stamp=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  const auto fresh=root/("session-"+std::to_string(stamp));
  for(auto &in:protectedInputs)if(Within(in,fresh)||Within(fresh,in))throw std::runtime_error("new recording namespace overlaps an input/report");
  if(!proposedResult.empty()&&(Within(proposedResult,fresh)||Within(fresh,proposedResult)))throw std::runtime_error("new recording namespace overlaps result");
  if(!fs::create_directory(fresh))throw std::runtime_error("diagnostic session already exists");folder=fresh;
  fs::create_directory(folder/"initial");fs::copy_file(fs::u8path(settings),folder/"initial/settings.ini");Write(folder/"record-session.json",session);
  Write(folder/"initial/mod-selection.json",modsJSON);
  uint64_t total=0;unsigned count=0;CopyTree(fs::u8path(memstick),folder/"initial/memstick",total,count);CopyTree(fs::u8path(nand),folder/"initial/nand",total,count);
  Manifest("recording");indicator=1;fprintf(stderr,"PSPLLR diagnostics: recording %s\n",folder.u8string().c_str());return true;
 }catch(const std::exception &e){reason=e.what();failed=true;indicator=2;status="error";fprintf(stderr,"PSPLLR DIAGNOSTICS ERROR: %s\n",e.what());try{Result();}catch(...){}return mode=="record"&&!unsafe;}
}
// At most the just-consumed next host drawable may follow the last CPU
// checkpoint. Input, IO, entropy, or multiple host-boundary tails stay invalid.
static bool FlushRecordTail() {
 bool finalDrawable=false;
#if @WINDOW@
 if(started&&frames&&presentationBoundary)finalDrawable=ReplayFinalDrawable(presentationBoundary-1,lastUs,true);
#endif
 std::vector<uint8_t> tail;ReplayFlushBlob(&tail);
 if(tail.empty())return true;
 if(!finalDrawable)return false;
 if(!writer.Push(std::move(tail),Checkpoint{},false))throw std::runtime_error("final drawable writer failed/full");
 return true;
}
bool BeginStateRead() {
 if(!configured||mode=="off")return true;
 if(mode=="replay") {
  if(expectedBaselineRead)return true;
  Error("unexpected state load during replay");return false;
 }
 if(failed||complete||transitioning)return true;
 // CPU-thread boundary BEFORE SaveStart waits. Worker owns only host byte copies.
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 transitioning=true;restartPending=false;
 try {
  const bool cleanTail=FlushRecordTail();ReplayAbort();
  writer.Close();
  if(!writer.Good())throw std::runtime_error("state-boundary writer failure");
  reason=cleanTail?"segment ended before a state-read attempt":"state read interrupted uncheckpointed events; prefix incomplete";
  Manifest(started&&frames&&cleanTail?"complete":"incomplete");
  // The committed prefix has its own immutable ownership now. Finish/error in a
  // failed or not-yet-started successor must never rewrite its manifest/pins.
  folder.clear();
  started=false;
 }catch(const std::exception &e){Error(e.what());}
 return true; // Diagnostics must not block live game state loads.
}
void EndStateRead(bool success) {
 if(expectedBaselineRead||!configured||mode!="record"||!transitioning||failed)return;
 if(!success){Error("state restore failed; no new baseline segment");return;}
 // Capture at the next main CPU-loop boundary, after all restore completion work.
 restartPending=true;
}
static void CaptureStateSegment() {
 // No replayMutex here: SaveStart waits for native IO/audio workers which may use Replay.
 SaveState::SaveStart state;state.countsAsSave=false;
 uint8_t *at=nullptr;PointerWrap measured(&at,PointerWrap::MODE_MEASURE);state.DoState(measured);
 const size_t bytes=measured.Offset();
 if(measured.error!=PointerWrap::ERROR_NONE||!bytes||bytes>FileLimit)throw std::runtime_error("restored baseline measurement failed/exceeds 64 MiB");
 std::vector<uint8_t> baseline(bytes);at=baseline.data();size_t capacity=baseline.size();
 if(CChunkFileReader::MeasureAndSavePtr(state,&at,&capacity)!=CChunkFileReader::ERROR_NONE||capacity!=bytes)throw std::runtime_error("restored baseline snapshot failed/changed size");
 uint8_t analog[2][2]{};__CtrlDiagnosticInput(initialButtons,analog,false);memcpy(&initialAnalog,analog,4);
 beginUs=CoreTiming::GetGlobalTimeUs();rtc=RtcBaseTime();baselineBytes=bytes;baselineHash=Hash(baseline.data(),baseline.size());
 SafeParents(recordRoot);
 const auto stamp=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
 const auto fresh=recordRoot/("session-"+std::to_string(stamp));
 for(auto &in:recordProtected)if(Within(in,fresh)||Within(fresh,in))throw std::runtime_error("state segment overlaps a protected namespace");
 if(!resultPath.empty()&&(Within(resultPath,fresh)||Within(fresh,resultPath)))throw std::runtime_error("state segment overlaps result");
 if(!fs::create_directory(fresh))throw std::runtime_error("state segment already exists");
 folder=fresh;origin="state";frames=0;lastUs=beginUs;reason.clear();status="incomplete";
 presentationBoundary=0;presentationWidth=presentationHeight=0;presentationPrepared=false;
 finalCheckpointPending=false;
 SafeParents(liveSettings);const auto settings=Read(liveSettings,65536);
 settingsBytes=settings.size();settingsHash=Hash(settings.data(),settings.size());
 fs::create_directory(folder/"initial");
 std::ofstream ini(folder/"initial/settings.ini",std::ios::binary);ini.write(settings.data(),settings.size());ini.close();if(ini.fail())throw std::runtime_error("state settings copy failed");
 Write(folder/"record-session.json",recordSession);
 Write(folder/"initial/mod-selection.json",modsJSON);
 uint64_t total=0;unsigned count=0;CopyTree(liveMemstick,folder/"initial/memstick",total,count);CopyTree(liveNand,folder/"initial/nand",total,count);
 std::ofstream out(folder/"baseline.ppst",std::ios::binary);out.write((const char*)baseline.data(),baseline.size());out.close();if(out.fail())throw std::runtime_error("state baseline write failed");
 latchedButtons=initialButtons;latchedAnalog=initialAnalog;
 transitioning=false;restartPending=false;indicator=1;
 Manifest("recording");fprintf(stderr,"PSPLLR diagnostics: new state segment %s\n",folder.u8string().c_str());
}
void Start() {
 if(transitioning&&restartPending&&!failed&&mode=="record") {
  try{CaptureStateSegment();}catch(const std::exception&e){Error(e.what());}
 }
 if(!Active()||started)return;
 try {
  if(g_Config.iPSPModel!=0)throw std::runtime_error("diagnostic requires PSP1000");
  int32_t restoredMicro=0;
  if(mode=="replay"&&origin=="state") {
   if(CoreTiming::GetGlobalTimeUs()!=0)throw std::runtime_error("state replay requires a fresh guest");
   auto raw=Read(folder/"baseline.ppst",FileLimit);
   if(raw.size()!=baselineBytes||Hash(raw.data(),raw.size())!=baselineHash)throw std::runtime_error("state baseline changed before restore");
   std::vector<uint8_t> baseline(raw.begin(),raw.end());std::string failure;
   expectedBaselineRead=true;
   const auto loaded=SaveState::LoadFromRam(baseline,&failure);
   expectedBaselineRead=false;
   if(loaded!=CChunkFileReader::ERROR_NONE||CoreTiming::GetGlobalTimeUs()!=beginUs||(uint64_t)RtcBaseTime(&restoredMicro)!=rtc)throw std::runtime_error("state baseline restore/time failed");
   uint8_t analog[2][2]{};memcpy(analog,&initialAnalog,4);uint32_t buttons=initialButtons;
   __CtrlDiagnosticInput(buttons,analog,true);__CtrlDiagnosticInput(latchedButtons,analog,false);memcpy(&latchedAnalog,analog,4);
   if(latchedButtons!=initialButtons||latchedAnalog!=initialAnalog)throw std::runtime_error("state baseline held input restore failed");
  }else if(origin=="boot"&&CoreTiming::GetGlobalTimeUs()!=0)throw std::runtime_error("diagnostic boot origin requires guest time zero");
  std::lock_guard<std::recursive_mutex> lock(replayMutex);
  if(mode=="replay") {
   if(!ReplayExecuteFile(Path((folder/"events.pprec").u8string())))throw std::runtime_error("invalid replay event stream");
   if(origin=="state")RtcSetBaseTime((int32_t)rtc,restoredMicro);
   if((uint64_t)RtcBaseTime()!=rtc)throw std::runtime_error("RTC origin mismatch");
   checkpoints.open(folder/"checkpoints.jsonl",std::ios::binary);if(!checkpoints)throw std::runtime_error("checkpoint open failed");
  }else {
   rtc=RtcBaseTime();ReplayBeginSave();ReplayFileHeader header;memcpy(header.magic,REPLAY_MAGIC,8);header.rtcBaseSeconds=rtc;
   std::vector<uint8_t> bytes(sizeof(header));memcpy(bytes.data(),&header,sizeof(header));if(!writer.Open(folder,bytes))throw std::runtime_error("diagnostic writer open failed");
  }
  started=true;lastHost=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#if @WINDOW@
  if(mode=="record"&&origin=="state") {
   // A state segment begins between host frames. Carry the actually consumed
   // drawable as its initial boundary, before any resumed guest instruction.
   const auto view=PspllrMods::FrameView();
   if(!view.valid||!ReplayRecordDrawable(0,view.width,view.height,CoreTiming::GetGlobalTimeUs()))throw std::runtime_error("state initial drawable capture failed");
   presentationWidth=view.width;presentationHeight=view.height;presentationBoundary=1;
  }
#endif
 }catch(const std::exception&e){expectedBaselineRead=false;Error(e.what());}
}
bool PreparePresentation() {
#if @WINDOW@
 // First invocation is after PSP_Init/BOOT_DONE and before BeginHostFrame.
 // Start remains idempotent in the existing CPU loop and after state restores.
 Start();
 if(!Active())return !Replaying()||complete;
 int width=0,height=0;int next=0;
 {
  std::lock_guard<std::recursive_mutex> lock(replayMutex);
  if(presentationPrepared||presentationBoundary>=ReplayMaxItems){Error("drawable boundary order/limit");return false;}
  presentationPrepared=true;
  if(mode!="replay")return true;
  next=ReplayNextDrawable(presentationBoundary,CoreTiming::GetGlobalTimeUs(),width,height,false);
  if(next<0||(finalCheckpointPending&&next!=1)){Error("drawable event order/time divergence");return false;}
 }
 if(next==1) {
  // Use the same real window-thread resize route as ordinary owned requests.
  // Commit validates GetClientRect's consumed extent, never these requested bits.
  if(PspllrMods::Get().resizable) {
   if(!PspllrWindow::RequestResize(width,height)||!PspllrWindow::Events()){Error("recorded drawable could not resize actual client");return false;}
  }
 }
#endif
 return true;
}
static void CompleteReplay() {
 complete=true;status="verified";reason="all declared sampled checkpoints and captured events matched";indicator=0;Core_Stop();
}
bool CommitPresentation(int width,int height) {
#if @WINDOW@
 if(!Active())return !Replaying()||complete;
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(!presentationPrepared||width<=0||height<=0||width>8192||height>8192){Error("invalid/unprepared consumed drawable");return false;}
 const uint64_t us=CoreTiming::GetGlobalTimeUs();
 if(mode=="replay") {
  int expectedWidth=presentationWidth,expectedHeight=presentationHeight;
  const int next=ReplayNextDrawable(presentationBoundary,us,expectedWidth,expectedHeight,false);
  if(next<0||width!=expectedWidth||height!=expectedHeight){Error("consumed drawable divergence");return false;}
  if(next==1&&ReplayNextDrawable(presentationBoundary,us,expectedWidth,expectedHeight,true)!=1){Error("drawable event cursor divergence");return false;}
 }else if(width!=presentationWidth||height!=presentationHeight) {
  if(!ReplayRecordDrawable(presentationBoundary,width,height,us)){Error("drawable capture failed");return false;}
 }
 presentationWidth=width;presentationHeight=height;++presentationBoundary;presentationPrepared=false;
 if(finalCheckpointPending) {
  if(!ReplayDiagnosticConsumed()){Error("replay trailing checkpoint/event mismatch");return false;}
  finalCheckpointPending=false;CompleteReplay();
 }
#endif
 return true;
}
void Ctrl(uint32_t buttons,const uint8_t analog[2][2],uint64_t) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(!Active())return;latchedButtons=buttons;memcpy(&latchedAnalog,analog,4);
}
static uint32_t Digest(const void *data,size_t size) {uint32_t h=2166136261u;auto p=(const uint8_t*)data;while(size--)h=(h^*p++)*16777619u;return h;}
void Frame() {
 if(!Active())return;
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 try {
  if(!started)throw std::runtime_error("diagnostic frame before boot start");
  if(finalCheckpointPending)throw std::runtime_error("CPU checkpoint advanced before final drawable consumption");
  const uint64_t us=CoreTiming::GetGlobalTimeUs();if((frames&&us<=lastUs)||(origin=="state"&&us<=beginUs)||frames>=FrameLimit)throw std::runtime_error("guest time discontinuity/frame limit");
  const uint32_t blocks=Memory::g_MemorySize/16384;if(!blocks)throw std::runtime_error("invalid RAM domain");
  const uint32_t addr=0x08000000u+uint32_t(frames%blocks)*16384;if(!Memory::IsValidRange(addr,16384))throw std::runtime_error("invalid sampled RAM span");
  Checkpoint c;c.seq=frames;c.us=us;c.buttons=latchedButtons;c.analog=latchedAnalog;c.ram=Digest(Memory::GetPointerUnchecked(addr),16384);
  c.regs=Digest(currentMIPS->r,sizeof(currentMIPS->r));c.regs^=currentMIPS->pc;
  const uint64_t now=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();c.host_us=now-lastHost;lastHost=now;
  if(mode=="replay") {
   char line[513]{};if(!checkpoints.getline(line,sizeof(line)))throw std::runtime_error("missing/oversize checkpoint");
   JSON json(line);auto &v=json.value;
   if(Number(v,"seq")!=c.seq||Number(v,"guest_us")!=c.us||Number(v,"buttons")!=c.buttons||Number(v,"analog")!=c.analog||Number(v,"ram")!=c.ram||Number(v,"regs")!=c.regs)throw std::runtime_error("first sampled input/state divergence");
  }else {
   std::vector<uint8_t> data;ReplayFlushBlob(&data);if(!writer.Push(std::move(data),c,true))throw std::runtime_error("bounded writer failed/full; capture stopped");
  }
  ++frames;lastUs=us;
  if(mode=="replay"&&frames==endFrames) {
   if(us!=endUs||checkpoints.peek()!=EOF)throw std::runtime_error("replay trailing checkpoint/event mismatch");
   if(ReplayDiagnosticConsumed())CompleteReplay();
   else {
#if @WINDOW@
    if(!ReplayDiagnosticConsumed(true)||!ReplayFinalDrawable(presentationBoundary,us,false))throw std::runtime_error("replay trailing checkpoint/event mismatch");
    finalCheckpointPending=true; // Only the precise next host commit may finish.
#else
    throw std::runtime_error("replay trailing checkpoint/event mismatch");
#endif
   }
  }
 }catch(const std::exception&e){Error(e.what());}
}
int Finish(int hostResult) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(!configured||mode=="off")return hostResult;
 try {
  if(mode=="record") {
   if(started&&!failed&&!FlushRecordTail())Error("events remain after the last complete VBlank; capture incomplete");
   writer.Close();if(!writer.Good())Error("background writer I/O failed");
   if(!started||!frames||hostResult)Error("recording did not complete a healthy boot session");
   if(!failed){complete=true;status="verified";reason="recorded complete sampled checkpoints";}
   if(!folder.empty())Manifest(failed?"incomplete":"complete");
  }else if(hostResult){complete=false;failed=true;status="error";reason="host exited unsuccessfully during replay";}
  else if(!complete&&!failed){failed=true;status="incomplete";reason="replay ended before all checkpoints";}
  Result();ReplayAbort();return mode=="replay"&&(failed||!complete)?1:hostResult;
 }catch(const std::exception&e){fprintf(stderr,"PSPLLR DIAGNOSTICS ERROR: finalization: %s\n",e.what());return mode=="replay"?1:hostResult;}
}
}
