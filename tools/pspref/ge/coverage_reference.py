#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Derive a bounded PPSSPP software triangle-coverage fixture.

The generated, private C++ program applies the pinned upstream edge-start and
top-left-bias functions to the four exact raw-vertex cases used by
``triangle_reference.py``. It emits 32x32, one-byte-per-pixel masks only; it
does not model interpolation, depth, textures, colors, clipping, or the full
rasterizer. ``derive`` validates the exact upstream source and input words,
then returns ``PpssppCoverageReference.cpp`` under a G: output directory.

Compile that generated file as a standalone C++17 program. Run it with either
``--sample-center8 <existing-G:-directory>`` for the extracted upstream
sample position or ``--control-center7 <existing-G:-directory>`` for an
intentionally shifted sensitivity control. The program writes four distinct
1024-byte masks and refuses existing output files.
"""

from __future__ import annotations

import hashlib
import struct
from pathlib import Path
from typing import Mapping, Sequence


PINNED_UPSTREAM_SHA256 = "0b6f930e57b01a75c2d2dbaca1d912d00574e8d18a26d7097b775893f37c5a16"
PINNED_UPSTREAM_COMMIT = "31e94fcf68e55d4794e436236dfcde10c817c0fb"
SOURCE = Path(r"G:\Temp\Codex\psprecomp\ge-coverage-sources-20261023\snapshot-01\ppsspp\GPU\Software\Rasterizer.cpp")

CASE_POINTS: dict[str, tuple[tuple[float, float], ...]] = {
    "triangle-cw": ((2.0, 2.0), (8.0, 2.0), (2.0, 8.0)),
    "triangle-ccw": ((2.0, 2.0), (2.0, 8.0), (8.0, 2.0)),
    "triangle-quarter": ((2.25, 2.25), (8.25, 2.25), (2.25, 8.25)),
    "triangle-skew": ((3.0, 2.0), (10.0, 4.0), (4.0, 11.0)),
}
COLOR_ABGR = 0xFF0000FF


class ContractError(ValueError):
    """The pinned source or requested case inputs do not match this fixture."""


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _float_u32(value: float) -> int:
    return struct.unpack("<I", struct.pack("<f", value))[0]


def _expected_cases() -> dict[str, list[int]]:
    expected: dict[str, list[int]] = {}
    for name, points in CASE_POINTS.items():
        words: list[int] = []
        for x, y in points:
            words.extend((COLOR_ABGR, _float_u32(x), _float_u32(y), 0))
        expected[name] = words
    return expected


def _extract_upstream_functions(source: Path) -> tuple[str, str, str, str]:
    lines = source.read_text(encoding="utf-8").splitlines()
    # Source SHA is pinned; these anchors make an accidental line-range drift
    # explicit and keep the excerpt boundaries reviewable.
    if not lines[604].startswith("static inline bool IsRightSideOrFlatBottomLine") or lines[618].strip() != "}":
        raise ContractError("Pinned IsRightSideOrFlatBottomLine line anchors changed")
    if not lines[886].startswith("template <bool useSSE4>") or lines[895].strip() != "};":
        raise ContractError("Pinned TriangleEdge class line anchors changed")
    if not lines[910].startswith("static inline Vec4<int> LoadVec4Int") or lines[916].strip() != "}":
        raise ContractError("Pinned portable LoadVec4Int line anchors changed")
    if not lines[926].startswith("template <bool useSSE4>") or lines[948].strip() != "}":
        raise ContractError("Pinned TriangleEdge::Start line anchors changed")
    return (
        "\n".join(lines[604:619]),
        "\n".join(lines[886:896]),
        "\n".join(lines[908:917]),
        "\n".join(lines[926:949]),
    )


def _u32_table(cases: Mapping[str, Sequence[int]]) -> str:
    rows = []
    for name, words in cases.items():
        values = ", ".join(f"0x{word:08X}u" for word in words)
        rows.append(f'    {{"{name}", {{{values}}}}}')
    return ",\n".join(rows)


def _generated_cpp(
    cases: Mapping[str, Sequence[int]], snippets: tuple[str, str, str, str]
) -> str:
    right_side, edge_class, load_vec, edge_start = snippets
    return fr'''// Copyright (c) 2013- PPSSPP Project.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.
//
// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/
//
// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.
//
// Private bounded fixture derived from PPSSPP GPU/Software/Rasterizer.cpp,
// commit {PINNED_UPSTREAM_COMMIT}, SHA-256 {PINNED_UPSTREAM_SHA256}.
// Adapted source excerpts remain verbatim: IsRightSideOrFlatBottomLine
// (lines 605-619), TriangleEdge (887-896), LoadVec4Int (911-917), and
// TriangleEdge::Start (927-949). This is not the complete PPSSPP rasterizer.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

// Force the verbatim source excerpt to take its portable, non-SIMD branch.
#ifdef _M_SSE
#undef _M_SSE
#endif
#define PPSSPP_ARCH(x) 0

namespace Rasterizer {{

using std::int64_t;
static constexpr int SCREEN_SCALE_FACTOR = 16;

template <typename T>
struct Vec2 {{
    T x{{}};
    T y{{}};
}};

template <typename T>
struct Vec4 {{
    T lane[4]{{}};

    Vec4() = default;
    explicit Vec4(const T values[4]) {{
        for (int i = 0; i < 4; ++i) lane[i] = values[i];
    }}

    static Vec4 AssignToAll(T value) {{
        Vec4 result;
        for (int i = 0; i < 4; ++i) result.lane[i] = value;
        return result;
    }}

    T &operator[](int index) {{ return lane[index]; }}
    const T &operator[](int index) const {{ return lane[index]; }}
}};

template <typename T>
static Vec4<T> operator+(const Vec4<T> &left, const Vec4<T> &right) {{
    Vec4<T> result;
    for (int i = 0; i < 4; ++i) result[i] = left[i] + right[i];
    return result;
}}

template <typename T>
static Vec4<T> operator*(const Vec4<T> &left, const Vec4<T> &right) {{
    Vec4<T> result;
    for (int i = 0; i < 4; ++i) result[i] = left[i] * right[i];
    return result;
}}

struct ScreenCoords {{
    int x{{}};
    int y{{}};
    int z{{}};

    Vec2<int> xy() const {{ return {{x, y}}; }}
}};

{right_side}

{edge_class}

{load_vec}

{edge_start}

}}  // namespace Rasterizer

#undef PPSSPP_ARCH

namespace {{

using Rasterizer::ScreenCoords;
using Rasterizer::TriangleEdge;
using Rasterizer::Vec4;
using Rasterizer::IsRightSideOrFlatBottomLine;
using Rasterizer::SCREEN_SCALE_FACTOR;

constexpr int kWidth = 32;
constexpr int kHeight = 32;
constexpr int kMaskBytes = kWidth * kHeight;
constexpr int kSampleCenter8 = 8;
constexpr int kSampleCenter7Control = 7;

struct CaseWords {{
    const char *name;
    std::array<std::uint32_t, 12> words;
}};

const CaseWords kCases[] = {{
{_u32_table(cases)}
}};

float FloatFromBits(std::uint32_t bits) {{
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}}

std::array<ScreenCoords, 3> DecodeAndNormalize(const CaseWords &input) {{
    std::array<ScreenCoords, 3> vertices{{}};
    for (int i = 0; i < 3; ++i) {{
        const float x = FloatFromBits(input.words[i * 4 + 1]);
        const float y = FloatFromBits(input.words[i * 4 + 2]);
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0.0f || y < 0.0f ||
            x > static_cast<float>(kWidth) || y > static_cast<float>(kHeight)) {{
            throw std::runtime_error("vertex outside bounded 32x32 coverage domain");
        }}
        // These inputs have exact fixed-16 coordinates. This is not a general
        // qualification of TransformUnit's conversion or clipping behavior.
        vertices[i] = {{static_cast<int>(x * SCREEN_SCALE_FACTOR),
                        static_cast<int>(y * SCREEN_SCALE_FACTOR), 0}};
    }}

    const std::int64_t area =
        static_cast<std::int64_t>(vertices[1].x - vertices[0].x) * (vertices[2].y - vertices[0].y) -
        static_cast<std::int64_t>(vertices[1].y - vertices[0].y) * (vertices[2].x - vertices[0].x);
    if (area < 0) std::swap(vertices[1], vertices[2]);  // DrawTriangle takes CCW vertices.
    return vertices;
}}

std::array<std::uint8_t, kMaskBytes> Coverage(const CaseWords &input, int sampleCenter) {{
    std::array<std::uint8_t, kMaskBytes> mask{{}};
    const auto vertices = DecodeAndNormalize(input);
    const std::int64_t area =
        static_cast<std::int64_t>(vertices[1].x - vertices[0].x) * (vertices[2].y - vertices[0].y) -
        static_cast<std::int64_t>(vertices[1].y - vertices[0].y) * (vertices[2].x - vertices[0].x);
    if (area == 0) return mask;

    // Enforced vertex bounds keep this case far below DrawTriangleSlice's
    // separate very-tall-triangle snap-edge threshold (3*dy > 1<<17).
    const int minY = std::min({{vertices[0].y, vertices[1].y, vertices[2].y}});
    const int maxY = std::max({{vertices[0].y, vertices[1].y, vertices[2].y}});
    if (3LL * (maxY - minY) > (1LL << 17))
        throw std::runtime_error("bounded fixture unexpectedly entered snap-edge coverage");

    const Vec4<int> bias0 = Vec4<int>::AssignToAll(
        IsRightSideOrFlatBottomLine(vertices[0].xy(), vertices[1].xy(), vertices[2].xy()) ? -1 : 0);
    const Vec4<int> bias1 = Vec4<int>::AssignToAll(
        IsRightSideOrFlatBottomLine(vertices[1].xy(), vertices[2].xy(), vertices[0].xy()) ? -1 : 0);
    const Vec4<int> bias2 = Vec4<int>::AssignToAll(
        IsRightSideOrFlatBottomLine(vertices[2].xy(), vertices[0].xy(), vertices[1].xy()) ? -1 : 0);

    TriangleEdge<false> e0;
    TriangleEdge<false> e1;
    TriangleEdge<false> e2;
    for (int y = 0; y < kHeight; ++y) {{
        for (int x = 0; x < kWidth; ++x) {{
            // Start() adds 8/16. Shift only the origin for the injected 7/16
            // control; the upstream edge-start implementation stays unchanged.
            const int originShift = sampleCenter - kSampleCenter8;
            const ScreenCoords origin{{x * SCREEN_SCALE_FACTOR + originShift,
                                       y * SCREEN_SCALE_FACTOR + originShift, 0}};
            const Vec4<int> w0 = e0.Start(vertices[1], vertices[2], origin);
            const Vec4<int> w1 = e1.Start(vertices[2], vertices[0], origin);
            const Vec4<int> w2 = e2.Start(vertices[0], vertices[1], origin);
            mask[y * kWidth + x] =
                (w0[0] + bias0[0] >= 0 && w1[0] + bias1[0] >= 0 && w2[0] + bias2[0] >= 0) ? 1 : 0;
        }}
    }}
    return mask;
}}

int CountCovered(const std::array<std::uint8_t, kMaskBytes> &mask) {{
    return static_cast<int>(std::count(mask.begin(), mask.end(), static_cast<std::uint8_t>(1)));
}}

int CountDifferences(const std::array<std::uint8_t, kMaskBytes> &left,
                     const std::array<std::uint8_t, kMaskBytes> &right) {{
    int count = 0;
    for (int i = 0; i < kMaskBytes; ++i) count += left[i] != right[i];
    return count;
}}

std::filesystem::path RequireOutputDirectory(const char *argument) {{
    const std::filesystem::path directory(argument);
    std::string drive = directory.root_name().string();
    std::transform(drive.begin(), drive.end(), drive.begin(), [](unsigned char c) {{ return static_cast<char>(std::toupper(c)); }});
    if (drive != "G:" || !directory.is_absolute() || !std::filesystem::is_directory(directory))
        throw std::runtime_error("output must be an existing absolute G: directory");
    return directory;
}}

void WriteMask(const std::filesystem::path &directory, const CaseWords &input,
               const std::array<std::uint8_t, kMaskBytes> &mask, bool control) {{
    const std::string suffix = control ? ".center7-control.bin" : ".center8.bin";
    const auto path = directory / (std::string(input.name) + suffix);
    if (std::filesystem::exists(path)) throw std::runtime_error("refusing to overwrite mask: " + path.string());
    std::ofstream output(path, std::ios::binary | std::ios::out);
    if (!output) throw std::runtime_error("could not create mask: " + path.string());
    output.write(reinterpret_cast<const char *>(mask.data()), kMaskBytes);
    if (!output) throw std::runtime_error("short mask write: " + path.string());
    std::cout << input.name << " covered=" << CountCovered(mask)
              << " bytes=" << kMaskBytes
              << " output=" << path.string() << "\n";
}}

}}  // namespace

int main(int argc, char **argv) {{
    try {{
        if (argc != 3) throw std::runtime_error("usage: coverage.exe --sample-center8|--control-center7 <existing-G:-directory>");
        const std::string mode(argv[1]);
        const bool control = mode == "--control-center7";
        if (!control && mode != "--sample-center8")
            throw std::runtime_error("unknown mode; use --sample-center8 or --control-center7");
        const auto directory = RequireOutputDirectory(argv[2]);
        int anyControlDifference = 0;
        for (const auto &input : kCases) {{
            const auto reference = Coverage(input, kSampleCenter8);
            const auto shifted = Coverage(input, kSampleCenter7Control);
            const int differences = CountDifferences(reference, shifted);
            anyControlDifference += differences;
            WriteMask(directory, input, control ? shifted : reference, control);
            std::cout << "  injected-center7 differing_pixels=" << differences << "\n";
        }}
        if (anyControlDifference == 0)
            throw std::runtime_error("center-7 sensitivity control did not change any fixture mask");
        return 0;
    }} catch (const std::exception &error) {{
        std::cerr << "coverage fixture: " << error.what() << "\n";
        return 2;
    }}
}}
'''


def derive(source: Path, output_dir: Path, cases: dict[str, Sequence[int]]) -> Path:
    """Derive the standalone C++ coverage reference from the exact pinned tree.

    ``source`` must be PPSSPP's pinned ``GPU/Software/Rasterizer.cpp``.
    ``cases`` must contain the four triangle fixture cases, in order, each as
    twelve raw u32 words in color/X/Y/Z order. The generated source is written
    exclusively to a G: output directory and is never overwritten.
    """

    source = Path(source).resolve(strict=True)
    if source.name != "Rasterizer.cpp":
        raise ContractError("Source must be the pinned upstream Rasterizer.cpp")
    source_hash = _sha256(source)
    if source_hash != PINNED_UPSTREAM_SHA256:
        raise ContractError(f"Pinned upstream SHA-256 mismatch: {source_hash}")

    if not isinstance(cases, dict) or tuple(cases) != tuple(CASE_POINTS):
        raise ContractError(f"Cases must appear in this order: {', '.join(CASE_POINTS)}")
    normalized: dict[str, list[int]] = {}
    expected = _expected_cases()
    for name in CASE_POINTS:
        values = cases[name]
        if not isinstance(values, (list, tuple)) or len(values) != 12:
            raise ContractError(f"{name} must contain twelve raw vertex words")
        if any(type(value) is not int or not 0 <= value <= 0xFFFFFFFF for value in values):
            raise ContractError(f"{name} contains a non-u32 vertex word")
        normalized[name] = list(values)
    if normalized != expected:
        raise ContractError("Cases must match triangle_reference.py's pinned raw vertices")

    output_dir = Path(output_dir).resolve(strict=False)
    if output_dir.drive.upper() != "G:" or not output_dir.is_absolute():
        raise ContractError("Generated source output must be under an absolute G: path")
    output_dir.mkdir(parents=True, exist_ok=True)
    generated = output_dir / "PpssppCoverageReference.cpp"
    snippets = _extract_upstream_functions(source)
    text = _generated_cpp(normalized, snippets)
    try:
        with generated.open("x", encoding="utf-8", newline="\n") as stream:
            stream.write(text)
    except FileExistsError as error:
        raise ContractError(f"Refusing to overwrite generated source: {generated}") from error
    return generated
