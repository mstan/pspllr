#!/usr/bin/env python3
"""Build the private, derived GE renderer object.

This helper is an integrity-checked object builder.  It does not modify the
donor checkout, link a game, or claim renderer/product qualification.  The
single source transformation makes CPU-owned transfer spans pending uploads
before the donor retires GPU ownership of those rows.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path


SCHEMA = "native-ge-renderer-build.v2"
DONOR_COMMIT = "37826ab881d9a593efb842fe47adfae2e9118b5d"
FRAMEWORK_COMMIT = "6304660d9986719ed97b3b631d8e159e0716f6f2"
GE_GL_SHA256 = "11F0FD7800DD63AB02B4456F40F4B6AE1637E657D8FF8ECDB3031FCC63FD1EC3"
GE_GL_HEADER_SHA256 = "D438260354FBC35221888D9AFDF6BFA37C06B0E9A96995E95CBC0994761A5842"
DONOR_LICENSE_SHA256 = "6C0E3D033AE273F580B39B57486C532AEE12ED2D1CF69A6E7279B399F40C14EB"
FRAMEWORK_LICENSE_SHA256 = "FAE5DF829CF209894CB5BC7B284F759266CC959A9FC06734B5186C72BBC8D70D"
DRIVE_PATH = re.compile(r"^(?P<drive>[A-Za-z]):[\\/](?P<rest>.*)$")

AFTER_TRANSFER_SIGNATURE = "void GeGl::after_transfer(const TransferRect &dst) {"
BRIDGE_INCLUDE = '#include "renderer_bridge.hpp"\n'
CPU_SCOPE_STATE = """
thread_local bool g_after_cpu_framebuffer_write = false;

class CpuFramebufferWriteScope {
public:
    CpuFramebufferWriteScope() noexcept : previous_(g_after_cpu_framebuffer_write) {
        g_after_cpu_framebuffer_write = true;
    }
    ~CpuFramebufferWriteScope() noexcept { g_after_cpu_framebuffer_write = previous_; }

private:
    bool previous_;
};
"""

CPU_AFTER_TRANSFER_BRANCH = """
    if (g_after_cpu_framebuffer_write) {
        // VRAM already contains the CPU-owned transfer when this hook runs.
        // Queue every destination span on every alive overlapping surface,
        // including rows with no previous GPU ownership, before applying row
        // retirement.  The ordinary GE transfer path below remains the donor
        // implementation and keeps its narrower upload work.
        for (auto &s : surfaces_) {
            if (!s.alive) continue;
            bool flushed = false, retired = false;
            auto queue_upload = [&](const Rect &r) {
                if (r.empty()) return;
                if (!s.pending_uploads.empty()) {
                    Rect &last = s.pending_uploads.back();
                    if (last.x0 == r.x0 && last.x1 == r.x1 && last.y1 + 1 >= r.y0 && r.y1 + 1 >= last.y0) {
                        last.y0 = std::min(last.y0, r.y0);
                        last.y1 = std::max(last.y1, r.y1);
                        return;
                    }
                }
                s.pending_uploads.push_back(r);
            };
            for_each_segment(s, dst, [&](int row, int x0, int x1) {
                if (static_cast<std::size_t>(row) >= s.rows.size()) return;
                if (!flushed && batch_uses(s)) flush(); // draws recorded before the copy must not see it
                flushed = true;
                queue_upload(Rect{x0, row, x1, row});
                auto &span = s.rows[static_cast<std::size_t>(row)];
                if (span.cx1 < span.cx0 || x1 < span.cx0 || span.cx1 < x0) return;
                if (x0 <= span.cx0 && span.cx1 <= x1) {
                    span = Surface::RowSpan{};
                    retired = true;
                }
            });
            if (retired) recompute_bounds(s);
            if (s.pending_uploads.size() > 64u) apply_pending_uploads(s);
        }
        return;
    }
"""

CPU_BRIDGE_FUNCTION = """
void after_cpu_framebuffer_write(GeGl &gl, const TransferRect &dst) {
    CpuFramebufferWriteScope scope;
    gl.after_transfer(dst);
}
"""


ORIGINAL_AFTER_TRANSFER = """void GeGl::after_transfer(const TransferRect &dst) {
    // Only pixels inside what the GPU has drawn matter: copies elsewhere (for
    // example textures packed into the unused part of a framebuffer stride) are
    // read from VRAM directly.  A copy covering a row's whole drawn extent
    // retires that row: VRAM is the truth there again and nothing is uploaded.
    for (auto &s : surfaces_) {
        if (!s.alive || s.content.empty()) continue;
        bool flushed = false, retired = false;
        Rect partial;
        for_each_segment(s, dst, [&](int row, int x0, int x1) {
            if (static_cast<std::size_t>(row) >= s.rows.size()) return;
            auto &span = s.rows[static_cast<std::size_t>(row)];
            if (span.cx1 < span.cx0 || x1 < span.cx0 || span.cx1 < x0) return;
            if (!flushed && batch_uses(s)) flush(); // draws recorded before the copy must not see it
            flushed = true;
            if (x0 <= span.cx0 && span.cx1 <= x1) {
                span = Surface::RowSpan{};
                retired = true;
                return;
            }
            partial.add(std::max(x0, span.cx0), row, std::min(x1, span.cx1), row);
        });
        if (retired) recompute_bounds(s);
        if (!partial.empty()) {
            // One rectangle per copy keeps the number of GL uploads low.
            if (!s.pending_uploads.empty()) {
                Rect &last = s.pending_uploads.back();
                if (last.x0 == partial.x0 && last.x1 == partial.x1 && last.y1 + 1 >= partial.y0 && partial.y1 + 1 >= last.y0) {
                    last.y0 = std::min(last.y0, partial.y0);
                    last.y1 = std::max(last.y1, partial.y1);
                    partial = Rect{};
                }
            }
            if (!partial.empty()) s.pending_uploads.push_back(partial);
        }
        if (s.pending_uploads.size() > 64u) apply_pending_uploads(s);
    }
}
"""


def wsl_path(path: Path | str) -> str:
    value = str(path)
    match = DRIVE_PATH.match(value)
    if match:
        rest = match.group("rest").replace("\\", "/")
        return f"/mnt/{match.group('drive').lower()}/{rest}"
    return value.replace("\\", "/")


def run_wsl(argv: list[str]) -> subprocess.CompletedProcess[str]:
    command = ["wsl.exe", "--exec", *argv]
    try:
        return subprocess.run(command, check=True, text=True, capture_output=True)
    except subprocess.CalledProcessError as error:
        if error.stdout:
            print(error.stdout, end="")
        if error.stderr:
            print(error.stderr, end="", file=sys.stderr)
        raise


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def relative_or_absolute(path: Path, root: Path) -> str:
    try:
        return path.resolve().relative_to(root.resolve()).as_posix()
    except ValueError:
        return path.resolve().as_posix()


def is_inside(path: Path, root: Path) -> bool:
    try:
        path.resolve().relative_to(root.resolve())
    except ValueError:
        return False
    return True


def require_file(path: Path, label: str) -> None:
    if not path.is_file():
        raise SystemExit(f"missing {label}: {path}")


def require_hash(path: Path, expected: str, label: str) -> str:
    actual = sha256_file(path)
    if actual != expected:
        raise SystemExit(f"{label} SHA-256 changed: expected {expected}, got {actual}")
    return actual


def derive_source(source: str) -> str:
    if source.count(ORIGINAL_AFTER_TRANSFER) != 1:
        raise SystemExit("frozen ge_gl.cpp does not contain exactly one expected after_transfer body")
    include_line = '#include "ge_gl.hpp"\n'
    if source.count(include_line) != 1:
        raise SystemExit("frozen ge_gl.cpp does not contain exactly one ge_gl.hpp include")
    namespace_line = "namespace pspweb {\nnamespace {\n"
    if source.count(namespace_line) != 1:
        raise SystemExit("frozen ge_gl.cpp namespace anchor changed")
    derived_function = (
        AFTER_TRANSFER_SIGNATURE
        + CPU_AFTER_TRANSFER_BRANCH
        + ORIGINAL_AFTER_TRANSFER[len(AFTER_TRANSFER_SIGNATURE):]
        + CPU_BRIDGE_FUNCTION
    )
    derived = source.replace(ORIGINAL_AFTER_TRANSFER, derived_function, 1)
    derived = derived.replace(include_line, include_line + BRIDGE_INCLUDE, 1)
    derived = derived.replace(namespace_line, namespace_line + CPU_SCOPE_STATE, 1)
    return derived


def parse_args() -> argparse.Namespace:
    script = Path(__file__).resolve()
    worktree = script.parents[2]
    workspace = worktree.parent
    default_candidate = workspace / "research" / "donor-gow-20261020" / "native-donor-candidate"
    default_overlay = default_candidate / "overlay" / "PSPRecomp"
    default_output = workspace / "research" / "native-renderer-20261020" / "public-ge-renderer-build-v2"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--worktree", type=Path, default=worktree)
    parser.add_argument("--overlay-root", type=Path, default=default_overlay)
    parser.add_argument("--candidate-manifest", type=Path, default=default_candidate / "candidate-manifest.json")
    parser.add_argument("--framework-root", type=Path, default=workspace / "refs" / "psp-web-recomp-20261020" / "PSPRecomp")
    parser.add_argument("--output-dir", type=Path, default=default_output)
    parser.add_argument("--receipt", type=Path)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    script_checkout = Path(__file__).resolve().parents[2]
    worktree = args.worktree.resolve()
    workspace = worktree.parent
    overlay = args.overlay_root.resolve()
    candidate_manifest = args.candidate_manifest.resolve()
    framework_root = args.framework_root.resolve()
    output_dir = args.output_dir.resolve()
    receipt_path = (args.receipt or output_dir / "native-ge-renderer-build.v2.json").resolve()

    source_roots = [script_checkout, worktree, overlay, framework_root, candidate_manifest.parent]
    if any(is_inside(output_dir, root) for root in source_roots):
        raise SystemExit(f"output directory is inside a source checkout: {output_dir}")
    if any(is_inside(receipt_path, root) for root in source_roots):
        raise SystemExit(f"receipt is inside a source checkout: {receipt_path}")
    if output_dir.exists():
        raise SystemExit(f"output directory already exists; refusing overwrite: {output_dir}")
    if receipt_path.exists():
        raise SystemExit(f"receipt already exists; refusing overwrite: {receipt_path}")

    source = overlay / "profiles" / "web" / "host" / "ge_gl.cpp"
    header = overlay / "profiles" / "web" / "host" / "ge_gl.hpp"
    api_header = worktree / "tools" / "native_renderer" / "renderer_bridge.hpp"
    require_file(source, "frozen ge_gl.cpp")
    require_file(header, "frozen ge_gl.hpp")
    require_file(api_header, "renderer bridge header")
    require_file(candidate_manifest, "candidate manifest")
    require_file(framework_root / "LICENSE", "framework MIT license")
    manifest = json.loads(candidate_manifest.read_text(encoding="utf-8"))
    donor_pin = manifest.get("donor", {}).get("commit")
    framework_pin = manifest.get("framework", {}).get("observed_commit")
    if donor_pin != DONOR_COMMIT:
        raise SystemExit(f"candidate donor pin changed: expected {DONOR_COMMIT}, got {donor_pin}")
    if framework_pin != FRAMEWORK_COMMIT:
        raise SystemExit(f"candidate framework pin changed: expected {FRAMEWORK_COMMIT}, got {framework_pin}")
    candidate_root = candidate_manifest.parent
    donor_license = candidate_root / "overlay" / "LICENSE"
    require_file(donor_license, "donor MIT license")
    donor_license_hash = require_hash(donor_license, DONOR_LICENSE_SHA256, "donor MIT license")
    framework_license_hash = require_hash(framework_root / "LICENSE", FRAMEWORK_LICENSE_SHA256, "framework MIT license")

    original_hashes = {
        "ge_gl_cpp": require_hash(source, GE_GL_SHA256, "frozen ge_gl.cpp"),
        "ge_gl_header": require_hash(header, GE_GL_HEADER_SHA256, "frozen ge_gl.hpp"),
    }
    api_header_hash = sha256_file(api_header)
    builder = Path(__file__).resolve()
    builder_hash = sha256_file(builder)
    derived_text = derive_source(source.read_text(encoding="utf-8"))

    output_dir.mkdir(parents=True, exist_ok=False)
    derived_dir = output_dir / "derived"
    object_dir = output_dir / "objects"
    derived_dir.mkdir()
    object_dir.mkdir()
    derived_source = derived_dir / "ge_gl.cpp"
    object_path = object_dir / "ge_gl.cpp.o"
    derived_source.write_text(derived_text, encoding="utf-8", newline="\n")
    derived_hash = sha256_file(derived_source)

    include_dirs = [worktree / "tools" / "native_renderer", overlay / "include", overlay / "profiles" / "web" / "host"]
    for directory in include_dirs:
        result = run_wsl(["test", "-d", wsl_path(directory)])
        if result.returncode != 0:
            raise SystemExit(f"missing WSL include directory: {directory}")
    compiler = "/usr/bin/g++"
    flags = ["-O3", "-DNDEBUG", "-std=c++20", "-Wall", "-Wextra", "-Wpedantic"]
    command = [
        compiler,
        *flags,
        *(flag for directory in include_dirs for flag in ("-I", wsl_path(directory))),
        "-c",
        wsl_path(derived_source),
        "-o",
        wsl_path(object_path),
    ]
    run_wsl(command)
    require_file(object_path, "derived ge_gl object")

    if sha256_file(source) != original_hashes["ge_gl_cpp"] or sha256_file(header) != original_hashes["ge_gl_header"]:
        raise SystemExit("frozen renderer source/header changed during build; refusing receipt")
    if sha256_file(api_header) != api_header_hash:
        raise SystemExit("renderer bridge header changed during build; refusing receipt")
    if sha256_file(derived_source) != derived_hash:
        raise SystemExit("derived renderer source changed during build; refusing receipt")
    if sha256_file(builder) != builder_hash:
        raise SystemExit("builder changed during build; refusing receipt")

    receipt = {
        "schema": SCHEMA,
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "scope": "object build only; private derived donor patch; no game linker or product qualification",
        "original_sources": {
            "ge_gl_cpp": {"path": relative_or_absolute(source, workspace), "sha256": original_hashes["ge_gl_cpp"]},
            "ge_gl_header": {"path": relative_or_absolute(header, workspace), "sha256": original_hashes["ge_gl_header"]},
        },
        "builder": {"path": relative_or_absolute(builder, workspace), "sha256": builder_hash},
        "api_header": {"path": relative_or_absolute(api_header, workspace), "sha256": api_header_hash},
        "derived_source": {"path": relative_or_absolute(derived_source, workspace), "sha256": derived_hash},
        "object": {"role": "ge_gl", "path": relative_or_absolute(object_path, workspace), "sha256": sha256_file(object_path)},
        "donor_commit": DONOR_COMMIT,
        "framework_commit": FRAMEWORK_COMMIT,
        "compile_command": command,
        "include_dirs": [wsl_path(directory) for directory in include_dirs],
        "license_notices": {
            "donor_mit": {"path": relative_or_absolute(donor_license, workspace), "sha256": donor_license_hash},
            "framework_mit": {"path": relative_or_absolute(framework_root / "LICENSE", workspace), "sha256": framework_license_hash},
        },
        "patch": {
            "target": "GeGl::after_transfer",
            "behavior": "ordinary GE transfers retain donor after_transfer; scoped CPU framebuffer writes queue every destination span before ownership retirement",
            "source_guard": "exact frozen source hash and exact original function body",
        },
    }
    receipt_path.parent.mkdir(parents=True, exist_ok=True)
    receipt_path.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(json.dumps(receipt, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
