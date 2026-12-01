// SPDX-License-Identifier: GPL-3.0-only
// Optional consumer hook bodies. Mechanism and call sites stay in the engine.
#pragma once
#include <string>
#include "Common/CommonTypes.h"
#include "Core/PspllrBuildConfig.h"
class VertexDecoder;
namespace json { class JsonWriter; }
namespace PspllrTitleHooks {
#if PSPLLR_HAS_TITLE_HOOKS
bool AdmitImage(const std::string &, std::string &);
void Decoded(const VertexDecoder *, const u8 *, int, u8 *, int);
void Report(json::JsonWriter &);
#else
inline bool AdmitImage(const std::string &, std::string &) { return true; }
inline void Decoded(const VertexDecoder *, const u8 *, int, u8 *, int) {}
inline void Report(json::JsonWriter &) {}
#endif
}
