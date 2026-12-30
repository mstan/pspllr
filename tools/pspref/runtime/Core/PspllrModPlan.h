// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Common/CommonTypes.h"
#include <cstdint>
#include <string>
#include <vector>
class MIPSState;
class IFileSystem;
class MetaFileSystem;
class PointerWrap;
struct PSPFileInfo;
namespace PspllrModPlan {
// Configure before the CPU starts; all mutation/installation runs at CPU-owned
// observation boundaries. The original input is only opened for reading.
bool Configure(const std::string &planFile, const std::string &originalImage,
               std::string &error);
const std::vector<std::string> &InputPaths();
void BootLoaded();
void Frame();
using Hook = void (*)();
void RegisterHook(const std::string &id, Hook callback);
// Data folder of the applied plan that names this active hook, as resolved by
// the launcher ("package_root" in the selected plan); empty when it has none.
const std::string &HookPackageRoot(const std::string &id);
bool TryPatchedIR(MIPSState *mips);
extern bool hasChangedCode;
void Interpreted(u32 pc, bool fromIR);
bool InPatchedIR();
std::string ReportJSON();
// Uses the same mounted filesystem's normalized path, with memory-backed file
// handles. The source ISO and original host assets remain read-only.
bool OpenOverlay(MetaFileSystem *, const std::string &path, int access,
                 int &result);
bool OverlayInfo(const std::string &path, PSPFileInfo &info);
IFileSystem *OverlayOwner(u32 handle);
void OverlayListing(const std::string &path, std::vector<PSPFileInfo> &entries);
void DoState(PointerWrap &p);
} // namespace PspllrModPlan
