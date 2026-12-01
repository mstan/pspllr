// SPDX-License-Identifier: GPL-3.0-only
// Optional consumer hook bodies. Mechanism and call sites stay in the engine.
#pragma once
#include <string>
#include "Core/PspllrBuildConfig.h"
#if PSPLLR_HAS_TITLE_HOOKS
#include "Core/PspllrConsumerHooks.h"
#else
namespace PspllrTitleHooks {
inline bool AdmitImage(const std::string &, std::string &) { return true; }
template<class Decoder, class Source, class Position>
inline void Decoded(Decoder *, Source, int, Position, int) {}
template<class Writer> inline void Report(Writer &) {}
}
#endif
