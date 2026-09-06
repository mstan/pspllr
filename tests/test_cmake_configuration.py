#!/usr/bin/env python3
"""Configure-time adversarial tests for target roles and scaffold modes."""

from __future__ import annotations

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def run(arguments: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(arguments, cwd=cwd, check=False, capture_output=True, text=True)


def require(condition: bool, message: str, result: subprocess.CompletedProcess) -> None:
    if not condition:
        raise RuntimeError(message + "\nstdout:\n" + result.stdout + "\nstderr:\n" + result.stderr)


def nested_configure_flags(generator: str, compiler_id: str) -> list[str]:
    flags = ["-G", generator]
    if compiler_id == "MSVC":
        for kind in ("EXE", "SHARED", "MODULE", "STATIC"):
            for suffix in ("", "_DEBUG", "_RELEASE", "_RELWITHDEBINFO", "_MINSIZEREL"):
                flags.append(f"-DCMAKE_{kind}_LINKER_FLAGS{suffix}:STRING=")
    return flags


def configure_role_case(cmake: Path, configure_flags: list[str], fixture: Path,
                        module: Path, build: Path,
                        case: str) -> subprocess.CompletedProcess:
    return run([
        str(cmake), *configure_flags, "-S", str(fixture), "-B", str(build),
        "-DPSPRECOMP_ROLE_MODULE=" + str(module),
        "-DPSPRECOMP_ROLE_CASE=" + case,
    ])


def main() -> int:
    cmake = Path(sys.argv[1]).resolve()
    source = Path(sys.argv[2]).resolve()
    configure_flags = nested_configure_flags(sys.argv[3], sys.argv[4])
    fixture = source / "tests" / "cmake" / "target_roles"
    module = source / "cmake" / "psprecomp_target_roles.cmake"

    with tempfile.TemporaryDirectory(prefix="psprecomp-cmake-policy-") as temporary:
        root = Path(temporary)

        clean = configure_role_case(cmake, configure_flags, fixture, module,
                                    root / "clean", "clean")
        require(clean.returncode == 0, "clean classified closure was rejected", clean)
        clean_build = run([str(cmake), "--build", str(root / "clean")])
        require(clean_build.returncode == 0, "clean classified closure did not build", clean_build)

        closure_rejections = {
            "direct": "DEV_ORACLE",
            "transitive": "DEV_ORACLE",
            "unclassified": "unclassified",
            "raw-name": "raw link item",
            "raw-flag": "raw link item",
            "link-option": "LINK_OPTIONS",
            "link-directory": "LINK_DIRECTORIES",
            "direct-interface": "DEV_ORACLE",
            "direct-exclude": "DIRECT_EXCLUDE",
            "object-interface": "DEV_ORACLE",
            "legacy-link-flags": "LINK_FLAGS",
            "legacy-config-link-flags": "LINK_FLAGS_DEBUG",
            "static-library-options": "STATIC_LIBRARY_OPTIONS",
            "unclassified-custom": "no explicit PSPrecomp role",
        }
        for case, expected in closure_rejections.items():
            result = configure_role_case(cmake, configure_flags, fixture,
                                         module, root / case, case)
            require(result.returncode != 0, case + " forbidden closure was accepted", result)
            diagnostic = " ".join((result.stdout + result.stderr).split())
            require(" ".join(expected.split()) in diagnostic,
                    case + " closure failed without the expected policy diagnostic", result)

        full = run([
            str(cmake), *configure_flags, "-S", str(source),
            "-B", str(root / "full"),
            "-DPSPRECOMP_FOUNDATION_ONLY=OFF",
            "-DPSPRECOMP_BUILD_CRUCIBLE=OFF",
        ])
        require(full.returncode != 0, "full mode accepted absent runtime/recompiler", full)
        full_diagnostic = (full.stdout + full.stderr).casefold()
        require("not" in full_diagnostic and "present" in full_diagnostic,
                "full mode did not report the absent component honestly", full)

        reused = root / "reused"
        foundation = run([
            str(cmake), *configure_flags, "-S", str(source),
            "-B", str(reused),
            "-DPSPRECOMP_FOUNDATION_ONLY=ON",
            "-DPSPRECOMP_BUILD_RECOMPILER=OFF",
            "-DPSPRECOMP_BUILD_RUNTIME=OFF",
            "-DPSPRECOMP_BUILD_CRUCIBLE=OFF",
        ])
        require(foundation.returncode == 0, "foundation cache fixture did not configure", foundation)
        reused_full = run([
            str(cmake), *configure_flags, "-S", str(source),
            "-B", str(reused),
            "-DPSPRECOMP_FOUNDATION_ONLY=OFF",
        ])
        require(reused_full.returncode != 0, "reused OFF cache entered full mode", reused_full)
        require("requires psprecomp_build_recompiler=on" in
                (reused_full.stdout + reused_full.stderr).casefold(),
                "reused cache failed without the full-mode switch diagnostic", reused_full)

        forced_full = run([
            str(cmake), *configure_flags, "-S", str(source),
            "-B", str(reused),
            "-DPSPRECOMP_FOUNDATION_ONLY=OFF",
            "-DPSPRECOMP_BUILD_RECOMPILER=ON",
            "-DPSPRECOMP_BUILD_RUNTIME=ON",
        ])
        require(forced_full.returncode != 0, "full fixture unexpectedly configured", forced_full)
        forced_diagnostic = (forced_full.stdout + forced_full.stderr).casefold()
        require("recompiler/cmakelists.txt" in forced_diagnostic and
                "present" in forced_diagnostic,
                "explicit ON values did not reach required-target validation", forced_full)

        runtime_only = run([
            str(cmake), *configure_flags, "-S", str(source),
            "-B", str(root / "runtime-only"),
            "-DPSPRECOMP_FOUNDATION_ONLY=ON",
            "-DPSPRECOMP_BUILD_RECOMPILER=OFF",
            "-DPSPRECOMP_BUILD_RUNTIME=ON",
            "-DPSPRECOMP_BUILD_CRUCIBLE=OFF",
        ])
        require(runtime_only.returncode == 0,
                "runtime-only configuration was rejected", runtime_only)
        runtime_build = run([
            str(cmake), "--build", str(root / "runtime-only"),
            "--target", "psp-runtime",
        ])
        require(runtime_build.returncode == 0,
                "runtime-only target did not build", runtime_build)

        runtime_without_m0 = run([
            str(cmake), *configure_flags, "-S", str(source),
            "-B", str(root / "runtime-without-m0"),
            "-DPSPRECOMP_FOUNDATION_ONLY=ON",
            "-DPSPRECOMP_BUILD_RECOMPILER=OFF",
            "-DPSPRECOMP_BUILD_RUNTIME=ON",
            "-DPSPRECOMP_BUILD_M0_SPEC=OFF",
            "-DPSPRECOMP_BUILD_CRUCIBLE=OFF",
        ])
        require(runtime_without_m0.returncode != 0,
                "runtime configuration accepted M0 specification disabled", runtime_without_m0)
        require("psprecomp_build_m0_spec=on" in
                (runtime_without_m0.stdout + runtime_without_m0.stderr).casefold(),
                "runtime-without-M0 rejection lacked the required diagnostic",
                runtime_without_m0)

        in_source = root / "in-source"
        in_source.mkdir()
        shutil.copy2(source / "CMakeLists.txt", in_source / "CMakeLists.txt")
        rejected = run([str(cmake), *configure_flags, "-S", str(in_source),
                        "-B", str(in_source)])
        require(rejected.returncode != 0, "in-source configure was accepted", rejected)
        require("in-source builds are forbidden" in (rejected.stdout + rejected.stderr).casefold(),
                "in-source rejection lacked the expected diagnostic", rejected)

    print("CMake target-role and scaffold-mode adversarial tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
