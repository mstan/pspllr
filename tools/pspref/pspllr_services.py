# SPDX-License-Identifier: GPL-3.0-only
"""One build-selected ATRAC frontend, sharing the adopted kernel and codec.

The original library is a bounded counterpart, not an original kernel/codec or
a whole-game hardware LLE floor. No runtime backend switching is introduced.
"""
from pathlib import Path
import hashlib
import subprocess

from xmb_native_leaf import replace_once

BACKENDS = ('native', 'original-library')
LIBRARY_SHA256 = 'f973a6596291c8030211971824bceae304ca583200714d720bac3c689d9df8cb'
LIBRARY_BYTES = 17458
HEADER_PATH = 'Core/HLE/PspllrServices.h'


def header(backend):
    if backend not in BACKENDS:
        raise ValueError('Unsupported ATRAC frontend selection')
    return (r'''
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace PspllrServices {
inline constexpr bool original = @@ORIGINAL@@;
inline constexpr const char *backend = "@@BACKEND@@";
inline constexpr int atracFlag = 2;  // Pinned DisableHLEFlags::sceAtrac.
inline int SelectFlags(int flags) {
    return original ? flags | atracFlag : flags & ~atracFlag;
}
inline bool AdmittedFlags(int flags) {
    return (flags & atracFlag) == (original ? atracFlag : 0);
}
template <typename Wrap>
bool StateSelection(Wrap &p, int sectionVersion) {
    // Save states are build/profile specific. Reject old or other selections
    // before guest memory/kernel restoration; no snapshot migration is needed.
    if (p.Failed()) return false;
    if (p.mode == p.MODE_READ && sectionVersion < 6) {
        p.SetError(p.ERROR_FAILURE);
        return false;
    }
    int stored = original ? 1 : 0;
    Do(p, stored);
    if (p.Failed()) return false;
    if (p.mode == p.MODE_READ && stored != (original ? 1 : 0)) {
        p.SetError(p.ERROR_FAILURE);
        return false;
    }
    return true;
}
}
'''.replace('@@ORIGINAL@@', 'true' if backend == 'original-library' else 'false')
       .replace('@@BACKEND@@', backend)).encode()


ASSETS = r'''
static std::string AtracLibrary(const std::string &nand) {
    return (std::filesystem::u8path(nand) / "flash0" / "kd" / "libatrac3plus.prx").u8string();
}
static bool AtracAssets(const Session &s) {
    if (!PspllrServices::original) return true;
    if (!std::filesystem::u8path(s.nand).is_absolute()) return false;
    std::ifstream file(std::filesystem::u8path(AtracLibrary(s.nand)), std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != @@BYTES@@) return false;
    std::vector<uint8_t> bytes(@@BYTES@@);
    file.seekg(0);
    if (!file.read((char *)bytes.data(), bytes.size())) return false;
    sha256_context hash;
    uint8_t digest[32];
    const uint8_t expected[32] = {@@HASH@@};
    sha256_starts(&hash);
    sha256_update(&hash, bytes.data(), (uint32_t)bytes.size());
    sha256_finish(&hash, digest);
    return std::memcmp(digest, expected, sizeof(digest)) == 0;
}
'''.replace('@@BYTES@@', str(LIBRARY_BYTES)).replace('@@HASH@@',
    ','.join('0x'+LIBRARY_SHA256[i:i+2] for i in range(0, 64, 2)))


def apply(files, root, backend, windowed=False):
    from xmb_build import GIT
    files = dict(files)
    files[HEADER_PATH] = header(backend)

    def original(name):
        return subprocess.check_output([str(GIT), '-C', str(root), 'show', 'HEAD:' + name])

    # A headless service probe must not inherit the previously applied window
    # adapter/audio project. Frozen window builds remain independently retained.
    if not windowed:
        for name in ('headless/WindowsHeadlessHost.cpp', 'headless/Headless.vcxproj',
                     'Windows/WASAPIContext.cpp', 'Windows/GPU/D3D11Context.cpp'):
            files[name] = original(name)
    for name in ('Common/Crypto/sha256.h', 'Common/Crypto/sha256.cpp'):
        files[name] = original(name)

    name = 'headless/Headless.cpp'
    text = files[name].decode()
    text = replace_once(text, '#include <cmath>',
        '#include "Core/HLE/PspllrServices.h"\n#include "Common/Crypto/sha256.h"\n#include <cmath>')
    text = replace_once(text, 'static bool Text(const JsonValue &root,', ASSETS+'\nstatic bool Text(const JsonValue &root,')
    text = replace_once(text, '"graphics", "debugger_port",', '"graphics", "debugger_port", "atrac_backend",')
    text = replace_once(text, "    // 'lle' is unavailable, rather than a request to silently keep HLE enabled.",
        '    std::string atrac = PspllrServices::backend;\n'
        '    if (!Text(root, "atrac_backend", atrac, false) || atrac != PspllrServices::backend) return false;\n'
        "    // Whole-game 'lle' remains unavailable; this is one selected library group.")
    text = replace_once(text, '    for (const auto &name : {s.image, s.config, std::string(sessionFile)}) {',
        '    std::vector<std::string> inputNames = {s.image, s.config, std::string(sessionFile)};\n'
        '    if (PspllrServices::original) inputNames.push_back(AtracLibrary(s.nand));\n'
        '    for (const auto &name : inputNames) {')
    text = replace_once(text, '    if (!OutputsPreserveInputs(s, argv[2])) {',
        '    if (!AtracAssets(s)) {\n'
        '        std::fprintf(stderr, "PSPLLR: original ATRAC selection requires the pinned owned library in the selected absolute NAND root\\n");\n'
        '        return 2;\n    }\n    if (!OutputsPreserveInputs(s, argv[2])) {')
    text = text.replace('only native-adopted HLE is available', 'the fixed selected service group cannot change')
    identity = '\\"hleOptOutAvailable\\":false,'
    if text.count(identity) != 2:
        raise ValueError('Entry report/description identity anchors changed')
    text = text.replace(identity, identity+'\\"serviceGroups\\":{\\"atrac-streaming\\":\\"'+backend+'\\"},')
    files[name] = text.encode()

    name = 'Core/HLE/HLE.cpp'
    text = files.get(name, original(name)).decode()
    text = '#include "Core/HLE/PspllrServices.h"\n'+text
    # Apply after compat and availability logic; this group is fixed by the
    # selected build, independently of INI flags and unrelated module policies.
    anchor = '\treturn flags;\n}\n\nstatic DisableHLEFlags GetDisableHLEFlags()'
    text = replace_once(text, anchor,
        '\tflags = (DisableHLEFlags)PspllrServices::SelectFlags((int)flags);\n'+anchor)
    text = replace_once(text, '\t\t\tg_effectiveDisableHLE = (DisableHLEFlags)disableHLE;',
        '\t\t\tif (!PspllrServices::AdmittedFlags(disableHLE)) { p.SetError(p.ERROR_FAILURE); return; }\n'
        '\t\t\tg_effectiveDisableHLE = (DisableHLEFlags)disableHLE;')
    files[name] = text.encode()

    name = 'Core/SaveState.cpp'
    text = files.get(name, original(name)).decode()
    text = '#include "Core/HLE/PspllrServices.h"\n'+text
    text = replace_once(text, 'auto s = p.Section("SaveStart", 1, 5);', 'auto s = p.Section("SaveStart", 1, 6);')
    text = replace_once(text, '\t\tif (s >= 2) {\n\t\t\t// This only increments on save,',
        '\t\tif (!PspllrServices::StateSelection(p, s.Version())) return;\n\n'
        '\t\tif (s >= 2) {\n\t\t\t// This only increments on save,')
    files[name] = text.encode()
    return files


def owned_library(path, backend):
    """Admit the exact owned module before staging or creating run outputs."""
    if backend != 'original-library':
        if path is not None:
            raise ValueError('ATRAC library input is only available for the original-library build')
        return None
    if path is None:
        raise ValueError('Original ATRAC frontend requires --atrac-library')
    path = Path(path).resolve(strict=True)
    if (not path.is_file() or path.stat().st_size != LIBRARY_BYTES or
            hashlib.sha256(path.read_bytes()).hexdigest() != LIBRARY_SHA256):
        raise ValueError('ATRAC library identity differs from the pinned owned input')
    return path


def validate_report(report, exit_code, runtime):
    from pspllr_entry import validate_report as legacy_report
    expected = {'atrac-streaming': runtime['atrac_streaming_backend']}
    if 'movie_backend' in runtime:
        expected['movie'] = runtime['movie_backend']
    plain = dict(report)
    if plain.pop('serviceGroups', None) != expected:
        raise ValueError('PSPLLR service group report differs from the selected build')
    presentation = 'windowed-no-application-navigation' if runtime.get('owned_window') else 'headless-no-application-navigation'
    if plain.get('presentation') != presentation:
        raise ValueError('PSPLLR host presentation differs')
    plain['presentation'] = 'headless-no-application-navigation'
    legacy_report(plain, exit_code)
    return report
