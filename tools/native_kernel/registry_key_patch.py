#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Derive read-only integer-key calls on top of the selected category family."""
from pathlib import Path

import registry_category_patch


def derive(text: str) -> str:
    text = registry_category_patch.derive(text)
    implementation = Path(__file__).with_name('registry_key.cpp').read_text(encoding='utf-8')
    return text + '\nnamespace pspweb {\n' + implementation + '\n} // namespace pspweb\n'
