// SPDX-License-Identifier: GPL-3.0-only
// PSP memory/filesystem adapter for recomp-mod-core's guarded transactions.
#include "Core/PspllrModPlan.h"
#include "Common/Crypto/sha256.h"
#include "Common/Serialize/SerializeFuncs.h"
#include "Common/Serialize/Serializer.h"
#include "Core/Core.h"
#include "Core/Debugger/Breakpoints.h"
#include "Core/Dialog/PspllrDialog.h"
#include "Core/FileSystems/BlobFileSystem.h"
#include "Core/FileSystems/MetaFileSystem.h"
#include "Core/HLE/sceIo.h"
#include "Core/MIPS/IR/IRFrontend.h"
#include "Core/MIPS/IR/IRInst.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MemMap.h"
#include "Core/PspllrArchive.h"
#include "Core/PspllrBuildConfig.h"
#include "Core/PspllrMods.h"
#include "Core/PspllrPathReport.h"
#if PSPLLR_ENABLE_VISUAL_REMIX
#include "Core/PspllrRemix.h"
#include "Core/PspllrRemixHost.h"
#endif
#include "Core/HLE/sceCtrl.h"
#include "Core/PspllrStickCamera.h"
#include "Core/PspllrWideScene.h"
#include "Core/System.h"
#if __has_include("Core/PspllrDigest.h")
#include "Core/PspllrDigest.h"
#define PSPLLR_SYSTEM_DIGEST 1
#endif
#include "recomp_image/compressed_iso.hpp"
#include "recomp_mod.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

// Called by the instructions a title's wide scene and stick camera name, declared where the generator adds the call.
namespace NativeXmbAot {
struct GuestValues {
  bool Valid(u32 address, u32 size) const { return Memory::IsValidRange(address, size); }
  u8 Byte(u32 address) const { return Memory::ReadUnchecked_U8(address); }
  float Float(u32 address) const { return Memory::ReadUnchecked_Float(address); }
  void Set(u32 address, float value) const { Memory::WriteUnchecked_Float(value, address); }
};
bool StickCamera(u32 camera, u32 busy, u32 turn, u32 turnStep, u32 turnReverse, int turnDirection,
                 u32 tilt, u32 tiltStep, u32 tiltReverse, int tiltDirection, u32 low, u32 high) {
  const auto &settings = PspllrStickCamera::settings;
  if (!settings.on) return false;
  float right = 0, up = 0;
  __CtrlPeekAnalog(CTRL_STICK_RIGHT, &right, &up);
  return PspllrStickCamera::Turn(GuestValues{}, camera,
      {busy, {turn, turnStep, turnReverse, float(turnDirection)}, {tilt, tiltStep, tiltReverse, float(tiltDirection)}, low, high},
      PspllrStickCamera::Deflection(right) * settings.right, PspllrStickCamera::Deflection(up) * settings.up);
}
u32 WideAspect(u32 native) { return PspllrWideScene::AspectBits(native, PspllrMods::FrameView()); }
void WideScreenMatrix(u32 address) {
  const double aspect = PspllrWideScene::cameraAspect;
  if (!PspllrWideScene::Wider(aspect) || (address & 3) || !Memory::IsValidRange(address, 64)) return;
  float matrix[16];
  Memory::MemcpyUnchecked(matrix, address, sizeof(matrix));
  PspllrWideScene::KeepNativeColumns(matrix, aspect);
  Memory::MemcpyUnchecked(address, matrix, sizeof(matrix));
}
} // namespace NativeXmbAot

namespace PspllrModPlan {
bool hasChangedCode = false;
namespace {
namespace fs = std::filesystem;
constexpr size_t MaxBytes = 256 * 1024 * 1024;
struct Address {
  u32 base = 0, offset = 0;
  bool indirect = false;
};
struct Write {
  std::string space;
  Address at;
  u32 resolved = 0;
  std::vector<u8> expected, replacement;
};
struct Condition {
  Address at;
  std::vector<u8> expected;
  bool nonzero = false;
};
struct Overlay {
  std::string path, source, expectedHash; // source keeps the spelling: disc names are case sensitive
  std::vector<u8> replacement;
};
// Edited members of an archive the title reads, on the disc and in the copies it installs.
struct Archive {
  std::string path, source, hash;
  std::vector<std::string> copies;
  std::shared_ptr<const PspllrArchive::Pack> pack;
};
struct Plan {
  std::string id, phase, status = "pending", reason, fingerprint;
  // Launcher-resolved data folder of a package that names a trusted hook
  // with its own data. A host path: never part of the plan identity.
  std::string root;
  std::vector<Write> writes;
  std::vector<Condition> conditions;
  std::vector<std::string> hooks;
  std::vector<Overlay> overlays;
  std::vector<Archive> archives;
  int dialogLanguage = -1; // sceUtility number the system dialogs use, whatever the title asks for
  bool rollbackClean = true;
};
struct MemoryLoader final : FileLoader {
  std::string name;
  std::vector<u8> bytes;
  MemoryLoader(std::string n, std::vector<u8> b)
      : name(std::move(n)), bytes(std::move(b)) {}
  bool Exists() override { return !name.empty(); }
  bool IsDirectory() override { return false; }
  s64 FileSize() override { return (s64)bytes.size(); }
  Path GetPath() const override { return Path(name); }
  size_t ReadAt(s64 pos, size_t width, size_t count, void *dest,
                Flags) override {
    if (pos < 0 || !width || (uint64_t)pos >= bytes.size())
      return 0;
    const size_t n = std::min(count, (bytes.size() - (size_t)pos) / width);
    std::memcpy(dest, bytes.data() + pos, n * width);
    return n;
  }
};
struct OverlayFile {
  std::unique_ptr<MemoryLoader> loader;
  std::unique_ptr<BlobFileSystem> file;
};
struct Mounted {
  std::string source;
  std::set<std::string> paths; // the archive's own and its copies', folded
  std::vector<std::shared_ptr<const PspllrArchive::Pack>> packs;
  std::unique_ptr<PspllrArchive::View> view;
  u64 checkMs = 0;
  std::atomic<u64> reads{0}, bytes{0}, readFaults{0}, restored{0}, dropped{0};
};
struct IRBlock {
  std::vector<IRInst> code;
  std::vector<u8> words;
  u32 rounding = 0;
};
std::vector<Plan> plans;
std::map<std::string, Hook> &RegisteredHooks() {
  static std::map<std::string, Hook> hooks;
  return hooks;
}
std::set<std::string> activeHooks, savedHooks;
std::map<std::string, std::shared_ptr<OverlayFile>> overlays;
std::map<std::string, std::shared_ptr<OverlayFile>> pendingOverlays;
std::map<std::string, std::shared_ptr<Mounted>> archives, pendingArchives;
std::vector<std::pair<u32, u32>> changedRanges;
std::map<u32, IRBlock> blocks;
std::string originalHash, binding;
std::array<u64, 8192> fallbackPages{};
u64 fallbackOutside = 0;
std::vector<std::string> inputPaths;
bool loaded = false, inIR = false;
u64 irBlocks = 0, irWordsCompiled = 0, irRecompiles = 0, patchedFallbacks = 0,
    hookCalls = 0, frameObservations = 0;

const JsonValue *Member(const JsonValue &v, const char *key) {
  if (v.getTag() != JSON_OBJECT)
    return nullptr;
  for (auto n : v)
    if (!std::strcmp(n->key, key))
      return &n->value;
  return nullptr;
}
void CheckObjects(const JsonValue &v, unsigned depth = 0) {
  if (depth > 32)
    throw std::runtime_error("Mod plan nesting limit");
  if (v.getTag() != JSON_OBJECT && v.getTag() != JSON_ARRAY)
    return;
  std::set<std::string> keys;
  for (auto n : v) {
    if (v.getTag() == JSON_OBJECT && !keys.insert(n->key).second)
      throw std::runtime_error("Duplicate mod plan key");
    CheckObjects(n->value, depth + 1);
  }
}
std::string Text(const JsonValue &v, const char *key, bool optional = false) {
  const auto *n = Member(v, key);
  if (!n && optional)
    return {};
  if (!n || n->getTag() != JSON_STRING)
    throw std::runtime_error(std::string("Missing text: ") + key);
  return n->toString();
}
u32 Number(const JsonValue &v, const char *key, u32 fallback = 0) {
  const auto *n = Member(v, key);
  if (!n)
    return fallback;
  const double x = n->getTag() == JSON_NUMBER ? n->toNumber() : -1;
  if (!std::isfinite(x) || x < 0 || x > 0xffffffffu || std::floor(x) != x)
    throw std::runtime_error("Invalid address/offset");
  return (u32)x;
}
std::vector<u8> Hex(const std::string &s) {
  if (s.size() % 2 || s.size() > MaxBytes * 2)
    throw std::runtime_error("Invalid byte extent");
  auto digit = [](char c) -> unsigned {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
    throw std::runtime_error("Invalid hex byte");
  };
  std::vector<u8> out;
  out.reserve(s.size() / 2);
  for (size_t i = 0; i < s.size(); i += 2)
    out.push_back((u8)((digit(s[i]) << 4) | digit(s[i + 1])));
  return out;
}
std::string Hex(const u8 *p, size_t n) {
  std::string out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    out += "0123456789abcdef"[p[i] >> 4];
    out += "0123456789abcdef"[p[i] & 15];
  }
  return out;
}
std::string Hash(const std::vector<u8> &b) {
  u8 h[32];
  rmod_sha256_bytes(b.data(), b.size(), h);
  return Hex(h, 32);
}
std::vector<u8> ReadFile(const fs::path &p, size_t limit) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  const auto size = f.tellg();
  if (!f || size < 0 || (uint64_t)size > limit)
    throw std::runtime_error("Cannot read bounded plan/resource");
  std::vector<u8> b((size_t)size);
  f.seekg(0);
  if (!b.empty() && !f.read((char *)b.data(), b.size()))
    throw std::runtime_error("Incomplete plan/resource");
  inputPaths.push_back(p.u8string());
  return b;
}
std::string ImageHash(const std::string &path) {
  // The logical image: a compressed copy is the same disc, as everywhere else.
  recomp_image::IsoImage image(fs::u8path(path));
  std::vector<u8> b(1024 * 1024);
#ifdef PSPLLR_SYSTEM_DIGEST
  PspllrDigest::Stream state(true);
#else
  sha256_context state;
  sha256_starts(&state);
#endif
  for (u64 at = 0; at < image.size(); at += b.size()) {
    const size_t size = (size_t)std::min<u64>(b.size(), image.size() - at);
    image.read_into(at, b.data(), size);
#ifdef PSPLLR_SYSTEM_DIGEST
    if (!state.update(b.data(), (u32)size))
      throw std::runtime_error("Original image check failed");
#else
    sha256_update(&state, b.data(), size);
#endif
  }
  std::array<u8, 32> h;
#ifdef PSPLLR_SYSTEM_DIGEST
  if (!state.finish(h))
    throw std::runtime_error("Original image check failed");
#else
  sha256_finish(&state, h.data());
#endif
  return Hex(h.data(), h.size());
}
// A path as the title names it, for comparing: letter case and the memory stick's other names do not count.
std::string Fold(std::string path) {
  for (char &c : path)
    c = (char)std::tolower((unsigned char)c);
  for (const char *alias : {"fatms0:", "fatms:", "pfat0:", "memstick:"})
    if (path.rfind(alias, 0) == 0)
      return "ms0:" + path.substr(std::strlen(alias));
  return path;
}
std::string VirtualPath(std::string path) {
  if (path.empty() || path.find(':') == std::string::npos ||
      path.find('\\') != std::string::npos ||
      path.find("..") != std::string::npos)
    throw std::runtime_error("Invalid overlay path");
  for (char &c : path) {
    if ((unsigned char)c < 32)
      throw std::runtime_error("Invalid overlay path");
    c = (char)std::tolower((unsigned char)c);
  }
  return path;
}
// A file named by a plan entry, inside the plan's own folder and with the bytes it was made from.
std::vector<u8> Resource(const std::string &plan, const JsonValue &entry) {
  const auto resource = fs::u8path(Text(entry, "file"));
  if (resource.is_absolute())
    throw std::runtime_error("Overlay resource must be package-relative");
  for (const auto &part : resource)
    if (part == "..")
      throw std::runtime_error("Overlay resource escapes package");
  const auto rootPath = fs::canonical(fs::u8path(plan).parent_path());
  const auto resourcePath = fs::canonical(rootPath / resource);
  const auto relativePath = resourcePath.lexically_relative(rootPath);
  if (relativePath.empty() || *relativePath.begin() == "..")
    throw std::runtime_error("Overlay resource escapes package");
  auto data = ReadFile(resourcePath, MaxBytes);
  if (Hash(data) != Text(entry, "sha256"))
    throw std::runtime_error("Overlay payload hash mismatch");
  return data;
}
Address ReadAddress(const JsonValue &v) {
  const auto *pointer = Member(v, "pointer");
  if (pointer && pointer->getTag() != JSON_TRUE &&
      pointer->getTag() != JSON_FALSE)
    throw std::runtime_error("Invalid indirect address");
  return {Number(v, "address"), Number(v, "offset"),
          pointer && pointer->getTag() == JSON_TRUE};
}
bool Resolve(const Address &a, u32 &out) {
  u64 base = a.base;
  if (a.indirect) {
    if (!Memory::IsValidRange(a.base, 4))
      return false;
    base = Memory::ReadUnchecked_U32(a.base);
    if (!base)
      return false;
  }
  base += a.offset;
  if (base > 0xffffffffu)
    return false;
  out = (u32)base & 0x3fffffffu;
  return true;
}
bool Touches(u32 pc) {
  pc &= 0x3fffffffu;
  for (const auto &r : changedRanges)
    if (pc < r.second && pc + 4 > r.first)
      return true;
  return false;
}
void ObserveFrame() { ++frameObservations; }
int Begin(void *) {
  try {
    savedHooks = activeHooks;
    return 1;
  } catch (...) {
    return 0;
  }
}
int Read(void *, const char *space, uint64_t address, uint8_t *out, size_t n) {
  if (std::strcmp(space, "ram") || address > 0xffffffffu || n > 0xffffffffu ||
      !Memory::IsValidRange((u32)address, (u32)n))
    return 0;
  std::memcpy(out, Memory::GetPointerUnchecked((u32)address), n);
  return 1;
}
int WriteBytes(void *, const char *space, uint64_t address, const uint8_t *data,
               size_t n) {
  if (std::strcmp(space, "ram") || address > 0xffffffffu || n > 0xffffffffu ||
      !Memory::IsValidRange((u32)address, (u32)n))
    return 0;
  std::memcpy(Memory::GetPointerWriteUnchecked((u32)address), data, n);
  return 1;
}
int InstallHook(void *, const char *id) {
  try {
    if (!RegisteredHooks().count(id))
      return 0;
    activeHooks.insert(id);
    return 1;
  } catch (...) {
    return 0;
  }
}
void Finish(void *, int committed) {
  if (!committed)
    activeHooks.swap(savedHooks);
  else {
    overlays.swap(pendingOverlays);
    archives.swap(pendingArchives);
    blocks.clear();
  }
  pendingOverlays.clear();
  pendingArchives.clear();
}
bool Ready(const Plan &p) {
  for (const auto &c : p.conditions) {
    u32 a;
    if (!Resolve(c.at, a) ||
        !Memory::IsValidRange(a, (u32)(c.nonzero ? 4 : c.expected.size())))
      return false;
    if (c.nonzero) {
      if (!Memory::ReadUnchecked_U32(a))
        return false;
    } else if (std::memcmp(Memory::GetPointerUnchecked(a), c.expected.data(),
                           c.expected.size()))
      return false;
  }
  return true;
}
bool WritesOverlap(const Write &a, const Write &b, bool resolve) {
  u32 x, y;
  if (resolve && Resolve(a.at, x) && Resolve(b.at, y))
    return x < (u64)y + b.expected.size() && y < (u64)x + a.expected.size();
  if (a.at.indirect != b.at.indirect)
    return false;
  if (a.at.indirect) {
    if ((a.at.base & 0x3fffffffu) != (b.at.base & 0x3fffffffu))
      return false;
    x = a.at.offset;
    y = b.at.offset;
  } else {
    if (!Resolve(a.at, x) || !Resolve(b.at, y))
      return false;
  }
  return x < (u64)y + b.expected.size() && y < (u64)x + a.expected.size();
}
PspllrArchive::Digest ArchiveHash(const uint8_t *data, size_t size) {
  PspllrArchive::Digest out;
  rmod_sha256_bytes(data, size, out.data());
  return out;
}
IFileSystem *SystemOf(const std::string &path) {
  return pspFileSystem.GetSystem(std::string_view(path).substr(0, path.find(':') + 1));
}
// The archive on the disc, opened only while something is read from it.
class DiscFile {
public:
  explicit DiscFile(const std::string &path) : system_(SystemOf(path)) {
    const auto colon = path.find(':');
    handle_ = system_ ? system_->OpenFile(path.substr(colon + 1), FILEACCESS_READ, path.substr(0, colon + 1).c_str()) : -1;
    PspllrArchive::Need(handle_ >= 0, "The archive is not on the disc");
  }
  ~DiscFile() {
    if (handle_ >= 0)
      system_->CloseFile(handle_);
  }
  DiscFile(const DiscFile &) = delete;
  DiscFile &operator=(const DiscFile &) = delete;
  u64 Size() const { return system_->SeekFile(handle_, 0, FILEMOVE_END); }
  size_t Read(u64 at, u8 *out, size_t size) const {
    system_->SeekFile(handle_, (s32)at, FILEMOVE_BEGIN);
    return system_->ReadFile(handle_, out, (s64)size);
  }

private:
  IFileSystem *system_;
  int handle_ = -1;
};
std::shared_ptr<Mounted> Mount(const std::string &source, std::set<std::string> paths,
                               std::vector<std::shared_ptr<const PspllrArchive::Pack>> packs) {
  auto mounted = std::make_shared<Mounted>();
  const auto start = std::chrono::steady_clock::now();
  mounted->source = source;
  mounted->paths = std::move(paths);
  mounted->packs = packs;
  DiscFile disc(source);
  mounted->view = std::make_unique<PspllrArchive::View>(
      [&](u64 at, u8 *out, size_t size) { return disc.Read(at, out, size); }, disc.Size(), std::move(packs), ArchiveHash);
  mounted->checkMs = (u64)std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - start).count();
  return mounted;
}
// Adds a plan's archives to those already served. Mods that change different members share an archive.
void MountPlan(const Plan &p, std::map<std::string, std::shared_ptr<Mounted>> &into) {
  for (const auto &a : p.archives) {
    std::set<std::string> paths{a.path};
    paths.insert(a.copies.begin(), a.copies.end());
    std::vector<std::shared_ptr<const PspllrArchive::Pack>> packs;
    const auto known = into.find(a.path);
    if (known != into.end()) {
      paths.insert(known->second->paths.begin(), known->second->paths.end());
      packs = known->second->packs;
    }
    packs.push_back(a.pack);
    into[a.path] = Mount(a.source, std::move(paths), std::move(packs));
  }
}
std::shared_ptr<Mounted> FindArchive(const std::string &path) {
  const std::string folded = Fold(path);
  for (const auto &item : archives)
    if (item.second->paths.count(folded))
      return item.second;
  return nullptr;
}
// Open files of served archives. Each keeps the handle its own file system gave it, which goes on
// answering everything but the bytes, the size and the position.
class ArchiveFiles final : public EmptyFileSystem {
public:
  int Open(IFileSystem *system, const std::string &path, int access, std::shared_ptr<Mounted> mounted) {
    const auto colon = path.find(':');
    const int handle = system->OpenFile(path.substr(colon + 1), (FileAccess)access, path.substr(0, colon + 1).c_str());
    if (handle >= 0)
      open_[handle] = {system, std::move(mounted), path, 0, (access & FILEACCESS_APPEND) != 0,
                       (access & FILEACCESS_WRITE) != 0};
    return handle;
  }
  void Clear() { open_.clear(); }
  bool OwnsHandle(u32 handle) override { return open_.count(handle) != 0; }
  void CloseFile(u32 handle) override {
    const auto it = open_.find(handle);
    if (it == open_.end())
      return;
    it->second.system->CloseFile(handle);
    open_.erase(it);
  }
  size_t ReadFile(u32 handle, u8 *pointer, s64 size) override {
    int ignored = 0;
    return ReadFile(handle, pointer, size, ignored);
  }
  size_t ReadFile(u32 handle, u8 *pointer, s64 size, int &usec) override {
    const auto it = open_.find(handle);
    if (it == open_.end() || size < 0 || it->second.at < 0)
      return 0;
    File &file = it->second;
    Mounted &mounted = *file.mounted;
    try {
      std::unique_ptr<DiscFile> disc; // opened by the first member that has to be made
      const size_t count = PspllrArchive::ReadFile(*mounted.view, Below(handle, file, usec),
          [&](u64 at, u8 *out, size_t length) {
            if (!disc) disc = std::make_unique<DiscFile>(mounted.source);
            return disc->Read(at, out, length);
          }, (u64)file.at, pointer, (size_t)size);
      file.at += (s64)count;
      ++mounted.reads;
      mounted.bytes += count;
      return count;
    } catch (const std::exception &e) {
      // The index already names the edited member, so there is no original to give: a failed read, never half of one.
      if (!mounted.readFaults++)
        std::fprintf(stderr, "PSPLLR archive %s: %s\n", mounted.source.c_str(), e.what());
      return 0;
    }
  }
  size_t WriteFile(u32 handle, const u8 *pointer, s64 size) override {
    int ignored = 0;
    return WriteFile(handle, pointer, size, ignored);
  }
  size_t WriteFile(u32 handle, const u8 *pointer, s64 size, int &usec) override {
    const auto it = open_.find(handle);
    if (it == open_.end() || size < 0 || it->second.at < 0)
      return 0;
    File &file = it->second;
    if (!file.writable) // its own file system refuses it
      return file.system->WriteFile(handle, pointer, size, usec);
    const auto below = Below(handle, file, usec);
    if (file.append)
      file.at = (s64)PspllrArchive::SeenSize(*file.mounted->view, below.size());
    PspllrArchive::Counters counters;
    const size_t count = PspllrArchive::WriteCopy(*file.mounted->view, below, (u64)file.at, pointer, (size_t)size, counters);
    file.mounted->restored += counters.restored;
    file.mounted->dropped += counters.dropped;
    if ((s64)count >= 0)
      file.at += (s64)count;
    return count;
  }
  size_t SeekFile(u32 handle, s32 position, FileMove type) override {
    const auto it = open_.find(handle);
    if (it == open_.end())
      return 0;
    File &file = it->second;
    int ignored = 0;
    if (type == FILEMOVE_BEGIN)
      file.at = position;
    else if (type == FILEMOVE_CURRENT)
      file.at += position;
    else if (type == FILEMOVE_END)
      file.at = (s64)PspllrArchive::SeenSize(*file.mounted->view, Below(handle, file, ignored).size()) + position;
    return (size_t)file.at;
  }
  PSPFileInfo GetFileInfoByHandle(u32 handle) override {
    const auto it = open_.find(handle);
    if (it == open_.end())
      return PSPFileInfo();
    PSPFileInfo info = it->second.system->GetFileInfoByHandle(handle);
    info.size = (s64)PspllrArchive::SeenSize(*it->second.mounted->view, (u64)info.size);
    return info;
  }
  int Ioctl(u32 handle, u32 cmd, u32 in, u32 inSize, u32 out, u32 outSize, int &usec) override {
    const auto it = open_.find(handle);
    return it == open_.end() ? -1 : it->second.system->Ioctl(handle, cmd, in, inSize, out, outSize, usec);
  }
  PSPDevType DevType(u32 handle) override {
    const auto it = open_.find(handle);
    return it == open_.end() ? PSPDevType::INVALID : it->second.system->DevType(handle);
  }
  void Describe(char *buf, size_t size) const override { snprintf(buf, size, "%s", "Archive"); }
  // The file systems below restore their own handles; this restores which of them are archives, and where they stand.
  void DoState(PointerWrap &p) override {
    u32 count = (u32)open_.size();
    Do(p, count);
    std::map<u32, File> restored;
    auto it = open_.begin();
    for (u32 i = 0; i < count && p.error != p.ERROR_FAILURE; ++i) {
      u32 handle = 0;
      File file{};
      if (p.mode != p.MODE_READ) {
        handle = it->first;
        file = (it++)->second;
      }
      Do(p, handle);
      Do(p, file.path);
      Do(p, file.at);
      Do(p, file.append);
      Do(p, file.writable);
      if (p.mode != p.MODE_READ)
        continue;
      file.mounted = FindArchive(file.path);
      file.system = SystemOf(file.path);
      if (!file.mounted || !file.system || !restored.emplace(handle, file).second) {
        p.SetError(p.ERROR_FAILURE);
        return;
      }
    }
    if (p.mode == p.MODE_READ)
      open_.swap(restored);
  }

private:
  struct File {
    IFileSystem *system = nullptr;
    std::shared_ptr<Mounted> mounted;
    std::string path;
    s64 at = 0;
    bool append = false, writable = false;
  };
  static PspllrArchive::Under Below(u32 handle, const File &file, int &usec) {
    IFileSystem *system = file.system;
    return {[=, &usec](u64 at, u8 *out, size_t size) {
              system->SeekFile(handle, (s32)at, FILEMOVE_BEGIN);
              return system->ReadFile(handle, out, (s64)size, usec);
            },
            [=, &usec](u64 at, const u8 *data, size_t size) {
              system->SeekFile(handle, (s32)at, FILEMOVE_BEGIN);
              return system->WriteFile(handle, data, (s64)size, usec);
            },
            [=] { return (u64)system->SeekFile(handle, 0, FILEMOVE_END); }};
  }
  std::map<u32, File> open_;
};
ArchiveFiles archiveFiles;
bool ArchivesOverlap(const Archive &a, const Archive &b) {
  if (a.path != b.path)
    return std::any_of(a.copies.begin(), a.copies.end(), [&](const std::string &x) {
      return x == b.path || std::find(b.copies.begin(), b.copies.end(), x) != b.copies.end();
    }) || std::find(b.copies.begin(), b.copies.end(), a.path) != b.copies.end();
  for (const auto &member : a.pack->members)
    if (b.pack->members.count(member.first))
      return true;
  return false;
}
bool Covers(const Archive &a, const Overlay &o) {
  const std::string path = Fold(o.path);
  return path == a.path || std::find(a.copies.begin(), a.copies.end(), path) != a.copies.end();
}
void CheckConflicts(bool resolve) {
  for (size_t i = 0; i < plans.size(); ++i)
    for (size_t j = i + 1; j < plans.size(); ++j) {
      auto &a = plans[i];
      auto &b = plans[j];
      bool overlap = false;
      for (const auto &x : a.writes)
        for (const auto &y : b.writes)
          overlap |= WritesOverlap(x, y, resolve);
      for (const auto &x : a.hooks)
        overlap |= std::find(b.hooks.begin(), b.hooks.end(), x) != b.hooks.end();
      overlap |= a.dialogLanguage >= 0 && b.dialogLanguage >= 0;
      for (const auto &x : a.overlays)
        for (const auto &y : b.overlays)
          overlap |= x.path == y.path;
      for (const auto &x : a.archives) {
        for (const auto &y : b.archives)
          overlap |= ArchivesOverlap(x, y);
        for (const auto &y : b.overlays)
          overlap |= Covers(x, y);
      }
      for (const auto &x : a.overlays)
        for (const auto &y : b.archives)
          overlap |= Covers(y, x);
      if (overlap) {
        a.status = b.status = "rejected";
        a.reason = "Conflicts with " + b.id;
        b.reason = "Conflicts with " + a.id;
      }
    }
}
void Apply(Plan &p) {
  rmod_context *raw = rmod_create();
  if (!raw)
    throw std::runtime_error("Cannot allocate mod context");
  const auto context = std::unique_ptr<rmod_context, void (*)(rmod_context *)>(
      raw, rmod_destroy);
  if (!rmod_bind_plan(raw, PspllrMods::Target, originalHash.c_str(),
                      binding.c_str()))
    throw std::runtime_error(rmod_error(raw));
  std::vector<rmod_patch> patches;
  std::vector<std::vector<u8>> before;
  std::vector<rmod_hook> hooks;
  for (auto &w : p.writes) {
    if (!Resolve(w.at, w.resolved))
      throw std::runtime_error("Mod address is unavailable");
    for (const auto &prior : changedRanges)
      if (w.resolved < prior.second &&
          prior.first < (u64)w.resolved + w.expected.size())
        throw std::runtime_error("Overlapping committed mod claims");
    patches.push_back({"ram", w.resolved, w.expected.data(),
                       w.replacement.data(), w.expected.size()});
    before.emplace_back(w.expected.size());
    if (!Read(nullptr, "ram", w.resolved, before.back().data(),
              before.back().size()))
      throw std::runtime_error("Invalid guest memory extent");
  }
  for (auto &h : p.hooks) {
    if (activeHooks.count(h))
      throw std::runtime_error("Overlapping hook claim");
    hooks.push_back({h.c_str()});
  }
  // Overlay guards and payloads are resolved before any guest mutation.
  std::map<std::string, std::shared_ptr<OverlayFile>> staged;
  for (const auto &o : p.overlays) {
    if (overlays.count(o.path) || staged.count(o.path))
      throw std::runtime_error("Overlapping overlay claim");
    std::vector<u8> original;
    const int result = pspFileSystem.ReadEntireFile(o.source, original, true);
    if (o.expectedHash == "absent"
            ? result >= 0
            : result < 0 || Hash(original) != o.expectedHash)
      throw std::runtime_error("Overlay original-content guard failed");
    auto f = std::make_shared<OverlayFile>();
    f->loader = std::make_unique<MemoryLoader>(o.path, o.replacement);
    f->file = std::make_unique<BlobFileSystem>(&pspFileSystem, f->loader.get(),
                                               o.path);
    staged[o.path] = std::move(f);
  }
  auto stagedArchives = archives;
  MountPlan(p, stagedArchives);
  for (const auto &a : p.archives) {
    size_t kept = 0;
    for (const auto &fault : stagedArchives.at(a.path)->view->faults)
      kept += a.pack->members.count(fault.first);
    if (kept)
      p.reason += std::to_string(kept) + " of " + std::to_string(a.pack->members.size()) + " members of " + a.source + " kept original. ";
  }
  pendingArchives = std::move(stagedArchives);
  pendingOverlays = overlays;
  for (auto &item : staged)
    pendingOverlays.emplace(item.first, std::move(item.second));
  changedRanges.reserve(changedRanges.size() + p.writes.size());
  p.fingerprint.resize(64);
  p.status.reserve(16);
  rmod_engine engine{nullptr, PspllrMods::Target, originalHash.c_str(), Begin,
                     Read,    WriteBytes,         InstallHook,          Finish};
  u8 fingerprint[32];
  const int result =
      rmod_apply(raw, patches.data(), patches.size(), hooks.data(),
                 hooks.size(), &engine, fingerprint);
  if (result < 0) {
    coreState = CORE_RUNTIME_ERROR;
    throw std::runtime_error("Mod rollback failed; guest execution stopped");
  }
  if (!result) {
    p.fingerprint.clear();
    p.status = "rejected";
    p.reason = rmod_error(raw);
    for (size_t i = 0; i < p.writes.size(); ++i) {
      std::vector<u8> after(before[i].size());
      p.rollbackClean &= Read(nullptr, "ram", p.writes[i].resolved,
                              after.data(), after.size()) &&
                         after == before[i];
    }
    if (!p.rollbackClean) {
      coreState = CORE_RUNTIME_ERROR;
      throw std::runtime_error("Mod rejection changed guest bytes");
    }
    return;
  }
  // Construction/validation has already succeeded; publication cannot fail.
  for (const auto &w : p.writes)
    changedRanges.emplace_back(w.resolved, w.resolved + (u32)w.expected.size());
  hasChangedCode = !changedRanges.empty();
  for (size_t i = 0; i < 32; ++i) {
    p.fingerprint[i * 2] = "0123456789abcdef"[fingerprint[i] >> 4];
    p.fingerprint[i * 2 + 1] = "0123456789abcdef"[fingerprint[i] & 15];
  }
  p.status = "applied";
  if (p.dialogLanguage >= 0)
    PspllrDialog::shownLanguage = p.dialogLanguage;
  blocks.clear();
}
void Poll(const char *phase) {
  if (!loaded)
    return;
  for (auto &p : plans)
    if (p.status == "pending" && p.phase == phase && Ready(p)) {
      try {
        Apply(p);
      } catch (const std::exception &e) {
        p.status = "rejected";
        p.reason = e.what();
      }
      std::fprintf(stderr, "PSPLLR mod %s: %s %s\n", p.id.c_str(),
                   p.status.c_str(), p.reason.c_str());
    }
}
} // namespace

void RegisterHook(const std::string &id, Hook callback) {
  if (id.empty() || !callback ||
      !RegisteredHooks().emplace(id, callback).second)
    throw std::runtime_error("Invalid/duplicate trusted mod hook");
}
const std::string &HookPackageRoot(const std::string &id) {
  static const std::string none;
  if (!activeHooks.count(id))
    return none;
  for (const auto &p : plans)
    if (p.status == "applied" &&
        std::find(p.hooks.begin(), p.hooks.end(), id) != p.hooks.end())
      return p.root;
  return none;
}
bool Configure(const std::string &path, const std::string &image,
               std::string &error) {
  try {
    plans.clear();
    blocks.clear();
    changedRanges.clear();
    overlays.clear();
    archives.clear();
    archiveFiles.Clear();
    PspllrDialog::shownLanguage = -1;
    activeHooks.clear();
    loaded = false;
    hasChangedCode = false;
    binding.clear();
    originalHash.clear();
    inputPaths.clear();
    PspllrMods::runtimePlanIdentity.clear();
    if (path.empty())
      return true;
    auto bytes = ReadFile(fs::u8path(path), 16 * 1024 * 1024);
    std::string text(bytes.begin(), bytes.end());
    if (text.find('\0') != std::string::npos ||
        text.find("\\u0000") != std::string::npos)
      throw std::runtime_error("Invalid plan text");
    JsonValue root;
    JsonAllocator allocator;
    char *end = nullptr;
    if (jsonParse(text.data(), &end, &root, allocator) != JSON_OK ||
        root.getTag() != JSON_OBJECT)
      throw std::runtime_error("Invalid mod plan JSON");
    CheckObjects(root);
    while (*end && std::isspace((unsigned char)*end))
      ++end;
    if (*end)
      throw std::runtime_error("Trailing plan data");
    if (Text(root, "schema") != "pspllr.mod-plan.v1" ||
        Text(root, "target") != PspllrMods::Target)
      throw std::runtime_error("Mod target mismatch");
    originalHash = ImageHash(image);
    if (originalHash != PSPLLR_INPUT_SHA256 ||
        originalHash != Text(root, "original_sha256"))
      throw std::runtime_error("Mod original-image identity mismatch");
    const auto *array = Member(root, "plans");
    if (!array || array->getTag() != JSON_ARRAY)
      throw std::runtime_error("Missing selected plans");
    RegisteredHooks().emplace("psp.frame-observer", ObserveFrame);
#if PSPLLR_ENABLE_VISUAL_REMIX
    // Without the adapter this hook is unknown, so an enabled remix package
    // is refused below like any other unknown trusted hook.
    RegisteredHooks().emplace(PspllrRemix::PluginId, &PspllrRemixHost::Hook);
#endif
    std::set<std::string> ids;
    size_t payloadBytes = 0, patchCount = 0;
    for (auto node : *array) {
      if (plans.size() >= 512)
        throw std::runtime_error("Too many selected plans");
      Plan p;
      p.id = Text(node->value, "id");
      p.phase = Text(node->value, "phase");
      if (!ids.insert(p.id).second || (p.phase != "boot" && p.phase != "frame"))
        throw std::runtime_error("Invalid plan identity/phase");
      p.root = Text(node->value, "package_root", true);
      if (Member(node->value, "package_root")) {
        std::error_code rootError;
        const auto root = fs::u8path(p.root);
        if (!root.is_absolute() || !fs::is_directory(root, rootError) ||
            rootError)
          throw std::runtime_error("Invalid trusted hook package root");
      }
      if (const auto *a = Member(node->value, "conditions")) {
        if (a->getTag() != JSON_ARRAY)
          throw std::runtime_error("Invalid conditions");
        for (auto n : *a) {
          Condition c;
          c.at = ReadAddress(n->value);
          c.nonzero = Member(n->value, "nonzero") &&
                      Member(n->value, "nonzero")->getTag() == JSON_TRUE;
          if (!c.nonzero)
            c.expected = Hex(Text(n->value, "expected"));
          if (c.expected.empty() && !c.nonzero)
            throw std::runtime_error("Empty condition");
          p.conditions.push_back(std::move(c));
        }
      }
      if (const auto *a = Member(node->value, "patches")) {
        if (a->getTag() != JSON_ARRAY)
          throw std::runtime_error("Invalid patches");
        for (auto n : *a) {
          Write w;
          w.space = Text(n->value, "space");
          if (w.space != "ram" && w.space != "image")
            throw std::runtime_error("Unknown PSP memory space");
          w.at = ReadAddress(n->value);
          w.expected = Hex(Text(n->value, "expected"));
          w.replacement = Hex(Text(n->value, "replacement"));
          if (w.expected.empty() || w.expected.size() != w.replacement.size())
            throw std::runtime_error("Invalid patch size");
          p.writes.push_back(std::move(w));
        }
      }
      if (const auto *a = Member(node->value, "hooks")) {
        if (a->getTag() != JSON_ARRAY)
          throw std::runtime_error("Invalid hooks");
        for (auto n : *a) {
          if (n->value.getTag() != JSON_STRING ||
              !RegisteredHooks().count(n->value.toString()))
            throw std::runtime_error("Unknown trusted mod hook");
          p.hooks.emplace_back(n->value.toString());
        }
      }
      if (const auto *a = Member(node->value, "overlays")) {
        if (a->getTag() != JSON_ARRAY)
          throw std::runtime_error("Invalid overlays");
        for (auto n : *a) {
          Overlay o;
          o.source = Text(n->value, "path");
          o.path = VirtualPath(o.source);
          o.expectedHash = Text(n->value, "expected_sha256");
          if (o.expectedHash != "absent" && Hex(o.expectedHash).size() != 32)
            throw std::runtime_error("Invalid overlay guard");
          o.replacement = Resource(path, n->value);
          p.overlays.push_back(std::move(o));
        }
      }
      if (Member(node->value, "dialog_language")) {
        const u32 language = Number(node->value, "dialog_language");
        if (language >= (u32)PspllrDialog::LANGUAGES)
          throw std::runtime_error("Unknown dialog language");
        p.dialogLanguage = (int)language;
      }
      if (const auto *a = Member(node->value, "archives")) {
        // The title keeps the index it read first, so an archive cannot change under it later.
        if (a->getTag() != JSON_ARRAY || p.phase != "boot")
          throw std::runtime_error("Invalid archives");
        for (auto n : *a) {
          Archive archive;
          archive.source = Text(n->value, "path");
          archive.path = Fold(VirtualPath(archive.source));
          if (Text(n->value, "format") != "cpk")
            throw std::runtime_error("Unknown archive format");
          if (const auto *copies = Member(n->value, "copies")) {
            if (copies->getTag() != JSON_ARRAY)
              throw std::runtime_error("Invalid archive copies");
            for (auto copy : *copies) {
              if (copy->value.getTag() != JSON_STRING)
                throw std::runtime_error("Invalid archive copies");
              archive.copies.push_back(Fold(VirtualPath(copy->value.toString())));
            }
          }
          std::sort(archive.copies.begin(), archive.copies.end());
          auto data = Resource(path, n->value);
          archive.hash = Hash(data);
          payloadBytes += data.size();
          archive.pack = std::make_shared<const PspllrArchive::Pack>(std::move(data));
          if (archive.pack->image != originalHash)
            throw std::runtime_error("Archive pack is for another image");
          for (const auto &other : p.archives)
            if (other.path == archive.path || ArchivesOverlap(other, archive))
              throw std::runtime_error("Archive named twice");
          for (const auto &o : p.overlays)
            if (Covers(archive, o))
              throw std::runtime_error("Archive is also an overlay");
          p.archives.push_back(std::move(archive));
        }
      }
      patchCount += p.writes.size();
      for (const auto &o : p.overlays)
        payloadBytes += o.replacement.size();
      if (patchCount > 4096 || payloadBytes > MaxBytes)
        throw std::runtime_error("Selected mod plan resource limit");
      plans.push_back(std::move(p));
    }
    std::sort(plans.begin(), plans.end(),
              [](const Plan &a, const Plan &b) { return a.id < b.id; });
    for (auto &p : plans) {
      std::sort(
          p.writes.begin(), p.writes.end(), [](const Write &a, const Write &b) {
            return std::tie(a.space, a.at.base, a.at.offset, a.at.indirect) <
                   std::tie(b.space, b.at.base, b.at.offset, b.at.indirect);
          });
      std::sort(p.conditions.begin(), p.conditions.end(),
                [](const Condition &a, const Condition &b) {
                  return std::tie(a.at.base, a.at.offset, a.at.indirect,
                                  a.nonzero, a.expected) <
                         std::tie(b.at.base, b.at.offset, b.at.indirect,
                                  b.nonzero, b.expected);
                });
      std::sort(p.hooks.begin(), p.hooks.end());
      std::sort(
          p.overlays.begin(), p.overlays.end(),
          [](const Overlay &a, const Overlay &b) { return a.path < b.path; });
      std::sort(
          p.archives.begin(), p.archives.end(),
          [](const Archive &a, const Archive &b) { return a.path < b.path; });
    }
    CheckConflicts(false);
    std::ostringstream canonical;
    canonical << PspllrMods::JSONString(originalHash)
              << PspllrMods::JSONString(PspllrMods::Target);
    for (auto &p : plans) {
      canonical << PspllrMods::JSONString(p.id)
                << PspllrMods::JSONString(p.phase);
      for (const auto &c : p.conditions)
        canonical << c.at.base << ':' << c.at.offset << ':' << c.at.indirect
                  << ':' << c.nonzero << ':'
                  << Hex(c.expected.data(), c.expected.size()) << ';';
      for (const auto &w : p.writes)
        canonical << PspllrMods::JSONString(w.space) << w.at.base << ':'
                  << w.at.offset << ':' << w.at.indirect << ':'
                  << Hex(w.expected.data(), w.expected.size()) << ':'
                  << Hex(w.replacement.data(), w.replacement.size()) << ';';
      for (const auto &h : p.hooks)
        canonical << PspllrMods::JSONString(h);
      for (const auto &o : p.overlays)
        canonical << PspllrMods::JSONString(o.path)
                  << PspllrMods::JSONString(o.expectedHash)
                  << Hash(o.replacement);
      if (p.dialogLanguage >= 0)
        canonical << "dialogs" << p.dialogLanguage << ';';
      for (const auto &a : p.archives) {
        canonical << "archive" << PspllrMods::JSONString(a.path) << a.hash;
        for (const auto &copy : a.copies)
          canonical << PspllrMods::JSONString(copy);
      }
    }
    const auto textBinding = canonical.str();
    binding = Hash(std::vector<u8>(textBinding.begin(), textBinding.end()));
    PspllrMods::runtimePlanIdentity = binding;
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
void BootLoaded() {
  if (loaded) {
    blocks.clear();
    changedRanges.clear();
    overlays.clear();
    archives.clear();
    archiveFiles.Clear();
    PspllrDialog::shownLanguage = -1;
    activeHooks.clear();
    hasChangedCode = false;
    for (auto &p : plans) {
      p.status = "pending";
      p.reason.clear();
      p.fingerprint.clear();
      p.rollbackClean = true;
    }
  }
  loaded = true;
  CheckConflicts(true);
  Poll("boot");
}
const std::vector<std::string> &InputPaths() { return inputPaths; }
void Frame() {
  Poll("frame");
  for (const auto &id : activeHooks) {
    RegisteredHooks().at(id)();
    ++hookCalls;
  }
}
bool InPatchedIR() { return inIR; }
void Interpreted(u32 pc, bool fromIR) {
  const u32 physical = pc & 0x3fffffffu;
  if (physical >= 0x08000000u && physical < 0x0a000000u)
    ++fallbackPages[(physical - 0x08000000u) >> 12];
  else
    ++fallbackOutside;
  if (fromIR || Touches(pc))
    ++patchedFallbacks;
}
bool TryPatchedIR(MIPSState *mips) {
  if (changedRanges.empty() || !Touches(mips->pc) || mips->inDelaySlot ||
      mips->IsMediaEngine() || g_breakpoints.HasBreakPoints() ||
      g_breakpoints.HasMemChecks() || g_breakpoints.GetRegBreakpointMask())
    return false;
  // The dispatcher entered with guest rounding. Compile using host rounding,
  // then re-establish guest rounding before returning to generated code.
  struct GuestRounding {
    MIPSState *mips;
    ~GuestRounding() { ApplyHostRoundingMode(mips); }
  } guestRounding{mips};
  RestoreHostRoundingMode();
  const u32 pc = mips->pc;
  auto it = blocks.find(pc);
  if (it != blocks.end() &&
      (it->second.rounding != (mips->fcr31 & 0x01000003u) ||
       !Memory::IsValidRange(pc, (u32)it->second.words.size()) ||
       std::memcmp(Memory::GetPointerUnchecked(pc), it->second.words.data(),
                   it->second.words.size()))) {
    blocks.erase(it);
    it = blocks.end();
    ++irRecompiles;
  }
  if (it == blocks.end()) {
    InitIR();
    MIPSComp::IRFrontend frontend(false);
    frontend.SetAddressSpace(mips->space);
    frontend.UpdateFCR31(mips->fcr31);
    IROptions options{};
    options.optimizeForInterpreter = true;
    options.continueBranches = IR_CONTINUE_BRANCHES;
    options.preferVec4 = true;
    options.vfpuMultiDot = true;
    options.moreVec4Ops = true;
    frontend.SetOptions(options);
    IRBlock b;
    u32 size = 0;
    frontend.DoJit(pc, b.code, size, 1);
    b.rounding = mips->fcr31 & 0x01000003u;
    if (b.code.empty() || !size || size > 1024 * 1024 ||
        !Memory::IsValidRange(pc, size))
      return false;
    b.words.assign(Memory::GetPointerUnchecked(pc),
                   Memory::GetPointerUnchecked(pc) + size);
    irWordsCompiled += size / 4;
    if (blocks.size() >= 4096)
      blocks.clear();
    it = blocks.emplace(pc, std::move(b)).first;
  }
  struct Scope {
    Scope() { inIR = true; }
    ~Scope() { inIR = false; }
  } scope;
  ApplyHostRoundingMode(mips);
  mips->pc = IRInterpret(mips, it->second.code.data());
  ++irBlocks;
  return true;
}
std::string ReportJSON() {
  std::ostringstream out;
  out << "{\"schema\":\"pspllr.mod-report.v1\",\"patchedCodeAvailableTier\":"
         "\"cached-ir-block\",\"patchedCodeTier\":\""
      << (irBlocks ? (patchedFallbacks ? "cached-ir-block+counted-interpreter"
                                       : "cached-ir-block")
                   : (patchedFallbacks ? "counted-interpreter" : "none"))
      << "\",\"patchedIRBlocks\":" << irBlocks
      << ",\"patchedIRGuestWordsCompiled\":" << irWordsCompiled
      << ",\"patchedIRRecompiles\":" << irRecompiles
      << ",\"patchedInterpreterInstructions\":" << patchedFallbacks
      << ",\"hookCalls\":" << hookCalls
      << ",\"frameObservations\":" << frameObservations << ",\"plans\":[";
  bool comma = false;
  for (const auto &p : plans) {
    if (comma)
      out << ',';
    comma = true;
    out << "{\"id\":" << PspllrMods::JSONString(p.id)
        << ",\"status\":" << PspllrMods::JSONString(p.status)
        << ",\"reason\":" << PspllrMods::JSONString(p.reason)
        << ",\"fingerprint\":" << PspllrMods::JSONString(p.fingerprint)
        << ",\"rollbackClean\":" << (p.rollbackClean ? "true" : "false") << '}';
  }
  out << "],\"dialogLanguage\":" << PspllrDialog::shownLanguage << ",\"archives\":[";
  comma = false;
  for (const auto &item : archives) {
    const auto &m = *item.second;
    size_t members = 0;
    for (const auto &pack : m.packs)
      members += pack->members.size();
    if (comma)
      out << ',';
    comma = true;
    out << "{\"path\":" << PspllrMods::JSONString(m.source)
        << ",\"members\":" << members << ",\"edited\":" << m.view->edited
        << ",\"keptOriginal\":" << m.view->faults.size()
        << ",\"originalBytes\":" << m.view->baseSize
        << ",\"servedBytes\":" << m.view->size << ",\"checkMs\":" << m.checkMs
        << ",\"reads\":" << m.reads << ",\"readBytes\":" << m.bytes
        << ",\"readFaults\":" << m.readFaults
        << ",\"copyIndexWritesRestored\":" << m.restored
        << ",\"copyBytesDropped\":" << m.dropped << ",\"firstFaults\":[";
    for (size_t i = 0; i < m.view->faults.size() && i < 8; ++i)
      out << (i ? "," : "") << PspllrMods::JSONString(m.view->faults[i].first + ": " + m.view->faults[i].second);
    out << "]}";
  }
  out << "],\"fallbackAttemptsByPage\":[";
  comma = false;
  for (size_t i = 0; i < fallbackPages.size(); ++i)
    if (fallbackPages[i]) {
      if (comma) out << ',';
      comma = true;
      out << "{\"page\":" << (0x08000000u + (u32)i * 4096)
          << ",\"attempts\":" << fallbackPages[i] << '}';
    }
  out << "],\"fallbackAttemptsOutsideRAM\":" << fallbackOutside
      << ",\"frameStages\":" << PspllrPathReport::frameRecord.JSON() << '}';
  return out.str();
}
bool OpenOverlay(MetaFileSystem *allocator, const std::string &path, int access,
                 int &result) {
  if (!archives.empty())
    if (auto mounted = FindArchive(path)) {
      auto *system = SystemOf(path);
      if (!system)
        return false;
      result = archiveFiles.Open(system, path, access, std::move(mounted));
      return true;
    }
  if (overlays.empty())
    return false;
  const auto it = overlays.find(VirtualPath(path));
  if (it == overlays.end())
    return false;
  auto &f = *it->second;
  if (!f.file)
    f.file = std::make_unique<BlobFileSystem>(allocator, f.loader.get(), path);
  result = f.file->OpenFile(path, (FileAccess)access);
  return true;
}
bool OverlayInfo(const std::string &path, PSPFileInfo &info) {
  if (!archives.empty())
    if (const auto mounted = FindArchive(path)) {
      auto *system = SystemOf(path);
      if (!system)
        return false;
      info = system->GetFileInfo(path.substr(path.find(':') + 1));
      if (info.exists && info.type == FILETYPE_NORMAL)
        info.size = (s64)PspllrArchive::SeenSize(*mounted->view, (u64)info.size);
      return true;
    }
  if (overlays.empty())
    return false;
  const auto it = overlays.find(VirtualPath(path));
  if (it == overlays.end())
    return false;
  info = PSPFileInfo{};
  info.name = path.substr(path.find_last_of('/') + 1);
  info.size = it->second->loader->FileSize();
  info.access = 0444;
  info.exists = true;
  info.type = FILETYPE_NORMAL;
  return true;
}
IFileSystem *OverlayOwner(u32 handle) {
  if (archiveFiles.OwnsHandle(handle))
    return &archiveFiles;
  for (auto &item : overlays)
    if (item.second->file && item.second->file->OwnsHandle(handle))
      return item.second->file.get();
  return nullptr;
}
void OverlayListing(const std::string &path,
                    std::vector<PSPFileInfo> &entries) {
  if (!archives.empty()) {
    const std::string folder = path.back() == '/' ? path : path + '/';
    for (auto &entry : entries)
      if (entry.type == FILETYPE_NORMAL)
        if (const auto mounted = FindArchive(folder + entry.name))
          entry.size = (s64)PspllrArchive::SeenSize(*mounted->view, (u64)entry.size);
  }
  if (overlays.empty())
    return;
  std::string prefix = VirtualPath(path);
  if (prefix.back() != '/')
    prefix += '/';
  for (const auto &item : overlays)
    if (item.first.rfind(prefix, 0) == 0 &&
        item.first.find('/', prefix.size()) == std::string::npos) {
      PSPFileInfo info;
      OverlayInfo(item.first, info);
      const auto at = std::find_if(
          entries.begin(), entries.end(),
          [&](const PSPFileInfo &e) { return e.name == info.name; });
      if (at == entries.end())
        entries.push_back(info);
      else
        *at = info;
    }
}
void DoState(PointerWrap &p) {
  auto section = p.Section("PspllrModPlan", 1, 1);
  if (!section) {
    p.SetError(p.ERROR_FAILURE);
    return;
  }
  std::string identity = binding;
  Do(p, identity);
  if (identity != binding) {
    p.SetError(p.ERROR_FAILURE);
    return;
  }
  Do(p, loaded);
  if (p.mode == p.MODE_READ) {
    changedRanges.clear();
    activeHooks.clear();
    overlays.clear();
    PspllrDialog::shownLanguage = -1;
  }
  bool hasArchives = false;
  for (auto &plan : plans) {
    Do(p, plan.status);
    Do(p, plan.reason);
    Do(p, plan.fingerprint);
    if (plan.status != "pending" && plan.status != "applied" &&
        plan.status != "rejected") {
      p.SetError(p.ERROR_FAILURE);
      return;
    }
    for (auto &w : plan.writes) {
      Do(p, w.resolved);
      if (p.mode == p.MODE_READ && plan.status == "applied") {
        if (!Memory::IsValidRange(w.resolved, (u32)w.expected.size())) {
          p.SetError(p.ERROR_FAILURE);
          return;
        }
        changedRanges.emplace_back(w.resolved,
                                   w.resolved + (u32)w.expected.size());
      }
    }
    if (plan.status == "applied") {
      if (p.mode == p.MODE_READ)
        activeHooks.insert(plan.hooks.begin(), plan.hooks.end());
      if (p.mode == p.MODE_READ && plan.dialogLanguage >= 0)
        PspllrDialog::shownLanguage = plan.dialogLanguage;
      for (const auto &o : plan.overlays) {
        if (p.mode == p.MODE_READ) {
          auto f = std::make_shared<OverlayFile>();
          f->loader = std::make_unique<MemoryLoader>(o.path, o.replacement);
          f->file = std::make_unique<BlobFileSystem>(&pspFileSystem,
                                                     f->loader.get(), o.path);
          overlays[o.path] = std::move(f);
        }
        overlays.at(o.path)->file->DoState(p);
      }
    }
    hasArchives |= !plan.archives.empty();
  }
  if (hasArchives) {
    if (p.mode == p.MODE_READ) {
      // The archives depend on the disc and the plans alone, both the same as when the state was
      // written, so those of this run serve; only a run that never applied them makes them here.
      std::map<std::string, std::shared_ptr<Mounted>> wanted;
      try {
        for (const auto &plan : plans)
          if (plan.status == "applied")
            for (const auto &a : plan.archives) {
              const auto known = archives.find(a.path);
              if (known != archives.end() && std::count(known->second->packs.begin(), known->second->packs.end(), a.pack))
                wanted[a.path] = known->second;
              else {
                MountPlan(plan, archives);
                wanted[a.path] = archives.at(a.path);
              }
            }
      } catch (const std::exception &e) {
        std::fprintf(stderr, "PSPLLR archive state: %s\n", e.what());
        p.SetError(p.ERROR_FAILURE);
        return;
      }
      archives.swap(wanted);
    }
    archiveFiles.DoState(p);
  }
  if (p.mode == p.MODE_READ) {
    blocks.clear();
    hasChangedCode = !changedRanges.empty();
  }
}
} // namespace PspllrModPlan
