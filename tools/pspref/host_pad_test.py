# SPDX-License-Identifier: GPL-3.0-only
"""Plays pads and keys through the shipped host code into the bytes sceCtrl hands to a title.

Nothing here stands in for the last step: the donor's own __CtrlSetAnalogXY makes the bytes. On the
PSP 0 is up and left, 255 is down and right, 128 is the centre. Only the devices are doubles."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import definition

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CORE = ROOT / 'external/recomp-input-core'
PATCHES = ROOT / 'tools/pspref/runtime/patches'


CTRL = '''
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include "Core/HLE/sceCtrl.h"
#include "headless/PspllrInput.h"
#define CTRL_MASK_USER 0xffffffffu
enum { CTRL_ANALOG_X, CTRL_ANALOG_Y };
static u8 clamp_u8(int i) { return i > 255 ? 255 : i < 0 ? 0 : (u8)i; }  // As in Core/Util/AudioFormat.h.
static std::mutex ctrlMutex;
static struct { u32 buttons; u8 analog[2][2]; } ctrlCurrent;
'''
SHOW = '''
static void Show(const char *name) {
    std::printf("%s %d %d %x\\n", name, ctrlCurrent.analog[0][0], ctrlCurrent.analog[0][1], ctrlCurrent.buttons);
}
'''
PORTABLE = '''
using namespace PspllrInput;
static void Deliver(const Sample &value) {
    __CtrlUpdateButtons(value.buttons, ~value.buttons);
    __CtrlSetAnalogXY(CTRL_STICK_LEFT, value.x, value.y);
}
int main() {
    uint16_t codes[ActionCount];
    for (unsigned i = 0; i < ActionCount; ++i) codes[i] = 40 + i;
    Profile profile;
    if (!profile.Init(codes, true, true, "pad", "")) return 1;
    ri_device pad{};
    pad.id = 7;
    Text(pad.guid, sizeof(pad.guid), "pad");
    uint8_t keys[128]{};
    const auto play = [&](const char *name) { Deliver(profile.Read(&pad, 1, keys, sizeof(keys), true)); Show(name); };
    play("rest");
    const struct { const char *name; int16_t x, y; } sticks[] = {{"up", 0, -32768}, {"down", 0, 32767}, {"left", -32768, 0},
        {"right", 32767, 0}, {"dead", kStickDeadzone, -kStickDeadzone}, {"half-up", 0, -20308}, {"half-down", 0, 20308}};
    for (const auto &s : sticks) { pad.axes[0] = s.x; pad.axes[1] = s.y; play(s.name); }
    pad.axes[0] = pad.axes[1] = 0;
    const auto second = [&](const char *name, int16_t x, int16_t y) {
        pad.axes[2] = x; pad.axes[3] = y;
        const Sample got = profile.Read(&pad, 1, keys, sizeof(keys), true);
        std::printf("%s %d %d %d\\n", name, int(got.secondX * 100), int(got.secondY * 100), got.x != 0 || got.y != 0);
        pad.axes[2] = pad.axes[3] = 0;
    };
    second("second-up", 0, -32768); second("second-right", 32767, 0); second("second-half", -20308, 20308); second("second-dead", kStickDeadzone, 0);
    keys[codes[SecondUp]] = 1; second("second-key", 0, 0); keys[codes[SecondUp]] = 0;
    const struct { const char *name; unsigned action; } held[] = {{"key-up", StickUp}, {"key-down", StickDown}, {"key-left", StickLeft}, {"key-right", StickRight}};
    for (const auto &k : held) { keys[codes[k.action]] = 1; play(k.name); keys[codes[k.action]] = 0; }
    for (unsigned i = 0; i < 12; ++i) { pad.buttons = 1u << kPad[i]; play(("button-" + std::to_string(i)).c_str()); }
    pad.buttons = 0;
    pad.axes[1] = -32768;
    Deliver(profile.Read(&pad, 1, keys, sizeof(keys), false)); Show("unfocused");
    ScriptedPad scripted;
    Sample sent;
    if (scripted.Read(sent)) return 2;
    scripted.Send(1u << PadUp, 0, -32768, 0, 0);
    if (!scripted.Read(sent)) return 3;
    Deliver(sent); Show("scripted-up");
    scripted.Send(0, 0, 32767, 0, 0); scripted.Read(sent); Deliver(sent); Show("scripted-down");
    scripted.Send(0, 0, 0, 0, 0); scripted.Read(sent); Deliver(sent); Show("scripted-rest");
}
'''
WINDOWS = r'''
#include <windows.h>
#include <Xinput.h>
#include <array>
#include <cstring>
#include <map>
#include <memory>
#include <vector>
#include "headless/PspllrWindowSDL.h"
#include "Core/PspllrStickCamera.h"
namespace PspllrMods { static Selection selection; const Selection &Get() { return selection; } }
namespace PspllrPlaytest { static std::string Indicator() { return {}; } }
namespace PspllrWindow {
static HWND window = (HWND)1;
static bool unattended = false, focused = false;
static std::mutex keyMutex;
static std::array<uint8_t, 256> keys{};
static struct Audio { void FrameUpdate(bool) {} } *audio = nullptr;
static bool Events() { return true; }
static HWND Foreground() { return window; }
static BOOL Iconic(HWND) { return FALSE; }
#define GetForegroundWindow Foreground
#define IsIconic Iconic
static void Focus(bool value) { focused = value; }
static void MouseFrame() {}  // mouse_look_test.py
static int sdlConnected = -1;
static SDLControllers sdlControllers;
static bool InitSDLController();
using GetPad = DWORD (WINAPI *)(DWORD, XINPUT_STATE *);
static GetPad getPad = nullptr;
@CODE@
}
using namespace PspllrWindow;
static SHORT stickX, stickY, secondX, secondY;  // What the device reports, in its own convention.
static WORD wButtons;
static DWORD WINAPI Slot(DWORD, XINPUT_STATE *state) {
    *state = {};
    state->Gamepad.sThumbLX = stickX; state->Gamepad.sThumbLY = stickY; state->Gamepad.wButtons = wButtons;
    state->Gamepad.sThumbRX = secondX; state->Gamepad.sThumbRY = secondY;
    return ERROR_SUCCESS;
}
static SDLApi Api() {
    SDLApi api;
    api.init = [](std::uint32_t) { return 0; }; api.quit = [](std::uint32_t) {};
    api.hint = [](const char *, const char *, int) { return 1; };
    api.controllerEvents = api.joystickEvents = [](int) { return 0; };
    api.pump = api.update = [] {}; api.count = [] { return 1; }; api.isController = [](int) { return 1; };
    api.instance = [](int) { return std::int32_t(3); }; api.guid = [](int) { return SDLGuid{}; };
    api.guidText = [](SDLGuid, char *out, int) { std::strcpy(out, "guid"); };
    api.path = api.name = [](int) -> const char * { return "path"; };
    api.open = [](int) { return (void *)1; }; api.attached = [](void *) { return 1; }; api.close = [](void *) {};
    api.button = [](void *, int b) { return (unsigned char)(b == 11 && wButtons); };
    api.axis = [](void *, int a) { return std::int16_t(a == 0 ? stickX : a == 1 ? stickY : a == 2 ? secondX : a == 3 ? secondY : 0); };
    return api;
}
int main() {
    auto &s = PspllrMods::selection;
    const auto play = [](const char *name) { if (Poll()) Show(name); };
    // The second stick reaches the title only with a stick camera.
    std::memset(ctrlCurrent.analog, 128, sizeof(ctrlCurrent.analog));
    const auto second = [](const std::string &name, SHORT x, SHORT y) {
        for (bool on : {false, true}) {
            PspllrStickCamera::settings.on = on;
            secondX = x; secondY = y;
            if (Poll()) std::printf("%s-%s %d %d %x\n", name.c_str(), on ? "on" : "off", ctrlCurrent.analog[1][0], ctrlCurrent.analog[1][1], ctrlCurrent.analog[0][0] != 128 || ctrlCurrent.analog[0][1] != 128);
            secondX = secondY = 0;
            Poll();
        }
        PspllrStickCamera::settings.on = false;
    };
    // XInput: positive Y is up.
    s.inputSource = PspllrMods::InputSource::Gamepad; getPad = Slot;
    if (!InitInput()) return 1;
    stickY = 32767; play("xinput-up"); stickY = -32768; play("xinput-down"); stickY = 0;
    stickX = -32768; play("xinput-left"); stickX = 32767; play("xinput-right"); stickX = 0;
    wButtons = XINPUT_GAMEPAD_DPAD_UP; play("xinput-dpad-up"); wButtons = 0; play("xinput-rest");
    second("xinput-second-up", 0, 32767); second("xinput-second-right", 32767, 0);
    // SDL: positive Y is down.
    s.inputSource = PspllrMods::InputSource::SDL; s.controllerGuid = "guid"; s.controllerPath = "path";
    if (!InitInput() || !sdlControllers.Init(Api())) return 2;
    stickY = -32768; play("sdl-up"); stickY = 32767; play("sdl-down"); stickY = 0;
    stickX = -32768; play("sdl-left"); stickX = 32767; play("sdl-right"); stickX = 0;
    wButtons = 1; play("sdl-dpad-up"); wButtons = 0; play("sdl-rest");
    second("sdl-second-up", 0, -32768); second("sdl-second-right", 32767, 0);
    // The keyboard's stick keys and arrow keys, by their real codes.
    s.inputSource = PspllrMods::InputSource::Keyboard;
    if (!InitInput()) return 3;
    const struct { const char *name; int code; } held[] = {{"I", 'I'}, {"K", 'K'}, {"J", 'J'}, {"L", 'L'}, {"arrow-up", VK_UP}, {"arrow-down", VK_DOWN}};
    for (const auto &k : held) { keys[k.code] = 1; play(k.name); keys[k.code] = 0; }
    // An unattended session reads none of them, and a scripted pad like a real one.
    if (SendPad(0, 0, -32768, 0, 0)) return 4;
    unattended = true;
    s.inputSource = PspllrMods::InputSource::Gamepad;
    if (!InitInput()) return 5;
    __CtrlSetAnalogXY(CTRL_STICK_LEFT, 0.0f, 1.0f); stickY = -32768; play("press-script-up");
    if (!SendPad(1u << 12, 0, 32767, 0, 0)) return 6;
    play("pad-down"); SendPad(0, 0, -32768, 0, 0); play("pad-up"); SendPad(0, 0, 0, 0, 0); play("pad-rest");
}
static bool PspllrWindow::InitSDLController() { return true; }
'''
UP, DOWN, LEFT, RIGHT = 0x10, 0x40, 0x80, 0x20


class HostPadTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from native_build import donor_source
        donor = Path(os.environ.get('PSPLLR_DONOR_ROOT') or donor_source())
        if not (CORE / 'src/recomp_input.c').is_file():
            raise unittest.SkipTest('external/recomp-input-core is not checked out')
        folder = tempfile.TemporaryDirectory(prefix='pspllr-pad-')
        cls.addClassCleanup(folder.cleanup)
        cls.work, cls.donor = Path(folder.name), donor
        from native_source import check_patch_orders
        cls.host = check_patch_orders(donor, PATCHES, cls.work / 'patches')['game']
        (cls.work / 'headless').mkdir()
        (cls.work / 'Core').mkdir()
        for name in ('PspllrInput.h', 'PspllrWindowSDL.h'):
            (cls.work / 'headless' / name).write_bytes(cls.host['headless/' + name])
        (cls.work / 'Core/PspllrMods.h').write_text('''#pragma once
#include <string>
namespace PspllrMods {
enum class InputSource { Auto, Keyboard, Gamepad, Disabled, SDLController, SDL = SDLController };
struct Selection { InputSource inputSource = InputSource::Auto; int gamepadIndex = 0; std::string controllerGuid, controllerPath; };
}
''', encoding='utf-8')
        text = (donor / 'Core/HLE/sceCtrl.cpp').read_text(encoding='utf-8')
        cls.ctrl = CTRL + '\n'.join(definition(text, name) for name in ('void __CtrlUpdateButtons(', 'void __CtrlSetAnalogXY(')) + SHOW

    def play(self, name, body):
        source, program = self.work / (name + '.cpp'), self.work / (name + '.exe')
        source.write_text(self.ctrl + body, encoding='utf-8')
        cxx, env = os.environ.get('CXX') or ('C:/msys64/mingw64/bin/g++.exe' if os.name == 'nt' else 'g++'), dict(os.environ)
        if Path(cxx).parent != Path('.'):
            env['PATH'] = str(Path(cxx).parent) + os.pathsep + env['PATH']
        include = ['-I' + str(p) for p in (self.work, CORE / 'include', ROOT / 'tools/pspref/runtime', self.donor)]
        built = subprocess.run([cxx, '-std=c++20', '-O1', '-static' if os.name == 'nt' else '-pthread', *include, str(source), '-x', 'c++', '-fpermissive', '-w',
                                str(CORE / 'src/recomp_input.c'), '-o', str(program)], capture_output=True, text=True, env=env)
        self.assertEqual(built.returncode, 0, built.stderr[-4000:])
        ran = subprocess.run([str(program)], capture_output=True, text=True, env=env)
        self.assertEqual(ran.returncode, 0, ran.stderr)
        rows = [line.split() for line in ran.stdout.splitlines()]
        return {n: (int(x), int(y), int(b, 16)) for n, x, y, b in rows}

    def test_stick_and_keys_reach_the_title_the_right_way_round(self):
        got = self.play('portable', PORTABLE)
        for name, wanted in dict(rest=(128, 128, 0), up=(128, 0, 0), down=(128, 255, 0), left=(0, 128, 0), right=(255, 128, 0),
                                 dead=(128, 128, 0), unfocused=(128, 128, 0)).items():
            self.assertEqual(got[name], wanted, name)
        self.assertEqual([got['key-' + n][:2] for n in ('up', 'down', 'left', 'right')], [(128, 0), (128, 255), (0, 128), (255, 128)])
        self.assertEqual([got['second-' + n] for n in ('up', 'right', 'half', 'dead', 'key')],
                         [(0, 100, 0), (100, 0, 0), (-49, -50, 0), (0, 0, 0), (0, 100, 0)])
        # Half way past the dead zone is half way, on both sides of the centre.
        self.assertEqual([got['half-up'][1], got['half-down'][1]], [64, 192])
        self.assertEqual([got[f'button-{i}'][2] for i in range(12)], [UP, DOWN, LEFT, RIGHT, 0x4000, 0x2000, 0x8000, 0x1000, 0x100, 0x200, 8, 1])
        self.assertEqual([got['scripted-' + n] for n in ('up', 'down', 'rest')], [(128, 0, UP), (128, 255, 0), (128, 128, 0)])

    @unittest.skipUnless(os.name == 'nt', 'the Windows host')
    def test_windows_devices(self):
        host = self.host['headless/WindowsHeadlessHost.cpp'].decode()
        table = re.search(r'static constexpr uint16_t kKeys\[.*?\};\n', host, re.S).group()
        code = table + 'static PspllrInput::Profile profile;\nstatic PspllrInput::ScriptedPad scriptedPad;\nstatic u32 previous = 0;\n' + '\n'.join(
            definition(host, name) for name in ('static void Deliver(', 'bool SendPad(', 'static bool InitInput(', 'static bool XInputDevice(', 'bool Poll('))
        got = self.play('windows', WINDOWS.replace('@CODE@', code))
        for kind in ('xinput', 'sdl'):
            self.assertEqual([got[f'{kind}-{n}'] for n in ('up', 'down', 'left', 'right', 'dpad-up', 'rest')],
                             [(128, 0, 0), (128, 255, 0), (0, 128, 0), (255, 128, 0), (128, 128, UP), (128, 128, 0)], kind)
            self.assertEqual([got[f'{kind}-second-{n}'] for n in ('up-off', 'up-on', 'right-off', 'right-on')],
                             [(128, 128, 0), (128, 0, 0), (128, 128, 0), (255, 128, 0)], kind)
        self.assertEqual([got[n] for n in ('I', 'K', 'J', 'L', 'arrow-up', 'arrow-down')],
                         [(128, 0, 0), (128, 255, 0), (0, 128, 0), (255, 128, 0), (128, 128, UP), (128, 128, DOWN)])
        self.assertEqual(got['press-script-up'][:2], (128, 0), 'an unattended session leaves the script its input')
        self.assertEqual([got['pad-' + n] for n in ('down', 'up', 'rest')], [(128, 255, DOWN), (128, 0, 0), (128, 128, 0)])


if __name__ == '__main__':
    unittest.main()
