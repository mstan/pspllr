# SPDX-License-Identifier: GPL-3.0-or-later
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import subprocess
import sys
from types import SimpleNamespace
from pathlib import Path

REGISTRY_DIR = Path(__file__).resolve().parent
KEY_FIXTURE = REGISTRY_DIR / 'key_fixture.py'
PSPSDK_REVISION = 'ce8ed642663260fcfe2a348c8140bb56de0a3c29'
PSPSDK_HEADER_SHA256 = '1c224b42e82d537b29eee1fbc989da6ab2391c6b5b059964ed62dcdd949b942f'
JPCSP_SOURCE_REVISION = 'cd20cf312b358b4260f26f6754f9c62926c70ba6'
JPCSP_JAR_SHA256 = '7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270'
REGISTRY_PRX_SHA256 = 'ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff'
OWNED_SYSTEM_IREG_SHA256 = 'be0cc7b9695d314a9583748bac13fbf3305390957f34402936f1f8eb2e6bcdc9'
OWNED_SYSTEM_DREG_SHA256 = '0345d5ced65a1330058cfd39ee7f887070e479271b7066d64ded40150cfb8827'
REFERENCE_BASE_SOURCES = {
    'src/jpcsp/Processor.java': 'ea9982f17681ed6f95173a76a8769c1a0ff784d7417dbd2d34d2b7a46823184e',
    'src/jpcsp/MainGUI.java': '99581864b3460c7b5d78370c64b176cf4dc26c004901bf653f4866f2b63bc0de',
}
SOURCE_SHA256 = {
    'category_lifetime_fixture.py': '127816699c52e505ea5be4e68f1ccf129d4914f41032f00ccac02dec3f47b391',
    'category_fixture.py': '8bf5069ac9c95ce4dba6546f58d5c6e680c71736a58d1ef70edf6eef963fd74c',
    'run_subsystem_reference.py': '131efabcc239ce0376453c5840625c9dc32c0ba343a443e02749a9eb408f80a7',
    'subsystem_fixture.py': 'df5d64a6109d5d2f7b4019c05e58b54feac6417e7e90406ba8e51c737e46d7eb',
}


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f'cannot load {path}')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def pin(label: str, path: Path) -> dict:
    resolved = path.resolve()
    return {'label': label, 'path': str(resolved), 'sha256': digest(resolved)}


def require_pin(label: str, path: Path, expected_sha256: str) -> dict:
    identity = pin(label, path)
    if identity['sha256'] != expected_sha256:
        raise ValueError(f'pinned {label} source identity changed: {identity["sha256"]}')
    identity['expected_sha256'] = expected_sha256
    return identity


def main() -> int:
    parser = argparse.ArgumentParser(description='Original sceReg key-read reference case')
    parser.add_argument('--reference-root', type=Path,
                        default=Path(r'F:\Projects\psprecomp\jpcsp-reference\20260907-02'))
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=int, default=30)
    parser.add_argument('--smoke-only', action='store_true')
    parser.add_argument('--inject-helper-word-mismatch', action='store_true')
    parser.add_argument('--jdk', type=Path,
                        default=Path(r'C:\Program Files\Eclipse Adoptium\jdk-17.0.19.10-hotspot'))
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('--seconds must be positive')
    if args.smoke_only and args.inject_helper_word_mismatch:
        parser.error('--inject-helper-word-mismatch requires a scheduled execution')
    output = args.output.resolve()
    if output.drive.upper() != 'G:':
        parser.error('output and all generated caches must be on G:')

    common_runner_path = REGISTRY_DIR / 'run_subsystem_reference.py'
    base_fixture_path = REGISTRY_DIR / 'subsystem_fixture.py'
    category_lifetime_path = REGISTRY_DIR / 'category_lifetime_fixture.py'
    category_fixture_path = REGISTRY_DIR / 'category_fixture.py'
    sdk_header = REGISTRY_DIR.parents[3] / 'refs' / 'pspsdk' / 'src' / 'registry' / 'pspreg.h'
    sdk_repository = sdk_header.parents[2]

    pinned_sources = {
        'category_lifetime_fixture': require_pin('category-lifetime fixture', category_lifetime_path,
                                                 SOURCE_SHA256['category_lifetime_fixture.py']),
        'category_fixture': require_pin('category fixture', category_fixture_path,
                                        SOURCE_SHA256['category_fixture.py']),
        'base_runner': require_pin('Registry base runner', common_runner_path,
                                   SOURCE_SHA256['run_subsystem_reference.py']),
        'base_fixture': require_pin('Registry base fixture', base_fixture_path,
                                    SOURCE_SHA256['subsystem_fixture.py']),
    }
    sdk_revision = subprocess.run(['git', '-C', str(sdk_repository), 'rev-parse', 'HEAD'],
                                  check=True, capture_output=True, text=True).stdout.strip()
    if sdk_revision != PSPSDK_REVISION or digest(sdk_header) != PSPSDK_HEADER_SHA256:
        raise ValueError('pinned PSP SDK Registry header identity changed')

    common = load_module('registry_key_base_runner', common_runner_path)
    selected_fixture = load_module('registry_key_fixture', KEY_FIXTURE)
    original_loader = common.load_local_module
    reference_base = SimpleNamespace(JAR_SHA256=JPCSP_JAR_SHA256,
                                     BASE_SOURCES=REFERENCE_BASE_SOURCES)

    def selected_loader(name, path):
        if name == 'pspref_registry_subsystem_base':
            return reference_base
        if name == 'pspref_registry_subsystem_fixture':
            return selected_fixture
        return original_loader(name, path)

    common.load_local_module = selected_loader
    namespace = argparse.Namespace(
        reference_root=args.reference_root,
        output=output,
        seconds=args.seconds,
        mode='scheduled',
        case='category-lifetime',
        caller_profile='vsh-created-worker',
        smoke_only=args.smoke_only,
        inject_helper_word_mismatch=args.inject_helper_word_mismatch,
        jdk=args.jdk,
    )
    receipt = common.run(namespace)
    if args.inject_helper_word_mismatch and not args.smoke_only:
        report_path = output / 'reference.json'
        report = json.loads(report_path.read_bytes()) if report_path.is_file() else {}
        witness = next((item for item in report.get('registry_calls', [])
                        if item.get('case') == 'first_hash_bound_helper_instruction'), {})
        receipt['expected_negative_matched'] = (
            receipt.get('exit_code') == 2
            and report.get('status') == 'error'
            and str(report.get('error', '')).startswith(
                'fixture MIPS helper differs from its hash-bound instruction at ')
            and witness.get('expected_word') == '0x27bdf800'
            and witness.get('compiled_opcode') == '0x27bdf801'
            and witness.get('memory_word_at_guard') == '0x27bdf801'
            and report.get('scheduled_guest_instructions') == 1
            and report.get('provider_calls') == []
            and report.get('original_export_traces') == [])
        receipt['helper_negative_expected_words'] = {
            'first_expected_word': '0x27bdf800',
            'first_mutated_word': '0x27bdf801',
        }
    if receipt.get('source_revision') not in (None, JPCSP_SOURCE_REVISION):
        raise ValueError('pinned Jpcsp source revision changed')
    if receipt.get('base_jar_sha256') != JPCSP_JAR_SHA256:
        raise ValueError('pinned Jpcsp reference JAR identity changed')
    if not args.smoke_only:
        if receipt.get('registry_prx_sha256') != REGISTRY_PRX_SHA256:
            raise ValueError('pinned original Registry PRX identity changed')
        flash1 = {item['path'].replace('\\', '/'): item['sha256']
                  for item in receipt.get('flash1_files', [])}
        if (flash1.get('registry/system.ireg') != OWNED_SYSTEM_IREG_SHA256
                or flash1.get('registry/system.dreg') != OWNED_SYSTEM_DREG_SHA256
                or not receipt.get('owned_flash1_unchanged')):
            raise ValueError('pinned owned flash1 Registry inputs changed or were modified')

    receipt['separate_fixture'] = 'original sceRegGetKeyInfoByName/GetKeyValueByName observed-key batch'
    receipt['fixture_case'] = 'key-read-lifetime'
    receipt['native_reached_request'] = {
        'category_path': '/CONFIG/SYSTEM',
        'category_mode': 2,
        'key': 'exh_mode',
        'get_key_info_nid': '0xc5768d02',
        'get_key_value_nid': '0x30be0259',
        'native_category_handle': '0x0000011e',
        'native_type_output_initial': '0x00000000',
        'native_size_output_initial': '0x00000000',
        'caller_profile': 'vsh-created-worker; no K1/CPU/thread state seeding',
    }
    receipt['fixture_provenance'] = {
        'runner': pin('Registry key-read runner', Path(__file__)),
        'selected_fixture': pin('Registry key-read fixture source', KEY_FIXTURE),
        **pinned_sources,
        'pspsdk_header': require_pin('PSP SDK Registry header', sdk_header, PSPSDK_HEADER_SHA256),
        'pspsdk_revision_expected': PSPSDK_REVISION,
        'pspsdk_revision_observed': sdk_revision,
        'pspsdk_header_sha256_expected': PSPSDK_HEADER_SHA256,
        'pinned_reference_base': {
            'jpcsp_jar_sha256': JPCSP_JAR_SHA256,
            'source_hashes': REFERENCE_BASE_SOURCES,
            'source_identity_validated_by': 'Registry base runner verify_reference and its 12 exact overlay-source guards',
        },
        'generated_overlay_provenance': receipt.get('overlays'),
        'jpcsp_source_revision': receipt.get('source_revision', JPCSP_SOURCE_REVISION),
        'jpcsp_jar_sha256': receipt.get('base_jar_sha256'),
        'jpcsp_jar_sha256_expected': JPCSP_JAR_SHA256,
        'registry_prx_sha256': receipt.get('registry_prx_sha256', REGISTRY_PRX_SHA256),
        'registry_prx_sha256_expected': REGISTRY_PRX_SHA256,
        'owned_flash1_files': receipt.get('flash1_files'),
        'owned_system_ireg_sha256_expected': OWNED_SYSTEM_IREG_SHA256,
        'owned_system_dreg_sha256_expected': OWNED_SYSTEM_DREG_SHA256,
    }
    if not args.smoke_only:
        report_path = output / 'reference.json'
        if report_path.is_file():
            report = json.loads(report_path.read_bytes())
            receipt['reference_sha256'] = digest(report_path)
            receipt['reference_status'] = report.get('status')
            receipt['reference_error'] = report.get('error')
            receipt['registry_operations'] = report.get('registry_operations', [])
            receipt['key_operation_summary'] = [
                item for item in report.get('registry_operations', [])
                if item.get('case') in {
                    'original.sceRegGetKeyInfoByName.exh_mode',
                    'original.sceRegGetKeyValueByName.exh_mode.value',
                    'original.sceRegGetKeyValueByName.exh_mode.small_capacity',
                    'original.sceRegGetKeyInfoByName.missing_key',
                    'original.sceRegGetKeyValueByName.missing_key',
                }
            ]
    output.mkdir(parents=True, exist_ok=True)
    receipt_path = output / 'receipt.json'
    receipt_path.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({
        'output': str(output),
        'case': receipt.get('fixture_case'),
        'reference_status': receipt.get('reference_status', 'smoke-only'),
        'exit_code': receipt.get('exit_code'),
        'reference_sha256': receipt.get('reference_sha256'),
        'expected_negative_matched': receipt.get('expected_negative_matched'),
        'receipt': str(receipt_path),
    }, sort_keys=True))
    if args.smoke_only:
        return 0
    if args.inject_helper_word_mismatch:
        return 0 if receipt.get('expected_negative_matched') else 2
    if receipt.get('exit_code') != 0 or receipt.get('reference_status') != 'complete':
        return 2
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
