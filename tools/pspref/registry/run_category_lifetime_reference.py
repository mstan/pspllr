from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REGISTRY_DIR = Path(__file__).resolve().parent
PSPSDK_REVISION = 'ce8ed642663260fcfe2a348c8140bb56de0a3c29'
PSPSDK_HEADER_SHA256 = '1c224b42e82d537b29eee1fbc989da6ab2391c6b5b059964ed62dcdd949b942f'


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


def file_pin(label: str, path: Path) -> dict:
    resolved = path.resolve()
    return {'label': label, 'path': str(resolved), 'sha256': digest(resolved)}


def main() -> int:
    parser = argparse.ArgumentParser(description='Separate original sceRegOpenCategory reference cases')
    parser.add_argument('--reference-root', type=Path, default=Path(r'F:\Projects\psprecomp\jpcsp-reference\20260907-02'))
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=int, default=30)
    parser.add_argument('--case', choices=('open-category', 'category-lifetime'), default='category-lifetime')
    parser.add_argument('--smoke-only', action='store_true')
    parser.add_argument('--inject-helper-word-mismatch', action='store_true')
    parser.add_argument('--jdk', type=Path, default=Path(r'C:\Program Files\Eclipse Adoptium\jdk-17.0.19.10-hotspot'))
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('seconds must be positive')
    if args.inject_helper_word_mismatch and args.smoke_only:
        parser.error('--inject-helper-word-mismatch requires a scheduled execution')
    if args.case == 'open-category':
        fixture_name = 'category_fixture.py'
        fixture_module_name = 'pspref_registry_category_fixture'
        separate_fixture = 'original sceRegOpenCategory /CONFIG/SYSTEM mode2 one-open case'
        expected_first_word = 0x27BDFC00
    else:
        fixture_name = 'category_lifetime_fixture.py'
        fixture_module_name = 'pspref_registry_category_lifetime_fixture'
        separate_fixture = 'original sceRegOpenCategory bounded handle-lifetime case'
        expected_first_word = 0x27BDF400

    common_runner_path = REGISTRY_DIR / 'run_subsystem_reference.py'
    base_fixture_path = REGISTRY_DIR / 'subsystem_fixture.py'
    base_sysmem_runner_path = REGISTRY_DIR.parents[0] / 'sysmem' / 'run_reference.py'
    selected_fixture_path = ROOT / fixture_name
    sdk_header = REGISTRY_DIR.parents[3] / 'refs' / 'pspsdk' / 'src' / 'registry' / 'pspreg.h'
    sdk_repository = sdk_header.parents[2]
    sdk_revision_result = subprocess.run(['git', '-C', str(sdk_repository), 'rev-parse', 'HEAD'],
                                         check=True, capture_output=True, text=True)
    sdk_revision = sdk_revision_result.stdout.strip()
    if sdk_revision != PSPSDK_REVISION or digest(sdk_header) != PSPSDK_HEADER_SHA256:
        raise ValueError('pinned PSP SDK Registry source identity changed')

    common_runner = load_module('registry_category_base_runner', common_runner_path)
    selected_fixture = load_module(fixture_module_name, selected_fixture_path)
    original_loader = common_runner.load_local_module

    def selected_loader(name, path):
        if name == 'pspref_registry_subsystem_fixture':
            return selected_fixture
        return original_loader(name, path)

    common_runner.load_local_module = selected_loader
    namespace = argparse.Namespace(
        reference_root=args.reference_root,
        output=args.output,
        seconds=args.seconds,
        mode='scheduled',
        case=args.case,
        caller_profile='vsh-created-worker',
        smoke_only=args.smoke_only,
        inject_helper_word_mismatch=args.inject_helper_word_mismatch,
        jdk=args.jdk,
    )
    receipt = common_runner.run(namespace)
    receipt['separate_fixture'] = separate_fixture
    receipt['fixture_provenance'] = {
        'runner': file_pin('category-reference runner', Path(__file__)),
        'entrypoint': file_pin('invoked command entrypoint', Path(sys.argv[0])),
        'selected_fixture': file_pin('selected fixture source', selected_fixture_path),
        'category_base_fixture': file_pin('category fixture generator dependency', ROOT / 'category_fixture.py'),
        'base_runner': file_pin('base Registry runner', common_runner_path),
        'base_fixture': file_pin('base Registry fixture generator', base_fixture_path),
        'base_sysmem_runner': file_pin('base SysMem runner', base_sysmem_runner_path),
        'pspsdk_header': file_pin('PSPSDK registry API header', sdk_header),
        'pspsdk_revision_expected': PSPSDK_REVISION,
        'pspsdk_revision_observed': sdk_revision,
        'pspsdk_header_sha256_expected': PSPSDK_HEADER_SHA256,
        'generated_overlay_provenance': receipt.get('overlays'),
        'jpcsp_source_revision': receipt.get('source_revision'),
        'jpcsp_jar_sha256': receipt.get('base_jar_sha256'),
        'registry_prx_sha256': receipt.get('registry_prx_sha256'),
        'owned_flash1_files': receipt.get('flash1_files'),
    }
    if digest(sdk_header) != PSPSDK_HEADER_SHA256:
        raise ValueError('pinned PSP SDK registry header identity changed')
    if args.inject_helper_word_mismatch and not args.smoke_only:
        report_path = args.output / 'reference.json'
        report = json.loads(report_path.read_bytes())
        witness = next((item for item in report.get('registry_calls', [])
                        if item.get('case') == 'first_hash_bound_helper_instruction'), {})
        expected = f'0x{expected_first_word:08x}'
        mutated = f'0x{expected_first_word ^ 1:08x}'
        receipt['expected_negative_matched'] = (
            receipt.get('exit_code') == 2
            and report.get('status') == 'error'
            and str(report.get('error', '')).startswith(
                'fixture MIPS helper differs from its hash-bound instruction at ')
            and witness.get('expected_word') == expected
            and witness.get('compiled_opcode') == mutated
            and witness.get('memory_word_at_guard') == mutated
            and report.get('scheduled_guest_instructions') == 1
            and report.get('provider_calls') == []
            and report.get('original_export_traces') == []
        )
        receipt['helper_negative_expected_words'] = {
            'first_expected_word': expected,
            'first_mutated_word': mutated,
        }
    if not args.smoke_only:
        report_path = args.output / 'reference.json'
        if report_path.is_file():
            receipt['reference_sha256'] = digest(report_path)
            report = json.loads(report_path.read_bytes())
            receipt['reference_status'] = report.get('status')
            receipt['reference_error'] = report.get('error')
            receipt['registry_operations'] = report.get('registry_operations', [])
            receipt['fixture_result_summary'] = {
                'operation_summary': next((item for item in report.get('registry_calls', [])
                                           if item.get('case') == 'registry_operation_summary'), None),
                'handle_alias_relations': next((item for item in report.get('registry_calls', [])
                                                if item.get('case') == 'category_handle_alias_relations'), None),
            }
    output_dir = args.output.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    receipt_path = output_dir / 'receipt.json'
    receipt_path.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(receipt, sort_keys=True))
    if args.inject_helper_word_mismatch:
        return 0 if receipt.get('expected_negative_matched') else 2
    if args.smoke_only:
        return 0
    if receipt.get('exit_code') != 0 or receipt.get('reference_status') != 'complete':
        return 2
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

