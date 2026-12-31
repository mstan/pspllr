// SPDX-License-Identifier: GPL-3.0-only
// The second stick turns a title's own camera (docs/STICK-CAMERA.md). The PSP has one stick, so nothing
// is read or delivered unless the title declares such a camera and the player has it on.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace PspllrStickCamera {
// The player's choice, set from the session before the title starts and fixed for its run.
struct Settings {
    bool on = false;
    float right = 0.0f, up = 0.0f;  // Share of the title's own step at full deflection; negative is inverted.
};
inline Settings settings;

// The title's own turn, from its data file. Steps, limits and the options' reverse bytes are read where
// the title keeps them, so a mod that changes them changes the stick with them.
struct Axis { std::uint32_t field, step, reverse; float direction; };
struct Rule {
    std::uint32_t busy;             // Byte of the camera that is not 0 while the title turns it by itself.
    Axis turn, tilt;
    std::uint32_t low, high;        // Limits of the tilt.
};

// The centre of a stick byte is 128, not the middle of its range.
inline float Deflection(float value) { return std::fabs(value) < 0.01f ? 0.0f : value; }

// One update of the title's camera with the stick at right/up. True when the player moved it, also
// against a limit, as the title treats its own buttons.
template <class Memory>
bool Turn(Memory &&memory, std::uint32_t camera, const Rule &rule, float right, float up) {
    if (right == 0.0f && up == 0.0f) return false;
    for (std::uint32_t address : {camera + rule.turn.field, camera + rule.tilt.field, rule.turn.step, rule.tilt.step, rule.low, rule.high})
        if ((address & 3) || !memory.Valid(address, 4)) return false;
    for (std::uint32_t address : {camera + rule.busy, rule.turn.reverse, rule.tilt.reverse})
        if (!memory.Valid(address, 1)) return false;
    const auto step = [&](const Axis &axis, float amount) {
        return amount * axis.direction * (memory.Byte(axis.reverse) ? -1.0f : 1.0f) * memory.Float(axis.step);
    };
    const float turn = step(rule.turn, right), tilt = step(rule.tilt, up);
    if (!std::isfinite(turn) || !std::isfinite(tilt)) return false;
    if (turn != 0.0f && !memory.Byte(camera + rule.busy)) {
        constexpr float half = 3.14159274f, whole = 6.28318548f;
        float angle = memory.Float(camera + rule.turn.field) + turn;
        if (angle > half) angle -= whole;
        if (angle < -half) angle += whole;
        memory.Set(camera + rule.turn.field, angle);
    }
    const float angle = memory.Float(camera + rule.tilt.field), low = memory.Float(rule.low), high = memory.Float(rule.high);
    if (tilt > 0.0f && angle < high) memory.Set(camera + rule.tilt.field, std::min(angle + tilt, high));
    if (tilt < 0.0f && angle > low) memory.Set(camera + rule.tilt.field, std::max(angle + tilt, low));
    return true;
}
}
