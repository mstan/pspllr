# SPDX-License-Identifier: GPL-3.0-only
"""Mouse look: the capture rules, the shipped Windows host with system calls as doubles, the recorder's event."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import definition

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CXX = os.environ.get('CXX') or ('C:/msys64/mingw64/bin/g++.exe' if os.name == 'nt' else 'g++')

# The real pointer is never touched here: every call that could is a double.
HOST = r'''
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "Core/PspllrStickCamera.h"
#include "headless/PspllrMouseLook.h"
static void Check(bool ok, int line) { if (!ok) { std::printf("line %d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)
bool currentDialogActive = false;
namespace PspllrMods {
enum class InputSource { Auto, Disabled };
struct Selection { InputSource inputSource = InputSource::Auto; } selection;
const Selection &Get() { return selection; }
}
static int asked = 0, held = 0, refused = 0;
static bool clipped = false, hidden = false;
static POINT pointer{5, 6};
static ULONGLONG now = 1000;
static RAWMOUSE sent{};
static BOOL Register(const RAWINPUTDEVICE *d, UINT, UINT) {
    CHECK(d->usUsagePage == 1 && d->usUsage == 2 && ((d->dwFlags & RIDEV_REMOVE) != 0) == (d->hwndTarget == nullptr));
    ++asked; if (refused) return FALSE;
    held += d->hwndTarget ? 1 : -1; return TRUE;
}
static UINT Data(HRAWINPUT, UINT, void *out, UINT *size, UINT) {
    RAWINPUT in{}; in.header.dwType = RIM_TYPEMOUSE; in.data.mouse = sent; std::memcpy(out, &in, sizeof(in)); return *size;
}
#define RegisterRawInputDevices Register
#define GetRawInputData Data
#define GetCursorPos(p) (*(p) = pointer)
#define SetCursorPos(x, y) (pointer = POINT{(x), (y)})
#define SetCursor(c) (hidden = (c) == nullptr)
#define ClipCursor(r) (clipped = (r) != nullptr)
#define GetClientRect(w, r) (*(r) = RECT{0, 0, 960, 544}, TRUE)
#define MapWindowPoints(a, b, c, d) ((void)(c))
#define GetTickCount64() now
#define GetSystemMetrics(what) 1000
namespace PspllrWindow {
static HWND window = (HWND)1;
static bool unattended = false;
static PspllrInput::MouseLook mouseLook;
static PspllrInput::ScriptedMouse scriptedMouse;
static bool mouseHeld = false;
static POINT mouseFrom{};
@CODE@
}
using namespace PspllrWindow;
static void Move(int x, int y, USHORT flags = 0) { sent = {}; sent.usFlags = flags; sent.lLastX = x; sent.lLastY = y; MouseInput(nullptr); }
static bool Got(int x, int y) {
    int a, b; MouseFrame(); HoldMouse(); PspllrStickCamera::look.Sample(0); PspllrStickCamera::look.Take(a, b); return a == x && b == y;
}
int main() {
    auto &camera = PspllrStickCamera::settings;
    const auto click = [] { mouseLook.Click(); HoldMouse(); };
    mouseLook.Focus(true);
    // Without the camera or without its mouse option nothing is asked of the system.
    for (int i = 0; i < 3; ++i) { camera.on = i == 1; camera.mouse = i == 2; CHECK(Got(0, 0)); click(); }
    CHECK(!asked && !clipped && !hidden);
    camera.on = camera.mouse = true;
    CHECK(Got(0, 0) && !held); click(); CHECK(held == 1 && clipped && hidden);
    pointer = {300, 300};
    Move(4, 3); Move(1, 0); CHECK(Got(5, -3) && Got(0, 0));  // Up is positive for the camera.
    // Places: the first says where, the next how far.
    Move(65535 / 2, 0, MOUSE_MOVE_ABSOLUTE); Move(65535, 0, MOUSE_MOVE_ABSOLUTE); CHECK(Got(500, 0));
    currentDialogActive = true; CHECK(Got(0, 0) && !held && !clipped && !hidden && pointer.x == 5);
    currentDialogActive = false; CHECK(Got(0, 0) && held == 1 && clipped);
    mouseLook.Release(); HoldMouse(); CHECK(!held && !clipped && !hidden);
    refused = 1; click(); CHECK(!mouseHeld && !clipped && !hidden); refused = 0; CHECK(Got(0, 0) && !held);
    PspllrMods::selection.inputSource = PspllrMods::InputSource::Disabled; CHECK(Got(0, 0)); click(); CHECK(!held);
    PspllrMods::selection.inputSource = PspllrMods::InputSource::Auto;
    // An unattended session takes sent movement and leaves the pointer alone; any other refuses it.
    CHECK(!SendMouse(9, 9)); asked = 0; unattended = true;
    CHECK(SendMouse(9, -2) && Got(9, 2) && Got(0, 0) && !asked && !clipped);
    camera.mouse = false; SendMouse(9, 9); CHECK(Got(0, 0));
    std::puts("ok");
}
'''
RECORDER = r'''
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>
#include "Core/PspllrStickCamera.h"
static void Check(bool ok, int line) { if (!ok) { std::printf("line %d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)
enum class ReplayAction : uint8_t { BUTTONS = 0, LOOK = 2 };
struct ReplayItemHeader { ReplayAction action; uint64_t timestamp; uint32_t result; ReplayItemHeader(ReplayAction a, uint64_t t, uint32_t r) : action(a), timestamp(t), result(r) {} };
struct ReplayItem { ReplayItemHeader info; ReplayItem(ReplayItemHeader h) : info(h) {} };
enum class ReplayState { IDLE, SAVE, EXECUTE };
static std::atomic<ReplayState> replayState{ReplayState::IDLE};
static std::recursive_mutex replayMutex;
static std::vector<ReplayItem> replayItems;
static size_t replayLookPos = 0;
static void ReplayDiagnosticAdd(ReplayItem item) { replayItems.push_back(item); }
@CODE@
int main() {
    auto &look = PspllrStickCamera::look;
    look.recorder = &ReplayLook;
    int x, y;
    const int moves[][2] = {{5, -3}, {0, 0}, {-32767, 32767}, {0, 0}, {-1, 0}};
    const auto run = [&](bool live, bool check) {
        for (int i = 0; i < 5; ++i) {
            if (live) look.Add(moves[i][0], moves[i][1]); else look.Add(99, 99);
            look.Sample(100 * i); look.Take(x, y);
            if (check) CHECK(x == moves[i][0] && y == moves[i][1]);
        }
    };
    run(true, true); CHECK(replayItems.empty());
    replayState = ReplayState::SAVE; run(true, true); CHECK(replayItems.size() == 3);
    replayItems.insert(replayItems.begin() + 1, ReplayItem(ReplayItemHeader(ReplayAction::BUTTONS, 50, 7)));
    replayState = ReplayState::EXECUTE; run(false, true);
    CHECK(replayLookPos == replayItems.size());
    std::puts("ok");
}
'''


class MouseLookTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory(prefix='pspllr-mouse-')
        cls.addClassCleanup(folder.cleanup)
        cls.work = Path(folder.name)

    def play(self, source):
        program, env = self.work / 'test.exe', dict(os.environ)
        if Path(CXX).parent != Path('.'): env['PATH'] = str(Path(CXX).parent) + os.pathsep + env['PATH']
        built = subprocess.run([CXX, '-std=c++20', '-O1', '-Wall', '-static' if os.name == 'nt' else '-pthread', '-I' + str(HERE / 'runtime'),
                                str(source), '-o', str(program)], capture_output=True, text=True, env=env)
        self.assertEqual(built.returncode, 0, built.stderr[-4000:])
        ran = subprocess.run([str(program)], capture_output=True, text=True, env=env)
        self.assertEqual((ran.returncode, ran.stdout.strip()), (0, 'ok'))

    def patched(self, body, name, functions):
        from native_build import donor_source
        from native_source import check_patch_orders
        donor = Path(os.environ.get('PSPLLR_DONOR_ROOT') or donor_source())
        text = check_patch_orders(donor, HERE / 'runtime/patches', self.work / 'patches')['game'][name].decode()
        source = self.work / 'test.cpp'
        source.write_text(body.replace('@CODE@', '\n'.join(definition(text, f) for f in functions)), encoding='utf-8')
        self.play(source)

    def test_capture_rules_and_movement(self):
        self.play(ROOT / 'tests/pspref/mouse_look_contract.cpp')

    @unittest.skipUnless(os.name == 'nt', 'the Windows host')
    def test_the_windows_host(self):
        self.patched(HOST, 'headless/WindowsHeadlessHost.cpp',
                     ('static void HoldMouse(', 'static void MouseInput(', 'static void MouseFrame(', 'bool SendMouse('))

    def test_a_recording_holds_each_sample(self):
        self.patched(RECORDER, 'Core/Replay.cpp', ('static void ReplayLook(',))


if __name__ == '__main__':
    unittest.main()
