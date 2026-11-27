#!/usr/bin/env python3
"""Black-box rejection probes for the Allegrex generator."""

import pathlib
import subprocess
import sys
import tempfile


GENERATOR = pathlib.Path(sys.argv[1]).resolve()
BASE_SPEC = pathlib.Path(sys.argv[2]).resolve()


def invoke(spec, output):
    return subprocess.run([sys.executable, str(GENERATOR), str(output), "--spec", str(spec)],
                          text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)


def mutation_source(statement):
    return "__file__ = %r\nexec(compile(open(%r, encoding='utf-8').read(), %r, 'exec'))\n%s\n" % (
        str(BASE_SPEC), str(BASE_SPEC), str(BASE_SPEC), statement)


cases = {
    "mask/match overlap":
        "import dataclasses\nROWS.append(dataclasses.replace(ROWS[0], name='overlap_sll', readiness='metadata_only', semantics_binding=None))",
    "operand bits overlap fixed mask":
        "import dataclasses\nROWS[0] = dataclasses.replace(ROWS[0], mask_override=ROWS[0].mask | RT.mask)",
    "missing canonical vectors":
        "import dataclasses\nROWS[0] = dataclasses.replace(ROWS[0], vectors=())",
    "re-encode mismatch":
        "import dataclasses\nROWS[0] = dataclasses.replace(ROWS[0], vectors=((ROWS[0].match, ROWS[0].match | (1 << 6)),))",
    "selector gap": "SELECTOR_TABLES['special_funct']['values'].pop(63)",
    "missing required": "SELECTOR_TABLES.pop('special3_funct')",
    "required selector contract":
        "SELECTOR_TABLES.pop('special3_funct')\nREQUIRED_SELECTOR_TABLES = tuple(SELECTOR_TABLES)",
    "geometry was redefined":
        "SELECTOR_TABLES['special3_funct'] = SELECTOR_TABLES['special_funct']",
    "executable readiness requires a semantics binding":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'dbreak')\nROWS[idx] = dataclasses.replace(ROWS[idx], readiness='executable')",
    "no implemented semantics binding":
        "import dataclasses\nSEMANTICS_BINDINGS = SEMANTICS_BINDINGS + ('forged_dbreak',)\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'dbreak')\nROWS[idx] = dataclasses.replace(ROWS[idx], readiness='executable', semantics_binding='forged_dbreak')",
    "semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'syscall')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='integer_core_v1')",
    "add: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'add')\nROWS[idx] = dataclasses.replace(ROWS[idx], readiness='metadata_only', semantics_binding=None)",
    "sync: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'sync')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='integer_core_v1')",
    "break: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'break')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='syscall_exception_v1')",
    "mfc1: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'mfc1')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='cop1_memory_v1')",
    "movs: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'movs')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='cop1_transfer_v1')",
    "bc1f: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'bc1f')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='integer_core_v1')",
    "lvq: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'lvq')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='integer_core_v1')",
    "lvlq: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'lvlq')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='vfpu_memory_v1')",
    "vpfxs: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'vpfxs')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='vfpu_transport_v1')",
    "mfc0_status: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'mfc0_status')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='integer_core_v1')",
    "eret: semantics binding differs from generator contract":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'eret')\nROWS[idx] = dataclasses.replace(ROWS[idx], semantics_binding='cop0_transfer_v1')",
    "required selector contract differs from generator contract":
        "SELECTOR_TABLES.pop('cop2_rs')\nREQUIRED_SELECTOR_TABLES = tuple(name for name in REQUIRED_SELECTOR_TABLES if name != 'cop2_rs')",
    "too many operands":
        "import dataclasses\nROWS[0] = dataclasses.replace(ROWS[0], operands=(RT, RD, SA, IMM, UIMM, TARGET))",
    "profile violation":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'mfvme')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main','me'))",
    "profile violation: main-only instruction":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'mfv')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main','me'))",
    "vadd: profile violation: main-only opcode region":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'vadd')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main','me'))",
    "profile violation: interrupt control":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'mfic')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main',))",
    "profile violation: shared COP1 instruction":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'movs')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main',))",
    "adds: profile violation: shared COP1 format hidden from a core":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'adds')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main',))",
    "add: profile violation: shared trapping/barrier integer hidden from a core":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'add')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main',))",
    "profile violation: shared CP0 instruction":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'eret')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main',))",
    "cfc0: profile violation: main-only instruction":
        "import dataclasses\nidx = next(i for i,r in enumerate(ROWS) if r.name == 'cfc0')\nROWS[idx] = dataclasses.replace(ROWS[idx], profiles=('main','me'))",
}


with tempfile.TemporaryDirectory(prefix="psp-isa-negative-") as temp:
    root = pathlib.Path(temp)
    baseline_a = root / "baseline-a"
    baseline_b = root / "baseline-b"
    first = invoke(BASE_SPEC, baseline_a)
    second = invoke(BASE_SPEC, baseline_b)
    if first.returncode != 0 or second.returncode != 0:
        print("FAIL: baseline generation failed", first.stderr, second.stderr)
        raise SystemExit(1)
    outputs_a = {path.name: path.read_bytes() for path in baseline_a.iterdir()}
    outputs_b = {path.name: path.read_bytes() for path in baseline_b.iterdir()}
    if outputs_a != outputs_b:
        print("FAIL: generated output is not deterministic")
        raise SystemExit(1)

    for index, (needle, statement) in enumerate(cases.items()):
        spec = root / ("broken-%d.py" % index)
        spec.write_text(mutation_source(statement), encoding="utf-8")
        result = invoke(spec, root / ("out-%d" % index))
        combined = result.stdout + result.stderr
        if result.returncode == 0 or needle not in combined:
            print("FAIL: %s probe: rc=%d output=%s" % (needle, result.returncode, combined))
            raise SystemExit(1)
        print("PASS:", needle)

print("ALL PASS")
