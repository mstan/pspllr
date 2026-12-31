// SPDX-License-Identifier: GPL-3.0-only
// When the game window holds the mouse for a title's camera (docs/STICK-CAMERA.md), without any system
// call: the host reports what happens, asks Captured() and moves its pointer accordingly. The window and
// the title may be on different threads.
#pragma once
#include <cstdint>
#include <mutex>
namespace PspllrInput {
class MouseLook {
    mutable std::recursive_mutex mutex_;
    using Lock = std::lock_guard<std::recursive_mutex>;
    bool enabled_ = false, focused_ = false, dialog_ = false, wanted_ = false;
    int x_ = 0, y_ = 0;
    std::uint64_t last_ = 0;
public:
    // Movement is taken once per frame. After a longer gap (a pause) it is old and would swing the camera.
    static constexpr std::uint64_t kStaleMs = 250;

    // The title has a stick camera, and the player has it and the mouse on.
    void Enable(bool on) { Lock lock(mutex_); enabled_ = on; if (!on) Release(); }
    // A lost focus lets go for good: the player clicks again.
    void Focus(bool on) { Lock lock(mutex_); focused_ = on; if (!on) Release(); }
    // A system dialog or the on-screen keyboard only borrows the pointer: the mouse turns again after it.
    void Dialog(bool up) { Lock lock(mutex_); dialog_ = up; if (up) x_ = y_ = 0; }
    void Click() { Lock lock(mutex_); if (enabled_ && focused_ && !dialog_) wanted_ = true; }
    // Not while a dialog is up, which may read the key itself.
    void Toggle() { Lock lock(mutex_); if (dialog_) return; if (wanted_) Release(); else Click(); }
    // True when there was something to let go; the key then did its work.
    bool Release() { Lock lock(mutex_); const bool was = wanted_; wanted_ = false; x_ = y_ = 0; return was; }
    bool Captured() const { Lock lock(mutex_); return enabled_ && focused_ && wanted_ && !dialog_; }
    // Mouse counts since the last report: positive X is right, positive Y is down.
    void Move(int x, int y) { Lock lock(mutex_); if (Captured()) { x_ += x; y_ += y; } }
    // Hands over what came together since the last call. False when there is nothing to hand over.
    bool Take(std::uint64_t now, int &x, int &y) {
        Lock lock(mutex_);
        const bool stale = now - last_ > kStaleMs;
        last_ = now;
        x = stale ? 0 : x_; y = stale ? 0 : y_;
        x_ = y_ = 0;
        return x || y;
    }
};

// Movement sent through the debugger. It takes a real mouse's route behind a click, for unattended
// sessions, which read no device and have no focus.
class ScriptedMouse {
    std::mutex mutex_;
    MouseLook look_;
    int x_ = 0, y_ = 0;
public:
    void Send(int x, int y) { std::lock_guard<std::mutex> lock(mutex_); x_ += x; y_ += y; }
    bool Read(bool enabled, bool dialog, int &x, int &y) {
        std::lock_guard<std::mutex> lock(mutex_);
        look_.Enable(enabled); look_.Focus(true); look_.Dialog(dialog); look_.Click();
        look_.Move(x_, y_);
        x_ = y_ = 0;
        return look_.Take(0, x, y);
    }
};
}
