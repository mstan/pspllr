// SPDX-License-Identifier: GPL-3.0-only
// When the window holds the mouse, and how its movement comes to the title's camera.
#include "Core/PspllrStickCamera.h"
#include "headless/PspllrMouseLook.h"
#include <cstdio>
#include <cstdlib>
static void Check(bool ok, int line) { if (!ok) { std::printf("mouse_look_contract.cpp:%d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)
using PspllrInput::MouseLook;

static void Capture() {
    int x, y;
    MouseLook m;
    // Off, out of focus or not clicked: nothing is held.
    m.Focus(true); m.Click(); CHECK(!m.Captured());
    m.Enable(true); CHECK(!m.Captured());
    m.Focus(false); m.Click(); m.Focus(true); CHECK(!m.Captured());
    m.Move(5, 5); m.Click(); CHECK(m.Captured());
    m.Take(0, x, y); CHECK(!x && !y);  // From before the click.
    m.Move(5, -3); m.Move(1, 1); CHECK(m.Take(16, x, y) && x == 6 && y == -2 && !m.Take(32, x, y));
    // Escape lets go, once.
    m.Move(5, 5); CHECK(m.Release() && !m.Captured() && !m.Release() && !m.Take(48, x, y));
    m.Toggle(); CHECK(m.Captured()); m.Toggle(); CHECK(!m.Captured());
    // A lost focus lets go for good.
    m.Click(); m.Focus(false); CHECK(!m.Captured()); m.Focus(true); CHECK(!m.Captured());
    // A dialog borrows the pointer. A click or the key in it takes nothing.
    m.Click(); m.Move(5, 5); m.Dialog(true); m.Move(7, 7); m.Toggle();
    CHECK(!m.Captured() && !m.Take(64, x, y));
    m.Dialog(false); CHECK(m.Captured() && !m.Take(80, x, y));
    m.Release(); m.Dialog(true); m.Click(); m.Toggle(); m.Dialog(false); CHECK(!m.Captured());
    // Movement from a pause is old. Switching off lets go.
    m.Click(); m.Take(100, x, y); m.Move(400, 0); CHECK(!m.Take(100 + MouseLook::kStaleMs + 1, x, y));
    m.Move(4, 0); CHECK(m.Take(110 + MouseLook::kStaleMs, x, y) && x == 4);
    m.Enable(false); CHECK(!m.Captured()); m.Enable(true); CHECK(!m.Captured());

    PspllrInput::ScriptedMouse s;
    s.Send(3, 4); s.Send(1, 0); CHECK(s.Read(true, false, x, y) && x == 4 && y == 4 && !s.Read(true, false, x, y));
    s.Send(3, 4); CHECK(!s.Read(false, false, x, y) && !s.Read(true, false, x, y));
    s.Send(3, 4); CHECK(!s.Read(true, true, x, y) && !s.Read(true, false, x, y));
}

static std::int16_t kept[2];
static void Movement() {
    PspllrStickCamera::Look look;
    int x, y;
    const auto take = [&] { look.Take(x, y); return x || y; };
    // Host movement is guest input only from the sample on, and turns the camera once.
    look.Add(10, -4); CHECK(!take());
    look.Sample(1); CHECK(take() && x == 10 && y == -4 && !take());
    // A title that updates every second or fourth sample gets all of it.
    for (int n : {2, 4}) {
        for (int i = 0; i < n; ++i) { look.Add(3, 1); look.Sample(i); }
        CHECK(take() && x == 3 * n && y == n);
    }
    // A title that does not come for it, in a menu, gets only the last sample's movement later.
    for (int i = 0; i < 100; ++i) { look.Add(3, 1); look.Sample(i); }
    CHECK(take() && x == 3 && y == 1);
    look.Add(100, 0); look.Sample(1);
    for (unsigned i = 0; i < PspllrStickCamera::Look::kPatience; ++i) look.Sample(i);
    CHECK(!take());
    // No amount leaves the range a recording holds.
    for (int i = 0; i < 9; ++i) look.Add(1 << 30, -(1 << 30));
    look.recorder = [](std::int16_t (&part)[2], std::uint64_t) { kept[0] = part[0]; kept[1] = part[1]; };
    look.Sample(1); CHECK(kept[0] == 32767 && kept[1] == -32767 && take() && x == 32767 && y == -32767);
    // A replay's movement takes the place of the host's.
    look.recorder = [](std::int16_t (&part)[2], std::uint64_t) { part[0] = 7; part[1] = -7; };
    look.Add(500, 500); look.Sample(1); CHECK(take() && x == 7 && y == -7);
    look.recorder = nullptr;
    look.Add(1, 1); look.Sample(1); look.Add(1, 1); look.Reset(); look.Sample(2); CHECK(!take());
}
int main() { Capture(); Movement(); std::puts("ok"); }
