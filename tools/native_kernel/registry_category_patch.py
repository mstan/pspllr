#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Derive the separate, bounded Registry category implementation."""
from pathlib import Path


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError('Registry category source anchor changed')
    return text.replace(old, new, 1)


def derive(text: str) -> str:
    text = replace_once(text, '#include "kernel.hpp"\n',
                        '#include "kernel.hpp"\n#include "registry_image.hpp"\n')
    text = replace_once(text, '    std::vector<std::uint8_t> directory, values;\n',
                        '    std::vector<std::uint8_t> directory, values;\n'
                        '    std::optional<RegistryImage> image;\n'
                        '    struct Category { std::string path; std::uint16_t directory; std::uint32_t references; };\n'
                        '    std::map<std::uint32_t, Category> categories;\n'
                        '    std::optional<std::uint32_t> retired_category;\n')
    text = replace_once(text, '        registry_state_ = std::move(state);\n',
                        '        state->image.emplace(state->values, state->directory);\n'
                        '        registry_state_ = std::move(state);\n')
    implementation = Path(__file__).with_name('registry_category.cpp').read_text(encoding='utf-8')
    # The base TU closes pspweb; append in the same namespace and TU rather than
    # creating a second RegistryState or a separate UID authority.
    return text + '\nnamespace pspweb {\n' + implementation + '\n} // namespace pspweb\n'
