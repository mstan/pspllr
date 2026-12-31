// SPDX-License-Identifier: GPL-3.0-only
// The second stick and the mouse turn a title's own camera (docs/STICK-CAMERA.md). The PSP has neither, so
// nothing is read or delivered unless the title declares such a camera and the player has it on.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace PspllrStickCamera {
// The player's choice, set from the session before the title starts and fixed for its run.
struct Settings {
    bool on = false;
    float right = 0.0f, up = 0.0f;  // Share of the title's own step at full deflection; negative is inverted.
    bool mouse = false;             // The mouse turns it too, with the same two factors.
};
inline Settings settings;

// Radians per mouse count at a factor of 1: a full circle is about 3,100 counts, 10 cm at 800 counts an inch.
inline constexpr float kMouseTurn = 0.002f;

// Mouse movement on its way to the camera. A stick says how fast, a mouse says how far: every count must
// turn the camera once, however often the title updates it. So movement becomes guest input at the
// controller sample, where a recording can hold or replace it, and waits there for the next update.
class Look {
    std::int32_t host_[2]{}, title_[2]{};
    unsigned waited_ = 0;
public:
    static constexpr int kPart = 32767;         // The most one sample carries, what a recording's event holds.
    static constexpr unsigned kPatience = 4;    // Samples between two updates at 15 a second.
    // Set by the recorder of a build that has one: keeps the sample's movement, or puts the recorded one there.
    void (*recorder)(std::int16_t (&part)[2], std::uint64_t time) = nullptr;

    // From the host: positive X is right, positive Y is up.
    void Add(int x, int y) {
        const int amount[2] = {x, y};
        for (int i = 0; i < 2; ++i) host_[i] = std::clamp(host_[i] + std::clamp(amount[i], -kPart, kPart), -kPart, kPart);
    }
    void Sample(std::uint64_t time) {
        std::int16_t part[2];
        for (int i = 0; i < 2; ++i) { part[i] = std::int16_t(host_[i]); host_[i] = 0; }
        if (recorder) recorder(part, time);
        // A title that does not let the player turn the camera now does not come for it. It must not
        // swing round later by all the movement of a menu or a scene.
        if (waited_ < kPatience) ++waited_;
        else title_[0] = title_[1] = 0;
        for (int i = 0; i < 2; ++i) title_[i] = std::clamp(title_[i] + part[i], -kPart, kPart);
    }
    void Take(int &x, int &y) {
        x = title_[0]; y = title_[1];
        title_[0] = title_[1] = 0;
        waited_ = 0;
    }
    void Reset() { host_[0] = host_[1] = title_[0] = title_[1] = 0; waited_ = 0; }
};
inline Look look;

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

// One update of the title's camera with the stick at right/up and the mouse's share as an angle. True when
// the player moved it, also against a limit, as the title treats its own buttons.
template <class Memory>
bool Turn(Memory &&memory, std::uint32_t camera, const Rule &rule, float right, float up, float mouseRight = 0.0f, float mouseUp = 0.0f) {
    if (right == 0.0f && up == 0.0f && mouseRight == 0.0f && mouseUp == 0.0f) return false;
    for (std::uint32_t address : {camera + rule.turn.field, camera + rule.tilt.field, rule.turn.step, rule.tilt.step, rule.low, rule.high})
        if ((address & 3) || !memory.Valid(address, 4)) return false;
    for (std::uint32_t address : {camera + rule.busy, rule.turn.reverse, rule.tilt.reverse})
        if (!memory.Valid(address, 1)) return false;
    // The mouse has its own size and takes only the direction from the title's step.
    const auto step = [&](const Axis &axis, float amount, float angle) {
        const float own = memory.Float(axis.step), way = axis.direction * (memory.Byte(axis.reverse) ? -1.0f : 1.0f);
        return way * (amount * own + (own < 0.0f ? -angle : own > 0.0f ? angle : own * angle));
    };
    const float turn = step(rule.turn, right, mouseRight), tilt = step(rule.tilt, up, mouseUp);
    if (!std::isfinite(turn) || !std::isfinite(tilt)) return false;
    if (turn != 0.0f && !memory.Byte(camera + rule.busy)) {
        constexpr float half = 3.14159274f, whole = 6.28318548f;
        float angle = memory.Float(camera + rule.turn.field) + std::remainder(turn, whole);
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
