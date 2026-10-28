#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Derive a triangle-only Java adapter from the frozen software GE fixture.

The output is a generated private reference source, not an edited copy of the
tracked fixture. ``derive`` accepts the four expected cases as twelve raw
u32 vertex words (color, X, Y, Z for each vertex) and returns the generated
``GeTriangleContractFixture.java`` path.
"""

from __future__ import annotations

import hashlib
import struct
from pathlib import Path


PINNED_FIXTURE_SHA256 = "dd141d3e90699a05bc98a9bada42eba3ea6abfef4b2fff4f6702c50c6e78ab04"
REFERENCE_ROOT = Path(r"F:\Projects\psprecomp\jpcsp-reference\20260907-02")
CASE_POINTS: dict[str, tuple[tuple[float, float], ...]] = {
    "triangle-cw": ((2.0, 2.0), (8.0, 2.0), (2.0, 8.0)),
    "triangle-ccw": ((2.0, 2.0), (2.0, 8.0), (8.0, 2.0)),
    "triangle-quarter": ((2.25, 2.25), (8.25, 2.25), (2.25, 8.25)),
    "triangle-skew": ((3.0, 2.0), (10.0, 4.0), (4.0, 11.0)),
}
COLOR_ABGR = 0xFF0000FF


class ContractError(ValueError):
    """The frozen source or requested case inputs do not match this derivation."""


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _float_u32(value: float) -> int:
    return struct.unpack("<I", struct.pack("<f", value))[0]


def _expected_vertices() -> dict[str, list[int]]:
    expected: dict[str, list[int]] = {}
    for case, points in CASE_POINTS.items():
        words: list[int] = []
        for x, y in points:
            words.extend((COLOR_ABGR, _float_u32(x), _float_u32(y), 0))
        expected[case] = words
    return expected


def _java_vertex_method(cases: dict[str, list[int]]) -> str:
    lines = ["    private static boolean isTriangleCase(String name) {"]
    predicates = " || ".join(f'"{name}".equals(name)' for name in cases)
    lines.extend((f"        return {predicates};", "    }", "", "    private static int[] triangleVertices(String name) {"))
    for case, words in cases.items():
        literals = ", ".join(f"0x{word:08X}" for word in words)
        lines.extend((f'        if ("{case}".equals(name)) {{', f"            return new int[] {{ {literals} }};", "        }"))
    lines.extend((
        '        throw new IllegalArgumentException("Unknown triangle case: " + name);',
        "    }",
        "",
    ))
    return "\n".join(lines)


def _replace_once(source: str, old: str, new: str, label: str) -> str:
    count = source.count(old)
    if count != 1:
        raise ContractError(f"Expected one source anchor for {label}; found {count}")
    return source.replace(old, new, 1)


def derive(source: Path, output: Path, cases: dict[str, list[int]]) -> Path:
    """Derive a standalone Java fixture for the four specified triangles.

    ``output`` is a directory; the deterministic generated source is written
    as ``output/GeTriangleContractFixture.java``. The input source must be the
    exact pinned ``GeContractFixture.java``. ``cases`` must contain exactly
    the four named cases, each as twelve raw u32 words in color/X/Y/Z order.
    """

    source = Path(source).resolve(strict=True)
    if source.name != "GeContractFixture.java":
        raise ContractError("Source must be the pinned GeContractFixture.java")
    source_hash = _sha256(source)
    if source_hash != PINNED_FIXTURE_SHA256:
        raise ContractError(f"Pinned fixture SHA-256 mismatch: {source_hash}")

    if not isinstance(cases, dict) or tuple(cases) != tuple(CASE_POINTS):
        raise ContractError(f"Cases must appear in this order: {', '.join(CASE_POINTS)}")
    normalized: dict[str, list[int]] = {}
    for case in CASE_POINTS:
        values = cases[case]
        if not isinstance(values, (list, tuple)) or len(values) != 12:
            raise ContractError(f"{case} must contain twelve raw vertex words")
        if any(type(value) is not int or not 0 <= value <= 0xFFFFFFFF for value in values):
            raise ContractError(f"{case} contains a non-u32 vertex word")
        normalized[case] = list(values)
    if normalized != _expected_vertices():
        raise ContractError("Vertex words must encode the specified points, ABGR color, and zero Z")

    text = source.read_text(encoding="utf-8")
    text = _replace_once(
        text,
        "import java.nio.ByteOrder;\n",
        "import java.nio.ByteOrder;\nimport java.nio.file.Files;\nimport java.nio.file.Path;\nimport java.nio.file.Paths;\nimport java.nio.file.StandardOpenOption;\n",
        "raw framebuffer output imports",
    )
    text = _replace_once(
        text,
        "public final class GeContractFixture {",
        "public final class GeTriangleContractFixture {",
        "derived public class name",
    )
    text = _replace_once(
        text,
        "        String name;\n        String fixtureClass;",
        "        String name;\n        int[] triangleVertices;\n        byte[] framebufferRegionBytes;\n        boolean vertexContentsPreserved;\n        String fixtureClass;",
        "triangle result observations",
    )
    text = _replace_once(
        text,
        "    private static int[] spritePacket(boolean clearMode) {",
        "    private static int[] trianglePacket() {",
        "triangle packet method",
    )
    text = _replace_once(
        text,
        """        if (clearMode) {
            words.add(command(GeCommands.CLEAR, 1 | (GeCommands.CLEAR_COLOR_BUFFER << 8)));
        }
        words.add(command(GeCommands.PRIM, (GeCommands.PRIM_SPRITES << 16) | 2));
        if (clearMode) {
            words.add(command(GeCommands.CLEAR, 0));
        }
""",
        """        words.add(command(GeCommands.PRIM, (GeCommands.PRIM_TRIANGLE << 16) | 3));
""",
        "triangle primitive and count",
    )
    text = _replace_once(
        text,
        "    private static int[] transferPacket(int stridePixels) {",
        _java_vertex_method(normalized) + "    private static int[] transferPacket(int stridePixels) {",
        "triangle case and vertex methods",
    )

    old_packet_branch = """        if ("sprite".equals(name) || "clear-sprite".equals(name)) {
            packet = spritePacket("clear-sprite".equals(name));
            memory.memset(FRAMEBUFFER_ADDRESS, (byte) 0xA5,
                    REGION_HEIGHT * FRAMEBUFFER_WIDTH * 4);
            int[] vertices = {
                0xFF0000FF, Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(0.0f),
                0xFF0000FF, Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(0.0f)
            };
            for (int i = 0; i < vertices.length; i++) {
                memory.write32(VERTEX_ADDRESS + i * 4, vertices[i]);
            }
        } else if ("textured-sprite".equals(name)) {"""
    new_packet_branch = """        if (isTriangleCase(name)) {
            result.fixtureClass = "sdk-contract-valid";
            packet = trianglePacket();
            result.triangleVertices = triangleVertices(name);
            memory.memset(FRAMEBUFFER_ADDRESS, (byte) 0xA5,
                    FRAMEBUFFER_WIDTH * FRAMEBUFFER_WIDTH * 4);
            for (int i = 0; i < result.triangleVertices.length; i++) {
                memory.write32(VERTEX_ADDRESS + i * 4, result.triangleVertices[i]);
            }
        } else if ("textured-sprite".equals(name)) {"""
    text = _replace_once(text, old_packet_branch, new_packet_branch, "triangle packet selection branch")

    text = _replace_once(
        text,
        "        result.commands.addAll(list.commands);\n\n        if (\"textured-sprite\".equals(name)) {",
        """        result.commands.addAll(list.commands);

        if (isTriangleCase(name)) {
            result.framebufferGuardsPreserved = true;
            for (int y = 0; y < FRAMEBUFFER_WIDTH; y++) {
                for (int x = 0; x < FRAMEBUFFER_WIDTH; x++) {
                    if (x < REGION_WIDTH && y < REGION_HEIGHT) continue;
                    int address = FRAMEBUFFER_ADDRESS + (y * FRAMEBUFFER_WIDTH + x) * 4;
                    if (memory.read32(address) != SENTINEL) {
                        result.framebufferGuardsPreserved = false;
                    }
                }
            }
            result.vertexContentsPreserved = true;
            for (int i = 0; i < result.triangleVertices.length; i++) {
                if (memory.read32(VERTEX_ADDRESS + i * 4) != result.triangleVertices[i]) {
                    result.vertexContentsPreserved = false;
                }
            }
        }
        if ("textured-sprite".equals(name)) {""",
        "complete framebuffer guard scan",
    )
    text = _replace_once(
        text,
        "            result.framebufferSha256 = sha256(region);",
        "            result.framebufferRegionBytes = region;\n            result.framebufferSha256 = sha256(region);",
        "actual framebuffer region retention",
    )
    text = _replace_once(
        text,
        """        if ("sprite".equals(name) && (result.drawArraysCalls != 1 || result.changedPixels != 36 || result.clearModeAtDraw)) {
            throw new IllegalStateException("The sprite fixture did not write the expected 6x6 ordinary draw region");
        }
        if ("clear-sprite".equals(name) && (result.drawArraysCalls != 1 || result.changedPixels != 36 || !result.clearModeAtDraw)) {
            throw new IllegalStateException("The clear-mode fixture did not execute its 6x6 draw while CLEAR mode was active");
        }
""",
        """        if (isTriangleCase(name) && (result.drawArraysCalls != 1 || result.changedPixels == 0 ||
                result.clearModeAtDraw || !result.framebufferGuardsPreserved || !result.vertexContentsPreserved)) {
            throw new IllegalStateException("The triangle did not produce one nonempty draw within its framebuffer guards");
        }
""",
        "triangle assertions without invented coverage count",
    )
    text = _replace_once(
        text,
        '        output.append(",\\"draw_arrays_calls\\":").append(result.drawArraysCalls);\n        output.append(",\\"clear_mode_at_draw\\":").append(result.clearModeAtDraw);',
        '        output.append(",\\"draw_arrays_calls\\":").append(result.drawArraysCalls);\n        output.append(",\\"clear_mode_at_draw\\":").append(result.clearModeAtDraw);\n        if (isTriangleCase(result.name)) {\n            output.append(",\\"triangle_vertices\\":[");\n            for (int i = 0; i < result.triangleVertices.length; i++) {\n                if (i != 0) output.append(\',\');\n                output.append(quote(hex32(Memory.getInstance().read32(VERTEX_ADDRESS + i * 4))));\n            }\n            output.append("],\\"framebuffer_guards_preserved\\":").append(result.framebufferGuardsPreserved);\n            output.append(",\\"vertex_contents_preserved\\":").append(result.vertexContentsPreserved);\n            output.append(",\\"framebuffer_guard_span_pixels\\":").append(FRAMEBUFFER_WIDTH * FRAMEBUFFER_WIDTH);\n        }',
        "triangle vertex and guard JSON",
    )
    text = _replace_once(
        text,
        '            output.append(",\\"region_sha256\\":").append(quote(result.framebufferSha256));',
        '            output.append(",\\"region_sha256\\":").append(quote(result.framebufferSha256));\n            output.append(",\\"region_byte_count\\":").append(result.framebufferRegionBytes.length);',
        "raw region byte count JSON",
    )
    old_main = """    public static void main(String[] arguments) {
        try {
            if (arguments.length != 1) {
                throw new IllegalArgumentException("Expected one fixture case: sprite, clear-sprite, transfer, transfer-stride16, or textured-sprite");
            }
            FixtureResult result = execute(arguments[0]);
            System.out.println(json(result, VideoEngine.getInstance()));
"""
    new_main = """    private static void writeRawRegion(String outputName, byte[] bytes) throws Exception {
        if (bytes == null || bytes.length != REGION_WIDTH * REGION_HEIGHT * 4) {
            throw new IllegalStateException("Expected the actual 32x32 framebuffer bytes");
        }
        Path output = Paths.get(outputName).toAbsolutePath().normalize();
        if (output.getRoot() == null || !"G:\\\\".equalsIgnoreCase(output.getRoot().toString())) {
            throw new IllegalArgumentException("Raw framebuffer output must be on G:");
        }
        if (output.getParent() == null || !Files.isDirectory(output.getParent())) {
            throw new IllegalArgumentException("Raw framebuffer output parent must already exist");
        }
        Files.write(output, bytes, StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE);
    }

    public static void main(String[] arguments) {
        try {
            if (arguments.length != 2) {
                throw new IllegalArgumentException("Expected a triangle case and a new raw G: output path");
            }
            if (!isTriangleCase(arguments[0])) {
                throw new IllegalArgumentException("Expected one of the four triangle cases");
            }
            FixtureResult result = execute(arguments[0]);
            writeRawRegion(arguments[1], result.framebufferRegionBytes);
            System.out.println(json(result, VideoEngine.getInstance()));
"""
    text = _replace_once(text, old_main, new_main, "bounded raw-frame main arguments")

    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    generated = output / "GeTriangleContractFixture.java"
    generated.write_text(text, encoding="utf-8", newline="\n")
    return generated
