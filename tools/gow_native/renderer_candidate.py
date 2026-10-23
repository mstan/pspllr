#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build and exact-check a narrow software-raster fast path for the owned GoW donor.

All generated sources, compiler outputs, receipts, and pixel corpus outputs stay
under a fresh renderer-* directory in the private G: task root. The pinned donor
checkout and its existing profile build are read-only inputs.
"""
from __future__ import annotations

import sys
sys.dont_write_bytecode = True

import argparse
import hashlib
import json
import os
import platform
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import time
from typing import Any

from sysmem_contract import (compile_command_from_tlog, direct_link_inputs, digest,
                             read_tlog, run_process, vs_environment)


TASK_ROOT_DEFAULT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
DONOR_COMMIT = "ef886b037bf936921835f563e03008dea87dfa3e"
RT_GESOFT_SHA256 = "287a93191645a9ac90fdba2ba6bcf8741742298c025cd94272cbb242692606ff"
COROUTINE_RECEIPT_SHA256 = "65c4b4cbe76d70a4d6709639a02359546253e1036524bc1d247e25cab7bddf63"
COROUTINE_SAVE_FRAME_ANCHOR = b"    save_frame(c, frame);"
COROUTINE_SOURCE_FRAME_INSERT = (
    b"\n    c->r[8] = frame;  /* match the original switch's caller-frame $t0 */")

PUT_PIXEL = (b"static void put_pixel(Ctx *cx, int x, int y, int z, int fog, "
             b"const int cin[4]) {")
FOG_ANCHOR = b"static inline int fog_value(float f) {"
CTX_ANCHOR = b"    uint64_t shaded, written;"
JOB_STATE_ANCHOR = b"            cx->rs = &g_states[j->state];"


FAST_PIXEL_WRAPPER = b'''static int renderer_simple_pixel_state(const Raster *rs) {
    int expected_bpp = rs->fmt == 3 ? 4 : 2;
    return !rs->clear && rs->afunc == CMP_ALWAYS && !rs->ctest && !rs->blend && !rs->logic &&
           rs->fmt >= 0 && rs->fmt <= 3 && rs->bpp == expected_bpp;
}

#ifdef RT_PIXEL_CORPUS_CANDIDATE
static uint64_t g_renderer_corpus_fast_hits;
#endif
#ifdef RT_PIXEL_CORPUS_INJECT_WRONG_WRITE
static int g_renderer_corpus_bad_write_pending = 1;
#endif

/* For the common opaque/no-test/no-blend states, retain the donor's order and
 * helper routines while omitting the disabled alpha/color, blend, logic, and
 * clear branches. Fog, depth, stencil, masks, and framebuffer conversion stay
 * on their original operations. */
static void put_pixel(Ctx *cx, int x, int y, int z, int fog, const int cin[4]) {
    const Raster *rs = cx->rs;
    int c[4];
    if (!cx->renderer_simple) {
        put_pixel_generic(cx, x, y, z, fog, cin);
        return;
    }
#ifdef RT_PIXEL_CORPUS_CANDIDATE
    g_renderer_corpus_fast_hits++;
#endif
    cx->shaded++;
    for (int i = 0; i < 4; i++) c[i] = iclamp(cin[i], 0, 255);
    if (rs->depth_range && (z < rs->minz || z > rs->maxz)) return;
    if (rs->fog)
        for (int i = 0; i < 3; i++) c[i] = (c[i] * fog + (int)((rs->fogcol >> (8 * i)) & 0xFF) * (255 - fog) + 255) >> 8;

    uint8_t *fp = rs->fb + ((size_t)y * rs->fbstride + x) * rs->bpp;
    uint16_t *zp = (uint16_t *)(rs->zb + ((size_t)y * rs->zbstride + x) * 2);
    uint32_t raw_old, old = read_fb(rs, fp, &raw_old);
    int st = stencil_of(rs, old);
    if (rs->stest) {
        int sv = rs->smask != 0xFF ? st & rs->smask : st, ref = rs->sref & rs->smask;
        if (!cmp(rs->sfunc, ref, sv)) {
            write_stencil(rs, fp, raw_old, stencil_op(rs, rs->sfail, st));
            return;
        }
        if (rs->zfunc != CMP_ALWAYS && !cmp(rs->zfunc, z, *zp)) {
            write_stencil(rs, fp, raw_old, stencil_op(rs, rs->zfail, st));
            return;
        }
        st = stencil_op(rs, rs->zpass, st);
    } else if (rs->zfunc != CMP_ALWAYS && !cmp(rs->zfunc, z, *zp)) {
        return;
    }
    if (rs->zwrite) *zp = (uint16_t)z;
    uint32_t nc = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)st << 24;
    write_fb(rs, fp, nc, raw_old, rs->wmask);
#ifdef RT_PIXEL_CORPUS_INJECT_WRONG_WRITE
    if (g_renderer_corpus_bad_write_pending) {
        fp[0] ^= 1u;
        g_renderer_corpus_bad_write_pending = 0;
    }
#endif
    cx->written++;
}
'''


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def inside(path: Path, parent: Path) -> bool:
    try:
        path.resolve().relative_to(parent.resolve())
        return True
    except ValueError:
        return False


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8", newline="\n")


def run_capture(command: list[str], *, cwd: Path, env: dict[str, str],
                stdout_path: Path, stderr_path: Path, timeout: float = 60) -> None:
    result = subprocess.run(command, cwd=cwd, env=env, capture_output=True, timeout=timeout)
    stdout_path.write_bytes(result.stdout)
    stderr_path.write_bytes(result.stderr)
    if result.returncode:
        raise RuntimeError(f"Command failed ({result.returncode}): {command!r}; see {stderr_path}")


def link_object(linker: Path, obj: Path, exe: Path, *, cwd: Path,
                env: dict[str, str], output: Path, label: str) -> list[str]:
    command = [str(linker), "/MACHINE:X64", "/SUBSYSTEM:CONSOLE", "/OPT:REF",
               "/OPT:ICF", "/INCREMENTAL:NO", "/OUT:" + str(exe), str(obj)]
    run_process(command, cwd=cwd, env=env, output=output, label=label)
    return command


def add_corpus_include(source: bytes) -> bytes:
    return source.rstrip(b"\r\n") + b'\n\n#include "renderer_corpus.c"\n'


def derive_source_frame_coroutine(source: bytes) -> bytes:
    if source.count(COROUTINE_SAVE_FRAME_ANCHOR) != 1:
        raise ValueError("Pinned rt_coro save_frame anchor was absent or ambiguous")
    return source.replace(COROUTINE_SAVE_FRAME_ANCHOR,
                          COROUTINE_SAVE_FRAME_ANCHOR + COROUTINE_SOURCE_FRAME_INSERT, 1)


def normalized_hash_map(mapping: dict[str, str]) -> dict[str, str]:
    return {os.path.normcase(os.path.normpath(str(Path(path).resolve()))): str(value).lower()
            for path, value in mapping.items()}


def derive_candidate(source: bytes) -> tuple[bytes, str]:
    if source.count(PUT_PIXEL) != 1:
        raise ValueError("Pinned put_pixel declaration anchor was absent or ambiguous")
    if source.count(CTX_ANCHOR) != 1:
        raise ValueError("Pinned Ctx declaration anchor was absent or ambiguous")
    if source.count(JOB_STATE_ANCHOR) != 1:
        raise ValueError("Pinned run_jobs state anchor was absent or ambiguous")
    start = source.index(PUT_PIXEL)
    end = source.index(FOG_ANCHOR, start)
    generic = source[start:end]
    renamed = generic.replace(PUT_PIXEL, PUT_PIXEL.replace(b"put_pixel(", b"put_pixel_generic("), 1)
    if renamed == generic:
        raise ValueError("Could not preserve and rename the original generic pixel function")
    actual_generic = renamed
    replacement = (source[:start] + actual_generic + b"\n" + FAST_PIXEL_WRAPPER + b"\n" + source[end:])
    replacement = replacement.replace(CTX_ANCHOR, CTX_ANCHOR + b"\n    int renderer_simple;", 1)
    replacement = replacement.replace(
        JOB_STATE_ANCHOR,
        JOB_STATE_ANCHOR + b"\n            cx->renderer_simple = renderer_simple_pixel_state(cx->rs);", 1)
    # Confirm the preserved function body differs only by its symbol name.
    check_start = replacement.index(PUT_PIXEL.replace(b"put_pixel(", b"put_pixel_generic("))
    if replacement[check_start:check_start + len(renamed)] != renamed:
        raise ValueError("Generic donor body changed during derivation")
    return replacement, hashlib.sha256(renamed).hexdigest()


def parse_state_profile(path: Path | None) -> dict[str, Any] | None:
    if path is None or not path.is_file():
        return None
    text = path.read_text(encoding="utf-8", errors="replace")
    row = re.compile(
        r"^\s*(?P<share>[0-9]+\.[0-9]+)%\s+fb(?P<fmt>[0-9]+)\s+c(?P<clear>[0-9]+)"
        r"\s+t[0-9]+\s+g[0-9]+\s+\|.*?\|\s+bl(?P<blend>[0-9]+)"
        r"\s+[0-9]+\s+[0-9]+\s+[0-9]+\s+\|\s+z(?P<zfunc>[0-9]+)"
        r"\s+w(?P<zwrite>[0-9]+)"
        r"\s+at(?P<atest>[0-9]+)\s+fog(?P<fog>[0-9]+)\s+st(?P<stest>[0-9]+)"
        r"\s+ct(?P<ctest>[0-9]+)\s+lo(?P<logic>[0-9]+)\s+m(?P<mask>[0-9]+)$")
    parsed: list[dict[str, Any]] = []
    for line in text.splitlines():
        match = row.match(line)
        if not match:
            continue
        values = match.groupdict()
        item = {key: float(value) if key == "share" else int(value)
                for key, value in values.items()}
        item["eligible"] = (item["fmt"] in (0, 1, 2, 3) and not item["clear"] and
                            not item["atest"] and not item["ctest"] and
                            not item["blend"] and not item["logic"])
        parsed.append(item)
    if not parsed:
        return {"path": str(path.resolve()), "sha256": sha256(path), "parsed_rows": 0,
                "eligible_estimated_pixel_area_pct": None}
    reported = sum(item["share"] for item in parsed)
    eligible = sum(item["share"] for item in parsed if item["eligible"])
    return {
        "path": str(path.resolve()), "sha256": sha256(path), "parsed_rows": len(parsed),
        "reported_top_rows_area_pct": round(reported, 3),
        "eligible_reported_area_pct": round(eligible, 3),
        "eligible_share_of_reported_pct": round(100.0 * eligible / reported, 3) if reported else 0.0,
        "rows": parsed,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--task-root", type=Path, default=TASK_ROOT_DEFAULT)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--build", type=Path)
    parser.add_argument("--profile-receipt", type=Path)
    parser.add_argument("--coroutine-receipt", type=Path, required=True)
    parser.add_argument("--state-profile", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    task_root = args.task_root.resolve()
    source_root = task_root / "upstream"
    source = (args.source or source_root / "runtime" / "rt_gesoft.c").resolve()
    build = (args.build or source_root / "build" / "cmake_full").resolve()
    profile_receipt_path = (args.profile_receipt or task_root / "profile-correct-01" / "receipt.json").resolve()
    coroutine_receipt_path = args.coroutine_receipt.resolve()
    state_profile = (args.state_profile or task_root / "renderer-route-state-01" / "stdout.log").resolve()
    output = args.output.resolve()

    if task_root.drive.upper() != "G:" or task_root.name != "gow-exact-candidate-20261022":
        parser.error("Task root must be the assigned private G: GoW candidate root")
    if not inside(source, source_root) or source.name != "rt_gesoft.c":
        parser.error("Source must be the pinned upstream runtime/rt_gesoft.c")
    if not inside(build, source_root / "build"):
        parser.error("Build input must remain inside the pinned upstream build tree")
    if not inside(profile_receipt_path, task_root):
        parser.error("Profile receipt must remain inside the private task root")
    if not inside(coroutine_receipt_path, task_root):
        parser.error("Coroutine contract receipt must remain inside the private task root")
    if output.drive.upper() != "G:" or output.parent != task_root or not output.name.startswith("renderer-"):
        parser.error("Output must be a fresh renderer-* directory directly under the private G: task root")
    if output.exists():
        parser.error(f"Refusing to overwrite existing output: {output}")
    if (not profile_receipt_path.is_file() or not coroutine_receipt_path.is_file() or
            not source.is_file()):
        parser.error("Missing pinned source, corrected profile receipt, or coroutine contract receipt")

    pinned_sha = sha256(source)
    if pinned_sha != RT_GESOFT_SHA256:
        parser.error(f"Pinned rt_gesoft.c hash changed: {pinned_sha}")
    git = shutil.which("git")
    if not git:
        parser.error("git is required to confirm the pinned donor checkout")
    commit = subprocess.run([git, "-C", str(source_root), "rev-parse", "HEAD"],
                            check=True, capture_output=True, text=True).stdout.strip()
    if commit != DONOR_COMMIT:
        parser.error(f"Pinned donor checkout changed: {commit}")

    profile = json.loads(profile_receipt_path.read_text(encoding="utf-8"))
    if profile.get("pin") != DONOR_COMMIT or profile.get("game_id") != "UCUS98653":
        parser.error("Corrected UCUS98653 profile receipt identity mismatch")
    profile_receipt_sha = sha256(profile_receipt_path)
    baseline_exe = Path(profile["executable"]).resolve()
    if not inside(baseline_exe, task_root) or sha256(baseline_exe) != profile.get("executable_sha256"):
        parser.error("Corrected profile executable failed its receipt identity")
    image = source_root / "build" / "gen" / "UCUS98653_full" / "image.bin"
    if sha256(image) != profile.get("owned_image_sha256"):
        parser.error("Corrected profile image differs from its receipt")

    coroutine_receipt_sha = sha256(coroutine_receipt_path)
    if coroutine_receipt_sha != COROUTINE_RECEIPT_SHA256:
        parser.error("Coroutine contract receipt is not the pinned root-reviewed corrected closure")
    coroutine_receipt = json.loads(coroutine_receipt_path.read_text(encoding="utf-8"))
    if (coroutine_receipt.get("schema") != "psprecomp.gow-coroutine.native-contract.v1" or
            coroutine_receipt.get("status") != "completed" or
            coroutine_receipt.get("pin") != DONOR_COMMIT):
        parser.error("Corrected coroutine receipt identity mismatch")
    if not coroutine_receipt.get("positive", {}).get("matched") or not coroutine_receipt.get(
            "different_sp_positive", {}).get("matched"):
        parser.error("Corrected coroutine receipt lacks passing normal and different-SP comparisons")
    if not coroutine_receipt.get("negative_frame", {}).get("rejected") or not coroutine_receipt.get(
            "negative_register", {}).get("rejected"):
        parser.error("Corrected coroutine receipt lacks its wrong-frame and wrong-register rejection probes")
    if coroutine_receipt.get("owned_image_sha256") != profile.get("owned_image_sha256"):
        parser.error("Corrected coroutine receipt image differs from the selected-game profile")

    selected_profile_identity = coroutine_receipt.get("selected_profile_identity", {})
    if (os.path.normcase(str(Path(selected_profile_identity.get("path", "")).resolve())) !=
            os.path.normcase(str(profile_receipt_path)) or
            str(selected_profile_identity.get("sha256", "")).lower() != profile_receipt_sha):
        parser.error("Coroutine contract was not reviewed against this exact selected-game profile receipt")
    coroutine_build = coroutine_receipt.get("build", {})
    build_profile_identity = coroutine_build.get("selected_profile_receipt", {})
    if (os.path.normcase(str(Path(build_profile_identity.get("path", "")).resolve())) !=
            os.path.normcase(str(profile_receipt_path)) or
            str(build_profile_identity.get("sha256", "")).lower() != profile_receipt_sha):
        parser.error("Corrected coroutine build receipt does not bind this selected-game profile")
    if (normalized_hash_map(profile.get("baseline_direct_inputs", {})) !=
            normalized_hash_map(coroutine_build.get("baseline_direct_inputs", {}))):
        parser.error("Profile and corrected-coroutine receipts were built from different baseline link inputs")

    profile_objects: dict[str, dict[str, str]] = {}
    root_selected_objects = normalized_hash_map(coroutine_build.get("selected_profile_objects", {}))
    corrected_game_variant = coroutine_build.get("variants", {}).get("corrected_whole_game", {})
    corrected_variant_inputs = corrected_game_variant.get("linked_inputs", [])
    for generated_name in ("code_059.c", "module_info.c"):
        object_path = (profile_receipt_path.parent /
                       (Path(generated_name).stem + ".obj")).resolve()
        expected_hash = str(profile.get("objects", {}).get(generated_name, "")).lower()
        normalized_path = os.path.normcase(str(object_path))
        if (not expected_hash or not inside(object_path, task_root) or
                not object_path.is_file() or sha256(object_path) != expected_hash or
                root_selected_objects.get(normalized_path) != expected_hash):
            parser.error(f"Selected profile object failed receipt identity: {object_path.name}")
        witnessed = [item for item in corrected_variant_inputs
                     if os.path.normcase(str(Path(item.get("path", "")).resolve())) == normalized_path and
                     item.get("role") == "selected-game-profile" and
                     str(item.get("sha256", "")).lower() == expected_hash]
        if len(witnessed) != 1:
            parser.error(f"Corrected coroutine build did not link exactly this profile object: {object_path.name}")
        profile_objects[generated_name] = {"path": str(object_path), "sha256": expected_hash}

    if (len([item for item in corrected_variant_inputs
             if item.get("role") == "selected-game-profile"]) != 2):
        parser.error("Corrected coroutine build links an unexpected selected-profile object set")
    corrected_profile_identity = corrected_game_variant.get("selected_game_profile", {})
    if (corrected_profile_identity.get("game_id") != "UCUS98653" or
            os.path.normcase(str(Path(corrected_profile_identity.get("path", "")).resolve())) !=
            os.path.normcase(str(profile_receipt_path)) or
            str(corrected_profile_identity.get("sha256", "")).lower() != profile_receipt_sha):
        parser.error("Corrected coroutine executable receipt does not bind the selected-game profile")
    corrected_link_response = Path(corrected_game_variant.get("link_response", "")).resolve()
    if (not inside(corrected_link_response, task_root) or not corrected_link_response.is_file() or
            sha256(corrected_link_response) !=
            str(corrected_game_variant.get("link_response_sha256", "")).lower()):
        parser.error("Corrected coroutine root-review link response failed its receipt hash")
    rt_coro_source = source_root / "runtime" / "rt_coro.c"
    if sha256(rt_coro_source) != coroutine_receipt.get("donor_identity", {}).get("rt_coro_sha256"):
        parser.error("Pinned rt_coro.c source differs from the reviewed coroutine receipt")
    expected_coroutine_source = derive_source_frame_coroutine(rt_coro_source.read_bytes())
    correction = coroutine_receipt.get("native_r8_correction", {})
    if (not correction.get("load_frame_unchanged") or
            "c->r[8] = frame" not in correction.get("derived_source", "")):
        parser.error("Corrected coroutine receipt does not describe the reviewed source-frame $t0 fix")
    coro_inputs = [item for item in corrected_variant_inputs
                   if Path(item.get("path", "")).name.lower() == "rt_coro_source_frame.obj" and
                   item.get("role") == "private-derived-rt_coro"]
    if len(coro_inputs) != 1:
        parser.error("Corrected coroutine whole-game variant does not link exactly one source-frame rt_coro object")
    coro_object_path = Path(coro_inputs[0]["path"]).resolve()
    coro_object_sha = str(coro_inputs[0].get("sha256", "")).lower()
    compiled_coro = [entry for entry in coroutine_build.get("compiled_objects", [])
                     if os.path.normcase(str(Path(entry.get("object", "")).resolve())) ==
                     os.path.normcase(str(coro_object_path))]
    if (not inside(coro_object_path, task_root) or not coro_object_path.is_file() or
            sha256(coro_object_path) != coro_object_sha or len(compiled_coro) != 1 or
            compiled_coro[0].get("exit_code") != 0):
        parser.error("Corrected rt_coro object failed the root-reviewed compile/link receipt")
    coro_source_path = Path(compiled_coro[0]["source"]).resolve()
    if (not inside(coro_source_path, task_root) or not coro_source_path.is_file() or
            coro_source_path.read_bytes() != expected_coroutine_source or
            sha256(coro_source_path) != str(compiled_coro[0].get("source_sha256", "")).lower()):
        parser.error("Corrected rt_coro source is not the exact one-line derivation from the pinned donor")
    expected_root_inputs = normalized_hash_map(coroutine_build.get("baseline_direct_inputs", {}))
    root_replacements = [
        ("gow_rt.dir\\release\\code_059.obj", profile_objects["code_059.c"]),
        ("gow_rt.dir\\release\\module_info.obj", profile_objects["module_info.c"]),
        ("gow_rt.dir\\release\\rt_coro.obj",
         {"path": str(coro_object_path), "sha256": coro_object_sha}),
    ]
    for suffix, replacement in root_replacements:
        matching_baseline = [path for path in expected_root_inputs if path.endswith(suffix)]
        if len(matching_baseline) != 1:
            parser.error(f"Root-reviewed corrected link closure has an ambiguous baseline {suffix} input")
        del expected_root_inputs[matching_baseline[0]]
        expected_root_inputs[os.path.normcase(str(Path(replacement["path"]).resolve()))] = replacement["sha256"]
    witnessed_root_inputs = normalized_hash_map({
        str(item.get("path", "")): str(item.get("sha256", ""))
        for item in corrected_variant_inputs
    })
    if expected_root_inputs != witnessed_root_inputs:
        parser.error("Root-reviewed corrected coroutine link closure changed an unqualified donor input")
    corrected_coroutine_exe = Path(corrected_game_variant.get("executable", "")).resolve()
    if (not inside(corrected_coroutine_exe, task_root) or not corrected_coroutine_exe.is_file() or
            sha256(corrected_coroutine_exe) != str(corrected_game_variant.get("executable_sha256", "")).lower()):
        parser.error("Root-reviewed corrected-coroutine whole-game executable failed its receipt identity")
    if not inside(state_profile, task_root) or not state_profile.is_file():
        parser.error("A completed private RT_GE_STATE_STATS route profile is required")
    route_states = parse_state_profile(state_profile)
    if not route_states or not route_states.get("parsed_rows"):
        parser.error("The route state profile did not contain parseable raster-state records")
    if (route_states.get("eligible_reported_area_pct") or 0.0) < 20.0:
        parser.error("The measured supported state family covers too little reported pixel area")

    output.mkdir(parents=True, exist_ok=False)
    for name in ("tmp", "appdata", "localappdata", "home", "corpus", "production", "benchmark"):
        (output / name).mkdir(exist_ok=True)
    for name in ("cache", "config", "data"):
        (output / "localappdata" / name).mkdir(exist_ok=True)
    (output / "appdata" / "config").mkdir(exist_ok=True)
    env = os.environ.copy()
    for key, name in (("TEMP", "tmp"), ("TMP", "tmp"), ("APPDATA", "appdata"),
                      ("LOCALAPPDATA", "localappdata"), ("HOME", "home"),
                      ("USERPROFILE", "home"), ("TMPDIR", "tmp")):
        env[key] = str(output / name)
    env["XDG_CACHE_HOME"] = str(output / "localappdata" / "cache")
    env["XDG_CONFIG_HOME"] = str(output / "appdata" / "config")
    env["XDG_DATA_HOME"] = str(output / "localappdata" / "data")
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["RT_GE_THREADS"] = "1"
    for key in ("CL", "_CL_", "LINK", "_LINK_"):
        env.pop(key, None)

    original_bytes = source.read_bytes()
    candidate_bytes, generic_sha = derive_candidate(original_bytes)
    public_corpus = Path(__file__).resolve().with_name("renderer_corpus.c")
    corpus_bytes = public_corpus.read_bytes()
    production_source = output / "production" / "rt_gesoft.c"
    production_source.write_bytes(candidate_bytes)
    corpus_root = output / "corpus"
    reference_dir, candidate_dir, mutant_dir = (
        corpus_root / "reference", corpus_root / "candidate", corpus_root / "mutant")
    for directory in (reference_dir, candidate_dir, mutant_dir):
        directory.mkdir()
        (directory / "renderer_corpus.c").write_bytes(corpus_bytes)
    reference_source = reference_dir / "rt_gesoft.c"
    candidate_test_source = candidate_dir / "rt_gesoft.c"
    mutant_test_source = mutant_dir / "rt_gesoft.c"
    reference_source.write_bytes(add_corpus_include(original_bytes))
    candidate_test_source.write_bytes(add_corpus_include(candidate_bytes))
    mutant_test_source.write_bytes(add_corpus_include(candidate_bytes))

    initialized_env, cl, linker = vs_environment(output, env)
    tlogs = build / "gow_rt.dir" / "Release" / "gow_rt.tlog"
    cl_tlog = tlogs / "CL.command.1.tlog"
    link_tlog = tlogs / "link.command.1.tlog"
    if not cl_tlog.is_file() or not link_tlog.is_file():
        parser.error("Pinned Release compile/link logs are missing")

    production_dir = output / "production"
    compile_candidate, _ = compile_command_from_tlog(
        cl_tlog, source, production_source, production_dir, stem="renderer")
    compile_candidate[0] = str(cl)
    run_process(compile_candidate, cwd=build, env=initialized_env,
                output=production_dir, label="compile-renderer")

    link_lines = read_tlog(link_tlog)
    if len(link_lines) < 4:
        parser.error("Pinned Release link log is incomplete")
    link_flags = link_lines[1]
    for option, extension in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
        link_flags, count = re.subn(
            r"(?i)/" + option + r':"[^"]+"',
            lambda _match, o=option, e=extension: f'/{o}:"{output / ("gow-renderer-candidate." + e)}"',
            link_flags, count=1)
        if count != 1:
            parser.error(f"Pinned link output option is absent or ambiguous: {option}")
    objects = link_lines[2:]
    baseline_inputs = direct_link_inputs(link_tlog, build)
    input_hashes_before = {str(path): digest(path) for path in baseline_inputs}
    if (normalized_hash_map(input_hashes_before) !=
            normalized_hash_map(profile.get("baseline_direct_inputs", {}))):
        parser.error("Corrected profile receipt baseline link inputs differ from the pinned Release link")
    candidate_object = production_dir / "rt_gesoft.obj"
    replacement_specs = [
        ("rt_gesoft", "gow_rt.dir\\release\\rt_gesoft.obj", candidate_object,
         "derived renderer", sha256(candidate_object)),
        ("code_059", "gow_rt.dir\\release\\code_059.obj",
         Path(profile_objects["code_059.c"]["path"]), "selected game profile",
         profile_objects["code_059.c"]["sha256"]),
        ("module_info", "gow_rt.dir\\release\\module_info.obj",
         Path(profile_objects["module_info.c"]["path"]), "selected game profile",
         profile_objects["module_info.c"]["sha256"]),
        ("rt_coro", "gow_rt.dir\\release\\rt_coro.obj", coro_object_path,
         "matched corrected coroutine", coro_object_sha),
    ]
    replacement_objects: dict[str, dict[str, str]] = {}
    for label, suffix, replacement_path, role, expected_hash in replacement_specs:
        matches = [index for index, value in enumerate(objects)
                   if value.strip('"').replace("/", "\\").lower().endswith(suffix)]
        baseline_matches = [path for path in baseline_inputs
                            if str(path).replace("/", "\\").lower().endswith(suffix)]
        if len(matches) != 1 or len(baseline_matches) != 1:
            parser.error(f"Pinned link response did not contain exactly one {label} object")
        if (not replacement_path.is_file() or sha256(replacement_path) != expected_hash):
            parser.error(f"Replacement link input failed its bound hash: {replacement_path}")
        baseline_path = baseline_matches[0]
        objects[matches[0]] = f'"{replacement_path}"'
        replacement_objects[label] = {
            "role": role,
            "baseline_path": str(baseline_path),
            "baseline_sha256": input_hashes_before[str(baseline_path)],
            "replacement_path": str(replacement_path),
            "replacement_sha256": expected_hash,
        }
    link_rsp = output / "renderer-link.rsp"
    link_rsp.write_text("\n".join([link_flags, *objects]) + "\n",
                        encoding="utf-8", newline="\n")
    candidate_exe = output / "gow-renderer-candidate.exe"
    link_command = [str(linker), "/MACHINE:X64", "@" + str(link_rsp)]
    run_process(link_command, cwd=build, env=initialized_env,
                output=output, label="link-renderer")
    input_hashes_after = {str(path): digest(path) for path in baseline_inputs}
    if input_hashes_before != input_hashes_after:
        parser.error("Frozen donor link inputs changed during candidate relink")

    compiled_tests: dict[str, dict[str, Any]] = {}
    corpus_sources = {
        "reference": (reference_source, ("RT_PIXEL_CORPUS=1",)),
        "candidate": (candidate_test_source,
                      ("RT_PIXEL_CORPUS=1", "RT_PIXEL_CORPUS_CANDIDATE=1")),
        "mutant": (mutant_test_source,
                   ("RT_PIXEL_CORPUS=1", "RT_PIXEL_CORPUS_CANDIDATE=1",
                    "RT_PIXEL_CORPUS_INJECT_WRONG_WRITE=1")),
    }
    run_exes: dict[str, tuple[Path, Path, Path]] = {}
    for label, (test_source, defines) in corpus_sources.items():
        command, response_line = compile_command_from_tlog(
            cl_tlog, source, test_source, test_source.parent, stem=f"corpus-{label}")
        command[0] = str(cl)
        response_path = Path(command[1][1:])
        line = response_path.read_text(encoding="utf-8")
        token = f'"{test_source.resolve()}"'
        position = line.rfind(token)
        if position < 0 or position + len(token) != len(line.rstrip("\r\n")):
            parser.error(f"Corpus compile response does not end with {test_source.name}")
        switches = " ".join("/D" + define for define in defines)
        line = line.rstrip("\r\n")
        response_path.write_text(line[:position] + switches + " " + line[position:] + "\n",
                                 encoding="utf-8", newline="\n")
        run_process(command, cwd=build, env=initialized_env,
                    output=test_source.parent, label="compile")
        object_path = test_source.parent / "rt_gesoft.obj"
        exe = output / f"renderer-corpus-{label}.exe"
        link_test_command = link_object(linker, object_path, exe, cwd=build,
                                        env=initialized_env, output=output,
                                        label=f"link-corpus-{label}")
        raw_path = output / f"corpus-{label}.bin"
        stats_path = output / f"corpus-{label}.json"
        run_capture([str(exe), str(raw_path), str(stats_path)], cwd=output,
                    env=initialized_env, stdout_path=output / f"run-corpus-{label}.stdout",
                    stderr_path=output / f"run-corpus-{label}.stderr")
        compiled_tests[label] = {
            "object_sha256": sha256(object_path), "executable_sha256": sha256(exe),
            "raw_sha256": sha256(raw_path), "stats": json.loads(stats_path.read_text(encoding="utf-8")),
            "compile_command": command, "link_command": link_test_command,
            "raw_path": str(raw_path), "stats_path": str(stats_path),
        }

    reference_raw = Path(compiled_tests["reference"]["raw_path"]).read_bytes()
    candidate_raw = Path(compiled_tests["candidate"]["raw_path"]).read_bytes()
    mutant_raw = Path(compiled_tests["mutant"]["raw_path"]).read_bytes()
    if reference_raw != candidate_raw:
        mismatch = next((index for index, pair in enumerate(zip(reference_raw, candidate_raw))
                         if pair[0] != pair[1]), min(len(reference_raw), len(candidate_raw)))
        parser.error(f"Candidate pixel/depth/stencil output differs at byte {mismatch}")
    if reference_raw == mutant_raw:
        parser.error("Injected wrong-write variant was not rejected by the corpus")
    candidate_stats = compiled_tests["candidate"]["stats"]
    if candidate_stats.get("cases") != compiled_tests["reference"]["stats"].get("cases"):
        parser.error("Candidate and reference corpus case counts differ")
    if candidate_stats.get("fastpath_hits", 0) < 768:
        parser.error("Corpus failed to exercise all supported fast-path format/depth/mask cases")

    benchmark_root = output / "benchmark"
    benchmark_profile = benchmark_root / "route-eligible-profile.csv"
    benchmark_rows = [row for row in route_states["rows"] if row["eligible"]]
    benchmark_profile.write_text(
        "share,fmt,clear,blend,zfunc,zwrite,atest,fog,stest,ctest,logic,mask\n" +
        "".join(
            f"{row['share']:.1f},{row['fmt']},{row['clear']},{row['blend']},"
            f"{row['zfunc']},{row['zwrite']},{row['atest']},{row['fog']},"
            f"{row['stest']},{row['ctest']},{row['logic']},{row['mask']}\n"
            for row in benchmark_rows),
        encoding="ascii", newline="\n")
    if not benchmark_rows or round(sum(row["share"] for row in benchmark_rows), 1) != 31.4:
        parser.error("The supported benchmark state mix changed from the reviewed 31.4% route profile")

    benchmark_builds: dict[str, dict[str, Any]] = {}
    benchmark_sources: dict[str, Path] = {}
    for label, source_bytes, extra_define in (
            ("reference", original_bytes, ()),
            ("candidate", candidate_bytes, ("RT_PIXEL_CORPUS_BENCH_CANDIDATE=1",))):
        bench_dir = benchmark_root / label
        bench_dir.mkdir()
        (bench_dir / "renderer_corpus.c").write_bytes(corpus_bytes)
        bench_source = bench_dir / "rt_gesoft.c"
        bench_source.write_bytes(add_corpus_include(source_bytes))
        benchmark_sources[label] = bench_source
        command, _ = compile_command_from_tlog(
            cl_tlog, source, bench_source, bench_dir, stem=f"renderer-bench-{label}")
        command[0] = str(cl)
        rsp_path = Path(command[1][1:])
        rsp_text = rsp_path.read_text(encoding="utf-8")
        source_token = f'"{bench_source.resolve()}"'
        source_position = rsp_text.rfind(source_token)
        if source_position < 0 or source_position + len(source_token) != len(rsp_text.rstrip("\r\n")):
            parser.error(f"Benchmark compile response does not end with {bench_source.name}")
        defines = ("RT_PIXEL_CORPUS=1", "RT_PIXEL_CORPUS_BENCHMARK=1", *extra_define)
        switches = " ".join("/D" + define for define in defines)
        rsp_text = rsp_text.rstrip("\r\n")
        rsp_path.write_text(rsp_text[:source_position] + switches + " " +
                             rsp_text[source_position:] + "\n", encoding="utf-8", newline="\n")
        run_process(command, cwd=build, env=initialized_env,
                    output=bench_dir, label=f"compile-renderer-benchmark-{label}")
        object_path = bench_dir / "rt_gesoft.obj"
        executable = benchmark_root / f"renderer-benchmark-{label}.exe"
        link_command = link_object(linker, object_path, executable, cwd=build,
                                   env=initialized_env, output=benchmark_root,
                                   label=f"link-renderer-benchmark-{label}")
        benchmark_builds[label] = {
            "derived_source": str(bench_source),
            "derived_source_sha256": sha256(bench_source),
            "compile_command": command,
            "compile_response": str(rsp_path),
            "compile_response_sha256": sha256(rsp_path),
            "object": str(object_path),
            "object_sha256": sha256(object_path),
            "executable": str(executable),
            "executable_sha256": sha256(executable),
            "link_command": link_command,
        }

    benchmark_samples: list[dict[str, Any]] = []
    benchmark_reports: dict[str, list[dict[str, Any]]] = {"reference": [], "candidate": []}
    benchmark_wall_total = {"reference": 0.0, "candidate": 0.0}
    sample_duration_ms = 150
    sample_repetitions = 5
    # Alternate which binary runs first to reduce systematic clock/thermal bias.
    for pair in range(sample_repetitions):
        order = ("reference", "candidate") if pair % 2 == 0 else ("candidate", "reference")
        for label in order:
            report_path = benchmark_root / f"sample-{pair + 1:02d}-{label}.json"
            executable = Path(benchmark_builds[label]["executable"])
            command = [str(executable), "--benchmark", str(report_path),
                       str(benchmark_profile), str(sample_duration_ms)]
            started = time.perf_counter()
            run_capture(command, cwd=benchmark_root, env=initialized_env,
                        stdout_path=benchmark_root / f"sample-{pair + 1:02d}-{label}.stdout",
                        stderr_path=benchmark_root / f"sample-{pair + 1:02d}-{label}.stderr",
                        timeout=3)
            ended = time.perf_counter()
            process_wall_seconds = ended - started
            benchmark_wall_total[label] += process_wall_seconds
            report = json.loads(report_path.read_text(encoding="utf-8"))
            if report.get("status") != "completed" or report.get("thread_count") != 1:
                parser.error(f"Renderer kernel sample did not complete as a single-thread run: {label}")
            if (report.get("sample_target_ms") != sample_duration_ms or
                    report.get("route_eligible_area_pct") != 31.4 or
                    report.get("profile_rows") != len(benchmark_rows)):
                parser.error(f"Renderer kernel sample used an unexpected profile: {label}")
            benchmark_reports[label].append(report)
            benchmark_samples.append({"pair": pair + 1, "variant": label,
                                      "report": str(report_path),
                                      "report_sha256": sha256(report_path),
                                      "command": command,
                                      "process_wall_seconds": round(process_wall_seconds, 6),
                                      **report})
    total_measured_ns = {
        label: sum(int(report["sample_ns"]) for report in reports)
        for label, reports in benchmark_reports.items()
    }
    if any(value > 3_000_000_000 for value in total_measured_ns.values()):
        parser.error("Renderer kernel measurements exceeded the three-second per-variant budget")
    reference_hashes = {report["workload_fnv1a64"] for report in benchmark_reports["reference"]}
    candidate_hashes = {report["workload_fnv1a64"] for report in benchmark_reports["candidate"]}
    result_hashes = {report["result_fnv1a64"] for report in
                     benchmark_reports["reference"] + benchmark_reports["candidate"]}
    if len(reference_hashes) != 1 or candidate_hashes != reference_hashes or len(result_hashes) != 1:
        parser.error("Benchmark variants did not process the same corpus or produce identical outputs")
    if any(not report.get("guard_bytes_intact") for report in
           benchmark_reports["reference"] + benchmark_reports["candidate"]):
        parser.error("Renderer kernel benchmark detected a framebuffer or depth guard write")

    ns_per_call = {
        label: [report["sample_ns"] / report["calls"] for report in reports]
        for label, reports in benchmark_reports.items()
    }
    pair_speedups = [(benchmark_reports["candidate"][index]["calls"] /
                      benchmark_reports["candidate"][index]["sample_ns"]) /
                     (benchmark_reports["reference"][index]["calls"] /
                      benchmark_reports["reference"][index]["sample_ns"])
                     for index in range(sample_repetitions)]
    median_ref = statistics.median(ns_per_call["reference"])
    median_candidate = statistics.median(ns_per_call["candidate"])
    median_speedup = median_ref / median_candidate if median_candidate else 0.0
    faster_pairs = sum(speedup > 1.0 for speedup in pair_speedups)
    performance_decision = ("kernel gain measured; no whole-frame claim"
                            if faster_pairs >= 4 and median_speedup >= 1.03
                            else "no material kernel gain; reject performance promotion")

    compiler_path = Path(cl)
    linker_path = Path(linker)
    kernel_benchmark = {
        "schema": "psprecomp.gow.renderer-kernel-benchmark.v1",
        "decision": performance_decision,
        "harness": {
            "python_source": str(Path(__file__).resolve()),
            "python_source_sha256": sha256(Path(__file__).resolve()),
            "corpus_source": str(public_corpus.resolve()),
            "corpus_source_sha256": sha256(public_corpus),
        },
        "host": {
            "platform": platform.platform(), "machine": platform.machine(),
            "processor": platform.processor() or os.environ.get("PROCESSOR_IDENTIFIER", "unknown"),
            "logical_cpu_count": os.cpu_count(), "python": sys.version,
        },
        "compiler": {"path": str(compiler_path), "sha256": sha256(compiler_path)},
        "linker": {"path": str(linker_path), "sha256": sha256(linker_path)},
        "thread_count": 1,
        "timed_work": "actual donor put_pixel call for every pixel in deterministic 480x272 batches; reset and checksum outside timer",
        "optimizer_elision_prevention": "volatile indirect function-pointer calls plus observable framebuffer/depth writes and post-timer checksum/counters",
        "profile_csv": str(benchmark_profile),
        "profile_csv_sha256": sha256(benchmark_profile),
        "profile_rows": len(benchmark_rows),
        "route_eligible_area_pct": 31.4,
        "unsupported_estimate_area_pct": 68.6,
        "profile_row_parameters": "route-profile framebuffer format, depth function/write, fog, stencil enable and write-mask boolean; unspecified GE fields are fixed to deterministic representative values",
        "profile_parameter_limits": "state profile records only whether write mask differs from default, not raw GE masks; stencil compare/reference/operations and depth-range settings use fixed representative values, and depth contents use a synthetic deterministic gradient",
        "sample_target_ms_each": sample_duration_ms,
        "samples_per_variant": sample_repetitions,
        "process_wall_seconds_total_by_variant": {
            label: round(benchmark_wall_total[label], 6) for label in benchmark_reports
        },
        "measured_time_ns_by_variant": total_measured_ns,
        "median_ns_per_pixel_call": {label: statistics.median(values)
                                      for label, values in ns_per_call.items()},
        "paired_candidate_speedup": pair_speedups,
        "median_candidate_speedup": median_speedup,
        "candidate_faster_pairs": faster_pairs,
        "same_deterministic_workload_fnv1a64": next(iter(reference_hashes)),
        "same_result_fnv1a64": next(iter(result_hashes)),
        "builds": benchmark_builds,
        "samples": benchmark_samples,
        "scope_limit": "CPU-only isolated pixel-kernel microbenchmark, not measured game frame time, not GPU, not a claim of whole-frame speedup; route area is an estimate over the profiled route state mix.",
    }
    write_json(benchmark_root / "receipt.json", kernel_benchmark)

    receipt = {
        "schema": "psprecomp.gow.renderer-candidate.v1",
        "donor_commit": commit,
        "profile_receipt": str(profile_receipt_path),
        "profile_receipt_sha256": profile_receipt_sha,
        "coroutine_receipt": str(coroutine_receipt_path),
        "coroutine_receipt_sha256": coroutine_receipt_sha,
        "selected_game_profile_objects": profile_objects,
        "selected_coroutine_object": {
            "source": str(coro_source_path),
            "source_sha256": sha256(coro_source_path),
            "object": str(coro_object_path),
            "object_sha256": coro_object_sha,
            "source_receipt": str(coroutine_receipt_path),
            "corrected_contract_executable_sha256": corrected_game_variant["executable_sha256"],
        },
        "production_link_replacements": replacement_objects,
        "baseline_executable_sha256": profile["executable_sha256"],
        "image_sha256": profile["owned_image_sha256"],
        "source": str(source),
        "source_sha256": pinned_sha,
        "generic_body_sha256_after_symbol_rename": generic_sha,
        "candidate_source": str(production_source),
        "candidate_source_sha256": sha256(production_source),
        "candidate_object_sha256": sha256(candidate_object),
        "candidate_executable": str(candidate_exe),
        "candidate_executable_sha256": sha256(candidate_exe),
        "scratch_environment": {
            key: initialized_env[key] for key in (
                "TEMP", "TMP", "APPDATA", "LOCALAPPDATA", "HOME", "USERPROFILE",
                "TMPDIR", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME")
        },
        "baseline_direct_link_inputs": input_hashes_before,
        "candidate_compile_command": compile_candidate,
        "candidate_link_command": link_command,
        "corpus": {
            "reference": compiled_tests["reference"],
            "candidate": compiled_tests["candidate"],
            "injected_wrong_write": compiled_tests["mutant"],
            "candidate_matches_reference_exactly": True,
            "injected_wrong_write_detected": True,
            "reference_candidate_bytes": len(reference_raw),
        },
        "route_state_profile": route_states,
        "scope": "candidate executable is linked with the selected UCUS98653 code_059/module_info profile objects, the root-reviewed corrected rt_coro source-frame object, and the candidate software renderer; exact pixel/depth/stencil corpus and kernel-only benchmark passed, but the candidate executable was not launched and has no gameplay or whole-frame performance qualification",
        "kernel_benchmark": str(benchmark_root / "receipt.json"),
        "kernel_benchmark_sha256": sha256(benchmark_root / "receipt.json"),
        "performance": performance_decision,
    }
    write_json(output / "receipt.json", receipt)
    print(json.dumps({
        "candidate_executable_sha256": receipt["candidate_executable_sha256"],
        "corpus_cases": candidate_stats["cases"],
        "fastpath_hits": candidate_stats["fastpath_hits"],
        "wrong_write_detected": True,
        "route_eligible_estimated_area_pct": (
            None if route_states is None else route_states.get("eligible_reported_area_pct")),
        "kernel_benchmark_decision": performance_decision,
        "candidate_kernel_median_speedup": round(median_speedup, 4),
        "candidate_faster_paired_samples": faster_pairs,
        "output": str(output),
    }, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
