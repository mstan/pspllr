# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in frame history for newly generated owned product builds.

Keep the existing debugger configuration and one-shot capture paths. This is
not a switch for CPU admission, residual/error reporting or correctness guards.
Historical overlays without this descriptor retain their original defaults.
"""
from xmb_native_leaf import replace_once

POLICY = 'opt-in-frame-history-v1'


def apply(files):
    files = dict(files)
    name = 'Core/MIPS/NativeXmbLive.h'
    text = replace_once(files[name].decode(),
                        'inline std::atomic<bool> enabled{true};',
                        'inline std::atomic<bool> enabled{false};')
    files[name] = text.encode()
    return files
