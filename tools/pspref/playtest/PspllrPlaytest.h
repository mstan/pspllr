// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <string>
namespace PspllrPlaytest {
bool Configure(const std::string &session, const std::string &executable,
 const std::string &image, const std::string &settings, const std::string &memstick,
 const std::string &nand, const std::string &mode, const std::string &record,
 const std::string &replay, const std::string &result, bool candidate,
 const std::string &cpuReport,const std::string &entryReport,const std::string &sessionFile);
void Start();
void Frame();
// Owned host/CPU frame thread only. Prepare drives the recorded real client
// resize; Commit checks the validated consumed drawable before title input.
bool PreparePresentation();
bool CommitPresentation(int width,int height);
void Ctrl(uint32_t buttons, const uint8_t analog[2][2], uint64_t us);
void Discontinuity();
// CPU-thread SaveState boundary. Never hold replayMutex while serializing.
bool BeginStateRead();
void EndStateRead(bool success);
int Finish(int hostResult);
bool Active();
bool Replaying();
void Error(const char *reason);
const char *Indicator();
}
