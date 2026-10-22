#!/usr/bin/env python3
"""Derive the qualified allocator correction without editing frozen donors.

The original MIT source and notices remain intact. The patch only changes
the actual Kernel handlers used by the native player, never NativeServices.
"""
from __future__ import annotations

import hashlib

ORIGINAL_SHA256 = '322a59bbe7295fac0c05e3d286ee6240788adfae2d5c05ab5fd43ef9cd265995'


def corrected_source(original: str) -> str:
    if source_digest(original) != ORIGINAL_SHA256:
        raise ValueError('Frozen kernel identity changed; review before deriving correction')
    replacements = [
        ('} else if (type == 1u) { // high\n'
         '        for (auto it = gaps.rbegin(); it != gaps.rend() && chosen == 0u; ++it)\n'
         '            if (it->second - it->first >= size) chosen = (it->second - size) & ~0xFFu;\n'
         '    } else { // low\n'
         '        for (const auto &[begin, end] : gaps)\n'
         '            if (chosen == 0u && end - begin >= size) chosen = begin;\n',
         '} else if (type == 1u || type == 4u) { // high / high aligned\n'
         '        const std::uint32_t alignment = type == 4u ? std::max(address, 0x100u) : 0x100u;\n'
         '        for (auto it = gaps.rbegin(); it != gaps.rend() && chosen == 0u; ++it) {\n'
         '            if (it->second - it->first < size) continue;\n'
         '            const std::uint32_t candidate = (it->second - size) & ~(alignment - 1u);\n'
         '            if (candidate >= it->first) chosen = candidate;\n'
         '        }\n'
         '    } else { // low / low aligned\n'
         '        const std::uint32_t alignment = type == 3u ? std::max(address, 0x100u) : 0x100u;\n'
         '        for (const auto &[begin, end] : gaps) {\n'
         '            const std::uint64_t candidate = (std::uint64_t(begin) + alignment - 1u) &\n'
         '                                            ~std::uint64_t(alignment - 1u);\n'
         '            if (chosen == 0u && candidate + size <= end) chosen = static_cast<std::uint32_t>(candidate);\n'
         '        }\n'),
        ('finish(ctx, it != blocks_.end() ? it->second.address : kErrorUnknownUid);',
         'finish(ctx, it != blocks_.end() ? it->second.address : 0u);'),
    ]
    result = original
    for old, new in replacements:
        if result.count(old) != 1:
            raise ValueError('Allocator source anchor changed; review donor before applying correction')
        result = result.replace(old, new)
    return result


def source_digest(source: str) -> str:
    return hashlib.sha256(source.encode('utf-8')).hexdigest()
