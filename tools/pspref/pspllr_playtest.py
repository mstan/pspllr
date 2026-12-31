# SPDX-License-Identifier: GPL-3.0-only
"""PPSSPP diagnostic adoption, including private exact-build state segments."""
from pathlib import Path
import hashlib
import json
import os
import shutil
import subprocess
from collections.abc import Mapping
from xmb_live_overlay import replace_once

POLICY = 'pspllr-playtest-diagnostics-v1'
SOURCE_IDENTITY_SEED = True
TEMPLATES = ('PspllrPlaytest.h', 'PspllrPlaytestWriter.h', 'PspllrPlaytest.inl', 'PspllrDigest.h', 'NOTICE.txt')


def _function(text, signature, body):
    start = text.index(signature)
    at = text.index('{', start)
    depth = 1
    end = at + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[:start] + signature + ' {\n' + body + '\n}' + text[end:]


HELPERS = r'''
static constexpr size_t ReplayMaxBytes=64*1024*1024, ReplayMaxItems=262144, ReplayMaxSide=8*1024*1024;
static size_t replayBufferedBytes=0;
static int replayExecutingVersion=0;
static size_t replayEntropyPos=0;
static size_t replayDrawablePos=0;
static std::recursive_mutex replayMutex;
static bool ReplayDiagnosticRoom(size_t bytes) {
 if(bytes>ReplayMaxSide || replayBufferedBytes>ReplayMaxSide-bytes || replayItems.size()>=8192) {
  PspllrPlaytest::Error("replay event buffer limit exceeded; capture incomplete");
  ReplayAbort();return false;
 }
 return true;
}
static void ReplayDiagnosticAdd(ReplayItem item) {
 if(replayState!=ReplayState::SAVE)return;
 const size_t bytes=sizeof(ReplayItemHeader)+item.data.size();
 if(!ReplayDiagnosticRoom(bytes))return;
 try {replayItems.push_back(std::move(item));replayBufferedBytes+=bytes;}
 catch(...) {PspllrPlaytest::Error("replay event allocation failed");ReplayAbort();}
}
static bool ReplayDiagnosticResize(ReplayItem &item,size_t bytes) {
 if(!ReplayDiagnosticRoom(sizeof(ReplayItemHeader)+bytes))return false;
 try {item.data.resize(bytes);return true;}
 catch(...) {PspllrPlaytest::Error("replay side-data allocation failed");ReplayAbort();return false;}
}
static bool ReplayDiagnosticConsumed(bool allowFinalDrawable=false) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 for(size_t i=replayCtrlPos;i<replayItems.size();++i)
  if(replayItems[i].info.action==ReplayAction::BUTTONS || replayItems[i].info.action==ReplayAction::ANALOG)return false;
 for(size_t i=replayDiskPos;i<replayItems.size();++i)
  if((int)replayItems[i].info.action&(int)ReplayAction::MASK_FILE)return false;
 for(size_t i=replayEntropyPos;i<replayItems.size();++i)
  if(replayItems[i].info.action==ReplayAction::CHNNLSV_CMD14)return false;
 if(!allowFinalDrawable)for(size_t i=replayDrawablePos;i<replayItems.size();++i)
  if(replayItems[i].info.action==ReplayAction::DRAWABLE)return false;
 return !diskFailed;
}
'''

PARSE = r'''
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 ReplayAbort();
 if(version<REPLAY_VERSION_MIN||version>REPLAY_VERSION_CURRENT||data.empty()||data.size()>ReplayMaxBytes)return false;
 std::vector<ReplayItem> parsed;
 uint64_t lastDrawable=0,lastDrawableTime=0;bool haveDrawable=false;
 for(size_t i=0;i<data.size();) {
  if(data.size()-i<sizeof(ReplayItemHeader)||parsed.size()>=ReplayMaxItems)return false;
  ReplayItemHeader info(ReplayAction::BUTTONS,0);memcpy(&info,data.data()+i,sizeof(info));i+=sizeof(info);
  switch(info.action) {
  case ReplayAction::BUTTONS:case ReplayAction::ANALOG:case ReplayAction::FILE_RENAME:
  case ReplayAction::FILE_REMOVE:case ReplayAction::FILE_READ:case ReplayAction::FILE_OPEN:
  case ReplayAction::FILE_SEEK:case ReplayAction::FILE_INFO:case ReplayAction::FILE_LISTING:
  case ReplayAction::MKDIR:case ReplayAction::RMDIR:case ReplayAction::FREESPACE:break;
  case ReplayAction::FILE_WRITE:case ReplayAction::FILE_READ_REQUEST:case ReplayAction::CHNNLSV_CMD14:case ReplayAction::DRAWABLE:if(version<2)return false;break;
  default:return false;
  }
  ReplayItem item(info);
  if((int)info.action&(int)ReplayAction::MASK_SIDEDATA) {
   const size_t n=info.size;if(n>ReplayMaxSide||n>data.size()-i)return false;
   if(info.action==ReplayAction::FILE_INFO&&n!=sizeof(ReplayFileInfo))return false;
   if(info.action==ReplayAction::FILE_LISTING&&n%sizeof(ReplayFileInfo))return false;
   if(info.action==ReplayAction::FILE_WRITE&&n!=49)return false;
   if(info.action==ReplayAction::CHNNLSV_CMD14&&n!=8&&n!=28)return false;
   if(info.action==ReplayAction::DRAWABLE&&n!=16)return false;
   item.data.assign(data.begin()+i,data.begin()+i+n);i+=n;
   if(info.action==ReplayAction::DRAWABLE) {
    u64_le seq;u32_le w,h;memcpy(&seq,item.data.data(),8);memcpy(&w,item.data.data()+8,4);memcpy(&h,item.data.data()+12,4);
    if(seq>=ReplayMaxItems||!w||w>8192||!h||h>8192||(!haveDrawable&&seq!=0)||(haveDrawable&&(seq<=lastDrawable||info.timestamp<lastDrawableTime)))return false;
    lastDrawable=seq;lastDrawableTime=info.timestamp;haveDrawable=true;
   }
   if(info.action==ReplayAction::FILE_WRITE&&item.data[16]>1)return false;
   if(info.action==ReplayAction::CHNNLSV_CMD14) {
    u32_le requested; s32_le result;memcpy(&requested,item.data.data(),4);memcpy(&result,item.data.data()+4,4);
    if(requested!=20 || (result==0 ? n!=28 : n!=8))return false;
   }
   if(info.action==ReplayAction::FILE_INFO||info.action==ReplayAction::FILE_LISTING)
    for(size_t off=0;off<n;off+=sizeof(ReplayFileInfo))
     if(!memchr(item.data.data()+off,0,REPLAY_MAX_FILENAME))return false;
  }
  parsed.push_back(std::move(item));
 }
 replayItems=std::move(parsed);replayExecutingVersion=version;replayState=ReplayState::EXECUTE;return true;
'''

WRITE = r'''
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(replayState==ReplayState::IDLE)return writeSize;
 if(inGameDir)replaySawGameDirWrite=true;
 if(dataSize>ReplayMaxSide||(!data&&dataSize)) {PspllrPlaytest::Error("write event exceeds diagnostic bound");return writeSize;}
 uint8_t value[49]{};u64_le requested=dataSize,returned=writeSize;
 memcpy(value,&requested,8);memcpy(value+8,&returned,8);value[16]=diskFull&&*diskFull?1:0;
 sha256_context ctx;sha256_starts(&ctx);if(dataSize)sha256_update(&ctx,(const uint8_t*)data,(uint32_t)dataSize);sha256_finish(&ctx,value+17);
 if(replayState==ReplayState::SAVE) {
  if(!ReplayDiagnosticRoom(sizeof(ReplayItemHeader)+sizeof(value)))return writeSize;
  ReplayItem item(ReplayItemHeader(ReplayAction::FILE_WRITE,t,(uint32_t)sizeof(value)));
  if(!ReplayDiagnosticResize(item,sizeof(value)))return writeSize;
  memcpy(item.data.data(),value,sizeof(value));ReplayDiagnosticAdd(std::move(item));
  return writeSize; // Preserve the REAL write result and diskFull during capture.
 }
 if(replayExecutingVersion<2)return writeSize;
 const auto *item=ReplayNextDisk(ReplayAction::FILE_WRITE,t);
 if(!item||item->data.size()!=sizeof(value)||memcmp(item->data.data(),value,8)||memcmp(item->data.data()+17,value+17,32)) {
  PspllrPlaytest::Error("write request/content divergence");return writeSize;
 }
 u64_le recorded;memcpy(&recorded,item->data.data()+8,8);
 if(diskFull)*diskFull=item->data[16]!=0;
 return recorded;
'''

READ = r'''
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(inGameDir&&!replaySawGameDirWrite)return readSize;
 if(replayState==ReplayState::IDLE)return readSize;
 if(replayState==ReplayState::SAVE) {
  if(readSize>dataSize||(!data&&readSize)) {PspllrPlaytest::Error("invalid read capture size");return readSize;}
  ReplayItem item(ReplayItemHeader(ReplayAction::FILE_READ,t,readSize));
  if(!ReplayDiagnosticResize(item,readSize))return readSize;
  if(readSize)memcpy(item.data.data(),data,readSize);
  ReplayDiagnosticAdd(ReplayItemHeader(ReplayAction::FILE_READ_REQUEST,t,dataSize));
  ReplayDiagnosticAdd(std::move(item));return readSize;
 }
 if(replayExecutingVersion>=2) {
  const auto *request=ReplayNextDisk(ReplayAction::FILE_READ_REQUEST,t);
  if(!request||request->info.result!=dataSize) {PspllrPlaytest::Error("read request size divergence");return 0;}
 }
 const auto *item=ReplayNextDisk(ReplayAction::FILE_READ,t);
 if(!item||item->data.size()>dataSize||(!data&&!item->data.empty())) {PspllrPlaytest::Error("read event size divergence");return 0;}
 if(!item->data.empty())memcpy(data,item->data.data(),item->data.size());
 return item->info.result;
'''

ENTROPY = r'''
// Only the reached savedata CMD14 response boundary is adopted. The real KIRK
// call has already run. SAVE never changes its result or output; a failed call
// has no defined output and records only requested size + actual status.
int ReplayApplyChnnlsvEntropy(uint8_t *data,uint32_t requested,int result,uint64_t t) {
 if(replayState.load(std::memory_order_relaxed)==ReplayState::IDLE)return result;
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(requested!=20||(replayState==ReplayState::SAVE&&result==0&&!data)) {PspllrPlaytest::Error("invalid CMD14 entropy request");return result;}
 if(replayState==ReplayState::SAVE) {
  const uint32_t bytes=result==0 ? 28 : 8;
  ReplayItem item(ReplayItemHeader(ReplayAction::CHNNLSV_CMD14,t,bytes));
  if(!ReplayDiagnosticResize(item,bytes))return result;
  const u32_le count=requested;const s32_le status=result;
  memcpy(item.data.data(),&count,4);memcpy(item.data.data()+4,&status,4);
  if(result==0)memcpy(item.data.data()+8,data,20);
  ReplayDiagnosticAdd(std::move(item));return result;
 }
 if(replayExecutingVersion<2) {
  if(PspllrPlaytest::Replaying())PspllrPlaytest::Error("replay has no CMD14 entropy profile");
  return result;
 }
 while(replayEntropyPos<replayItems.size()&&replayItems[replayEntropyPos].info.action!=ReplayAction::CHNNLSV_CMD14)++replayEntropyPos;
 if(replayEntropyPos==replayItems.size()) {PspllrPlaytest::Error("CMD14 entropy event order/exhaustion divergence");return result;}
 const auto &item=replayItems[replayEntropyPos++];
 if(item.data.size()!=8&&item.data.size()!=28) {PspllrPlaytest::Error("CMD14 entropy event size divergence");return result;}
 u32_le count;s32_le status;memcpy(&count,item.data.data(),4);memcpy(&status,item.data.data()+4,4);
 if(count!=requested||(status==0 ? item.data.size()!=28 : item.data.size()!=8)) {PspllrPlaytest::Error("CMD14 entropy request/status divergence");return result;}
 if(status==0) {
  if(!data){PspllrPlaytest::Error("CMD14 entropy output buffer missing");return result;}
  memcpy(data,item.data.data()+8,20);
 }
 return status;
}
'''


DRAWABLE = r'''
// Consumed host-frame drawable changes, not asynchronous OS resize requests.
// The cursor is independent of input/IO cursors, with the same final drain gate.
static bool ReplayFinalDrawable(uint64_t seq,uint64_t minTime,bool recording) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 const ReplayItem *only=nullptr;
 for(size_t i=recording?0:replayDrawablePos;i<replayItems.size();++i) {
  const auto &item=replayItems[i];
  if(item.info.action!=ReplayAction::DRAWABLE){if(recording)return false;continue;}
  if(only)return false;only=&item;
 }
 if(!only||only->data.size()!=16||only->info.timestamp<minTime)return false;
 u64_le s;memcpy(&s,only->data.data(),8);return s==seq;
}
static bool ReplayRecordDrawable(uint64_t seq,int width,int height,uint64_t t) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(replayState!=ReplayState::SAVE||seq>=ReplayMaxItems||width<=0||width>8192||height<=0||height>8192)return false;
 ReplayItem item(ReplayItemHeader(ReplayAction::DRAWABLE,t,uint32_t(16)));
 if(!ReplayDiagnosticResize(item,16))return false;
 const u64_le s=seq;const u32_le w=width,h=height;
 memcpy(item.data.data(),&s,8);memcpy(item.data.data()+8,&w,4);memcpy(item.data.data()+12,&h,4);
 ReplayDiagnosticAdd(std::move(item));return replayState==ReplayState::SAVE;
}
// Returns 1 for this boundary, 0 for no change, -1 for malformed/missed order.
// Advance the cursor only after the real client drawable has been admitted.
static int ReplayNextDrawable(uint64_t seq,uint64_t t,int &width,int &height,bool consume) {
 std::lock_guard<std::recursive_mutex> lock(replayMutex);
 if(replayState!=ReplayState::EXECUTE)return -1;
 while(replayDrawablePos<replayItems.size()&&replayItems[replayDrawablePos].info.action!=ReplayAction::DRAWABLE)++replayDrawablePos;
 if(replayDrawablePos==replayItems.size())return seq==0 ? -1 : 0;
 const auto &item=replayItems[replayDrawablePos];if(item.data.size()!=16)return -1;
 u64_le s;u32_le w,h;memcpy(&s,item.data.data(),8);memcpy(&w,item.data.data()+8,4);memcpy(&h,item.data.data()+12,4);
 if(s<seq||s>=ReplayMaxItems||!w||w>8192||!h||h>8192)return -1;
 if(s>seq)return seq==0 ? -1 : 0;
 if(item.info.timestamp!=t)return -1;
 width=(int)w;height=(int)h;if(consume)++replayDrawablePos;return 1;
}
'''


def apply(files, root, *, source_identity=None):
    """Return the full modified file map; root is the admitted immutable donor."""
    files = {name: (data.decode('utf-8') if isinstance(data, bytes) else data)
             for name, data in files.items()}
    assets = {name: (Path(__file__).with_name('playtest') / name).read_bytes() for name in TEMPLATES}
    if 'Core/HLE/PspllrServices.h' not in files or 'originalMovie = false' not in files['Core/HLE/PspllrServices.h']:
        raise ValueError('diagnostics currently require native movie/ATRAC owned image entry')
    if 'original = false' not in files['Core/HLE/PspllrServices.h']:
        raise ValueError('original ATRAC diagnostic profile is not qualified')
    # This capability belongs only to a build with the actual recorder linked.
    files['Core/PspllrMods.h'] = replace_once(files['Core/PspllrMods.h'],
        'inline constexpr bool DiagnosticRecordingSupported = false;',
        'inline constexpr bool DiagnosticRecordingSupported = true;')
    fingerprint = hashlib.sha256()
    fingerprint.update(b'pspllr_playtest.py\0'+hashlib.sha256(Path(__file__).read_bytes()).digest())
    for name, data in sorted(files.items()):
        if isinstance(data, str):data = data.encode()
        fingerprint.update(name.encode()+b'\0'+hashlib.sha256(data).digest())
    for name,data in sorted(assets.items()):fingerprint.update(name.encode()+b'\0'+hashlib.sha256(data).digest())
    # A title producer runs after this transform. Its retained source closure
    # must still participate in strict replay identity, using stable names.
    if source_identity is not None:
        if not isinstance(source_identity, Mapping):
            raise ValueError('Diagnostic source identity must be a name-to-bytes mapping')
        for name, data in source_identity.items():
            if not isinstance(name, str) or not name or '\0' in name or not isinstance(data, bytes):
                raise ValueError('Diagnostic source identity requires stable text names and bytes')
        for name, data in sorted(source_identity.items()):
            fingerprint.update(b'source_identity\0'+name.encode('utf-8')+b'\0'+hashlib.sha256(data).digest())
    identity = fingerprint.hexdigest()

    def source(name):
        if name in files:return files[name]
        git = 'C:/Program Files/Git/cmd/git.exe' if os.name == 'nt' else shutil.which('git')
        if not git:raise ValueError('git is required to read the immutable upstream baseline')
        return subprocess.check_output([git, '-C', str(root), 'show', 'HEAD:'+name]).decode('utf-8')

    cpp = source('Core/Replay.cpp')
    header = source('Core/Replay.h')
    cpp = replace_once(cpp, '#include <vector>', '#include <vector>\n#include <mutex>\n#include <atomic>\n#include "Common/Crypto/sha256.h"\n#include "Core/PspllrPlaytest.h"')
    cpp = replace_once(cpp,'static ReplayState replayState = ReplayState::IDLE;', 'static std::atomic<ReplayState> replayState{ReplayState::IDLE};')
    cpp = replace_once(cpp, 'REPLAY_VERSION_CURRENT = 1;', 'REPLAY_VERSION_CURRENT = 2;')
    cpp = replace_once(cpp,'static uint32_t lastButtons = 0;', 'static uint32_t lastButtons = 0;\nstatic bool replayCtrlRecorded=false;')
    cpp = replace_once(cpp,'\tlastButtons = 0;', '\tlastButtons = 0;\n\treplayCtrlRecorded=false;')
    cpp = replace_once(cpp,'\tif (lastButtons != buttons) {', '\tif (!replayCtrlRecorded || lastButtons != buttons) {')
    cpp = replace_once(cpp,'\tif (memcmp(lastAnalog, analog, sizeof(lastAnalog)) != 0) {', '\tif (!replayCtrlRecorded || memcmp(lastAnalog, analog, sizeof(lastAnalog)) != 0) {')
    cpp = replace_once(cpp,'\t\tmemcpy(lastAnalog, analog, sizeof(lastAnalog));\n\t}\n}', '\t\tmemcpy(lastAnalog, analog, sizeof(lastAnalog));\n\t}\n\treplayCtrlRecorded=true;\n}')
    cpp = replace_once(cpp, '\t\taction = a;\n\t\ttimestamp = t;', '\t\tmemset(this,0,sizeof(*this));\n\t\taction = a;\n\t\ttimestamp = t;')
    header = replace_once(header, '\tFREESPACE = 0x49,', '\tFREESPACE = 0x49,\n\tFILE_WRITE = 0xCA, // v2: requested/result/full/SHA256, 49 bytes\n\tFILE_READ_REQUEST = 0x4C, // v2: exact requested buffer size\n\tCHNNLSV_CMD14 = 0x82, // v2: requested20/status + defined successful20B output\n\tDRAWABLE = 0x83, // v2: host-boundary u64, consumed width/height u32')
    header += '\n// Captured external savedata entropy; called AFTER the actual native CMD14.\nint ReplayApplyChnnlsvEntropy(uint8_t *data,uint32_t requested,int result,uint64_t t);\n'
    cpp = replace_once(cpp, 'bool ReplayExecuteBlob(int version, const std::vector<uint8_t> &data) {', HELPERS+'\nbool ReplayExecuteBlob(int version, const std::vector<uint8_t> &data) {')
    cpp = _function(cpp, 'bool ReplayExecuteBlob(int version, const std::vector<uint8_t> &data)', PARSE)
    cpp = replace_once(cpp, '\t\tif (sz <= sizeof(ReplayFileHeader)) {', '\t\tif (sz <= sizeof(ReplayFileHeader) || sz > ReplayMaxBytes + sizeof(ReplayFileHeader)) {')
    cpp = replace_once(cpp, '\tint version = -1;\n\tstd::vector<uint8_t> data;', '\tint version = -1;\n\tuint64_t replayBase=0;\n\tstd::vector<uint8_t> data;')
    cpp = replace_once(cpp, '\t\tRtcSetBaseTime((int32_t)fh.rtcBaseSeconds, 0);', '\t\treplayBase=fh.rtcBaseSeconds;')
    cpp = replace_once(cpp, '\t\tReplayExecuteBlob(version, data);\n\t\treturn true;', '\t\tconst bool valid=ReplayExecuteBlob(version, data);\n\t\tif(valid)RtcSetBaseTime((int32_t)replayBase,0);\n\t\treturn valid;')
    # Reject unsupported headers before altering the RTC or allocating the input.
    a=cpp.index('\t\tif (fh.version < REPLAY_VERSION_MIN)')
    b=cpp.index('\n\t\treplayBase=',a)
    cpp=cpp[:a]+'\t\tif (fh.version < REPLAY_VERSION_MIN || fh.version > REPLAY_VERSION_CURRENT || fh.rtcBaseSeconds > INT32_MAX) return false;\n'+cpp[b:]
    cpp = replace_once(cpp, '\treplayItems.clear();\n}', '\treplayItems.clear();\n\treplayBufferedBytes=0;\n}')
    cpp = replace_once(cpp, 'void ReplayAbort() {', 'void ReplayAbort() {\n\tstd::lock_guard<std::recursive_mutex> lock(replayMutex);\n\treplayBufferedBytes=0;\n\treplayExecutingVersion=0;\n\treplayEntropyPos=0;\n\treplayDrawablePos=0;')
    # All recording insertions use bounded ownership; parser insertion is separate.
    cpp=cpp.replace('replayItems.push_back(ReplayItemHeader(', 'ReplayDiagnosticAdd(ReplayItemHeader(')
    cpp=cpp.replace('replayItems.push_back(item);', 'ReplayDiagnosticAdd(std::move(item));')
    cpp=replace_once(cpp,'\t\t// Don\'t assert buttons, let the user input prevail.\n\t\treturn;', '\t\tif(PspllrPlaytest::Replaying()) { buttons=lastButtons;memcpy(analog,lastAnalog,sizeof(lastAnalog));return; }\n\t\treturn;')
    cpp=replace_once(cpp,'\t\t\tdiskFailed = true;\n\t\treturn nullptr;', '\t\t\tdiskFailed = true;\n\t\tPspllrPlaytest::Error("replay disk event order/exhaustion divergence");\n\t\treturn nullptr;') if '\t\t\tdiskFailed = true;\n\t\treturn nullptr;' in cpp else replace_once(cpp,'\t\tdiskFailed = true;\n\t\treturn nullptr;','\t\tdiskFailed = true;\n\t\tPspllrPlaytest::Error("replay disk event order/exhaustion divergence");\n\t\treturn nullptr;')
    cpp=replace_once(cpp, '\t\titem.data.resize(readSize);', '\t\tif (readSize > dataSize || !ReplayDiagnosticResize(item,readSize)) return readSize;')
    cpp=replace_once(cpp, '\t\tsize_t sz = sizeof(ReplayFileInfo) * data.size();', '\t\tif(data.size()>ReplayMaxSide/sizeof(ReplayFileInfo)) {PspllrPlaytest::Error("directory listing bound");return data;}\n\t\tsize_t sz = sizeof(ReplayFileInfo) * data.size();\n\t\tif(!ReplayDiagnosticRoom(sizeof(ReplayItemHeader)+sz))return data;')
    cpp=replace_once(cpp, '\t\tif (item && item->data.size() <= dataSize) {', '\t\tif (item && item->data.size() <= dataSize) {\n\t\t\tif(PspllrPlaytest::Replaying() && (readSize!=item->data.size() || (readSize && memcmp(data,item->data.data(),readSize)))) {PspllrPlaytest::Error("file read data/result divergence");return 0;}')
    cpp=replace_once(cpp, '\t\treturn readSize;\n\t}\n\n\tcase ReplayState::SAVE:', '\t\tPspllrPlaytest::Error("file read event size divergence");\n\t\treturn readSize;\n\t}\n\n\tcase ReplayState::SAVE:')
    cpp=replace_once(cpp, '\t\t\tmemcpy(&(*data)[pos], &item.data[0], item.data.size());', '\t\t\tif(!item.data.empty())memcpy(data->data()+pos,item.data.data(),item.data.size());')
    cpp=replace_once(cpp, '\t\t\tmemcpy(data, &item->data[0], item->data.size());', '\t\t\tif(!item->data.empty())memcpy(data,item->data.data(),item->data.size());')
    cpp=replace_once(cpp, '\t\tmemcpy(&item.data[0], data, readSize);', '\t\tif(readSize)memcpy(item.data.data(),data,readSize);')
    cpp=replace_once(cpp,'\t\titem.data.resize(sizeof(info));','\t\tif(!ReplayDiagnosticResize(item,sizeof(info)))return data;')
    cpp=replace_once(cpp,'\t\titem.data.resize(sz);','\t\tif(!ReplayDiagnosticResize(item,sz))return data;')
    cpp=_function(cpp,'uint64_t ReplayApplyDiskWrite(const void *data, uint64_t writeSize, uint64_t dataSize, bool *diskFull, bool inGameDir, uint64_t t)',WRITE)
    cpp=_function(cpp,'uint32_t ReplayApplyDiskRead(void *data, uint32_t readSize, uint32_t dataSize, bool inGameDir, uint64_t t)',READ)
    # Runtime IO may use its adopted worker; serialize access to the original replay state.
    for signature in ['void ReplayBeginSave()', 'void ReplayFlushBlob(std::vector<uint8_t> *data)',
        'bool ReplayHasMoreEvents()', 'bool ReplayExecuteFile(const Path &filename)',
        'bool ReplayIsExecuting()', 'bool ReplayIsSaving()',
        'void ReplayApplyCtrl(uint32_t &buttons, uint8_t analog[2][2], uint64_t t)',
        'uint32_t ReplayApplyDisk(ReplayAction action, uint32_t result, uint64_t t)',
        'uint64_t ReplayApplyDisk64(ReplayAction action, uint64_t result, uint64_t t)',
        'PSPFileInfo ReplayApplyDiskFileInfo(const PSPFileInfo &data, uint64_t t)',
        'std::vector<PSPFileInfo> ReplayApplyDiskListing(const std::vector<PSPFileInfo> &data, uint64_t t)']:
        cpp=replace_once(cpp,signature+' {',signature+' {\n\tstd::lock_guard<std::recursive_mutex> lock(replayMutex);')
    cpp=replace_once(cpp,'\t\tReplayExecuteCtrl(buttons, analog, t);','\t\tReplayExecuteCtrl(buttons, analog, t);\n\t\tPspllrPlaytest::Ctrl(buttons,analog,t);')
    cpp=replace_once(cpp,'\t\tReplaySaveCtrl(buttons, analog, t);','\t\tReplaySaveCtrl(buttons, analog, t);\n\t\tPspllrPlaytest::Ctrl(buttons,analog,t);')
    # Disabled mode keeps the adopted no-op/result path without recorder locking.
    for signature, result in [
        ('void ReplayApplyCtrl(uint32_t &buttons, uint8_t analog[2][2], uint64_t t)',''),
        ('uint32_t ReplayApplyDisk(ReplayAction action, uint32_t result, uint64_t t)','result'),
        ('uint64_t ReplayApplyDisk64(ReplayAction action, uint64_t result, uint64_t t)','result'),
        ('uint32_t ReplayApplyDiskRead(void *data, uint32_t readSize, uint32_t dataSize, bool inGameDir, uint64_t t)','readSize'),
        ('uint64_t ReplayApplyDiskWrite(const void *data, uint64_t writeSize, uint64_t dataSize, bool *diskFull, bool inGameDir, uint64_t t)','writeSize'),
        ('PSPFileInfo ReplayApplyDiskFileInfo(const PSPFileInfo &data, uint64_t t)','data'),
        ('std::vector<PSPFileInfo> ReplayApplyDiskListing(const std::vector<PSPFileInfo> &data, uint64_t t)','data')]:
        cpp=replace_once(cpp,signature+' {',signature+' {\n\tif(replayState.load(std::memory_order_relaxed)==ReplayState::IDLE)return '+result+';')
    cpp+='\n'+ENTROPY+'\n'+DRAWABLE+'\n#include "Core/PspllrPlaytest.inl"\n'
    files['Core/Replay.cpp']=cpp;files['Core/Replay.h']=header
    crypto=source('Core/HLE/sceChnnlsv.cpp')
    crypto=replace_once(crypto,'#include "Core/HLE/sceChnnlsv.h"','#include "Core/HLE/sceChnnlsv.h"\n#include "Core/Replay.h"\n#include "Core/CoreTiming.h"')
    crypto=replace_once(crypto,'\tif (kirk_sceUtilsBufferCopyWithRange(kirk, data, 20, 0, 0, 14) == 0)',
        '\tconst int nativeResult=kirk_sceUtilsBufferCopyWithRange(kirk, data, 20, 0, 0, 14);\n\tif (ReplayApplyChnnlsvEntropy(data,20,nativeResult,CoreTiming::GetGlobalTimeUs()) == 0)')
    files['Core/HLE/sceChnnlsv.cpp']=crypto
    for name in TEMPLATES:
        if name.endswith(('.h','.inl')):files['Core/'+name]=assets[name].decode().replace('@RUNTIME@',identity).replace('@WINDOW@','1' if 'headless/PspllrWindow.h' in files else '0')

    display=source('Core/HLE/sceDisplay.cpp')
    display=replace_once(display,'#include "Core/Core.h"','#include "Core/Core.h"\n#include "Core/PspllrPlaytest.h"')
    display=replace_once(display,'\tDisplayFireVblankStart();','\tDisplayFireVblankStart();\n\tPspllrPlaytest::Frame();')
    files['Core/HLE/sceDisplay.cpp']=display
    state=source('Core/SaveState.cpp')
    # Pause before any restore mutation/waits; restart only after full restore completes.
    state=replace_once(state,'#include "Core/Core.h"','#include "Core/Core.h"\n#include "Core/PspllrPlaytest.h"')
    marker='\tvoid SaveStart::DoState(PointerWrap &p) {'
    state=replace_once(state,marker,marker+'\n\t\tif(p.mode==p.MODE_READ && !PspllrPlaytest::BeginStateRead()){p.SetError(p.ERROR_FAILURE);return;}')
    state=replace_once(state,'\t\treturn CChunkFileReader::LoadPtr(&data[0], data.size(), state, errorString);',
        '\t\tif(data.empty())return CChunkFileReader::ERROR_BROKEN_STATE;\n'
        '\t\tconst auto result=CChunkFileReader::LoadPtr(data.data(), data.size(), state, errorString);\n'
        '\t\tPspllrPlaytest::EndStateRead(result==CChunkFileReader::ERROR_NONE);\n\t\treturn result;')
    marker='\t\t\tstatus = Status::FAILURE;\n\t\t}\n\t\tif (op.callback) {\n\t\t\top.callback(status, message, metadata);\n\t\t}\n\t\treturn true;\n\t}\n\n\t// Returns false while the snapshot is still being decoded.'
    state=replace_once(state,marker,marker.replace('\t\tif (op.callback) {','\t\tPspllrPlaytest::EndStateRead(result==CChunkFileReader::ERROR_NONE);\n\t\tif (op.callback) {',1))
    files['Core/SaveState.cpp']=state
    # Ctrl intentionally excludes its live host latch from DoState. Carry it explicitly
    # alongside the pinned baseline instead of changing generic save-state semantics.
    ctrl=source('Core/HLE/sceCtrl.cpp')
    marker='u32 __CtrlPeekButtons()'
    ctrl=replace_once(ctrl,marker,'''void __CtrlDiagnosticInput(u32 &buttons,u8 analog[2][2],bool restore) {
    std::lock_guard<std::mutex> guard(ctrlMutex);
    if(restore){ctrlCurrent.buttons=buttons;memcpy(ctrlCurrent.analog,analog,sizeof(ctrlCurrent.analog));}
    else{buttons=ctrlCurrent.buttons;memcpy(analog,ctrlCurrent.analog,sizeof(ctrlCurrent.analog));}
}

'''+marker)
    files['Core/HLE/sceCtrl.cpp']=ctrl
    files['Core/HLE/sceCtrl.h']=source('Core/HLE/sceCtrl.h')+'\n// Internal CPU-thread exact-baseline diagnostic latch, not an HLE/debug API.\nvoid __CtrlDiagnosticInput(u32 &buttons,u8 analog[2][2],bool restore);\n'

    main=files['headless/Headless.cpp']
    main=replace_once(main,'namespace PspllrEntry {','#include "Core/PspllrPlaytest.h"\nnamespace PspllrEntry {')
    main=replace_once(main,'    int port = 0;', '    std::string diagnosticMode="auto",diagnosticRecord,diagnosticReplay,diagnosticResult;\n    bool diagnosticCandidate=false;\n    int port = 0;')
    main=replace_once(main,'"wall_seconds", "guest_seconds", "press", "screenshots", "dump_audio", "boot_target"};','"wall_seconds", "guest_seconds", "press", "screenshots", "dump_audio", "boot_target", "diagnostic_mode", "diagnostic_record", "diagnostic_replay", "diagnostic_result", "diagnostic_candidate"};')
    marker='    if (s.bootTarget != "image" && s.bootTarget != "vsh") return false;'
    main=replace_once(main,marker,marker+'''\n    if(!Text(root,"diagnostic_mode",s.diagnosticMode,false)||!Text(root,"diagnostic_record",s.diagnosticRecord,false)||!Text(root,"diagnostic_replay",s.diagnosticReplay,false)||!Text(root,"diagnostic_result",s.diagnosticResult,false))return false;
    for(auto n:root)if(!strcmp(n->key,"diagnostic_candidate")){if(n->value.getTag()!=JSON_TRUE&&n->value.getTag()!=JSON_FALSE)return false;s.diagnosticCandidate=n->value.getTag()==JSON_TRUE;}
    if(s.diagnosticMode!="off" && (s.bootTarget!="image"||PspllrServices::original||PspllrServices::originalMovie))return false;
    if(s.diagnosticMode!="auto"&&s.diagnosticMode!="record"&&s.diagnosticMode!="replay"&&s.diagnosticMode!="off")return false;
    if(s.diagnosticMode=="replay" && (!s.press.empty()||s.diagnosticReplay.empty()||s.diagnosticResult.empty()))return false;
''')
    marker='    if (!Report(s, "started", 0)) return 2;'
    main=replace_once(main,marker,'''    if(!PspllrPlaytest::Configure(input,argv[0],s.image,s.config,s.memstick,s.nand,s.diagnosticMode,s.diagnosticRecord,s.diagnosticReplay,s.diagnosticResult,s.diagnosticCandidate,s.cpuReport,s.entryReport,argv[2]))return 2;
'''+marker)
    main=replace_once(main,'    const int result = PspllrAdoptedHostMain((int)pointers.size(), pointers.data());','    const int result = PspllrPlaytest::Finish(PspllrAdoptedHostMain((int)pointers.size(), pointers.data()));')
    # Declaration must precede the adopted host body as well as session parsing.
    main='#include "Core/PspllrPlaytest.h"\n'+main
    main=replace_once(main,'\t\tPSP_RunLoopFor(blockTicks);','\t\tPspllrPlaytest::Start();\n\t\tPSP_RunLoopFor(blockTicks);')
    if 'headless/PspllrWindow.h' in files:
        # Window producer already installed the one actual presentation boundary.
        # Initialize after PSP_Init/boot completion, before its first host frame.
        main=replace_once(main,'    const bool resized = PspllrWindow::TakeResize(width, height);',
            '    if (!PspllrPlaytest::PreparePresentation()) { Core_Stop(); return; }\n    const bool resized = PspllrWindow::TakeResize(width, height);')
        main=replace_once(main,'    PspllrMods::BeginFrame(width, height);',
            '    if (!PspllrPlaytest::CommitPresentation(width, height)) { Core_Stop(); return; }\n    PspllrMods::BeginFrame(width, height);')
    files['headless/Headless.cpp']=main
    if 'headless/WindowsHeadlessHost.cpp' in files:
        win=files['headless/WindowsHeadlessHost.cpp']
        win='#include "Core/PspllrPlaytest.h"\n'+win
        win=replace_once(win,'bool Poll() {', '''bool Poll() {
    if(window && GetWindowThreadProcessId(window,nullptr)==GetCurrentThreadId()) {
        static std::wstring base;static std::string previous;
        if(base.empty()){wchar_t text[256]{};GetWindowTextW(window,text,256);base=text;}
        const std::string badge=PspllrPlaytest::Indicator();
        if(badge!=previous){std::wstring title=base;if(!badge.empty())title+=L" ["+std::wstring(badge.begin(),badge.end())+L"]";SetWindowTextW(window,title.c_str());previous=badge;}
    }
''')
        files['headless/WindowsHeadlessHost.cpp']=win
    return {name: (data.encode('utf-8') if isinstance(data, str) else data)
            for name, data in files.items()}
