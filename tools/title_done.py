#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Audit the eleven PSP title completion rows without building or running a game.

Fetch the clones first. Source checks read Git objects at --engine-ref and
--title-ref, never working files. Defaults are origin/main; pins must still be
ancestors of fetched defaults. --package names an unpacked player package.
Package contents and existing Play/owner evidence are separate from source
findings: missing evidence is a Fail, never an invented gameplay Pass.
--embedded-audit reuses check_embedded_data.py's actual receipt after checking
its input/source identities and exact coverage of the current package hashes.

  title_done.py --engine ENGINE --ui UI TITLE --json result.json
  title_done.py ... --engine-ref HEAD --title-ref HEAD --package APP

Use --dependency NAME=CLONE for a shared core whose recursive checkout is not
under ENGINE/external. No fetches, repository writes, or QA are performed.
"""
import argparse
import configparser
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tomllib


LABELS = (
    'Ownership and authoritative pin', 'UI/dependency lineage',
    'Data/hooks-only title', 'Source closure', 'Build/default policy',
    'Fallback/report contract', 'Full mod capabilities', 'Launcher/metadata',
    'Input handling', 'Source/release hygiene', 'Human delivery evidence',
)
P = 'tools/pspref/'
PAYLOAD = re.compile(r'\.(?:iso|cso|pbp|prx|elf|rom|vhd|ext4)$', re.I)
GENERATED = re.compile(r'(?:^|/)(?:generated|build|aot-output)/.*\.(?:c|cc|cpp|h|inl)$|(?:NativeGuest|native_guest).*\.cpp$', re.I)
MACHINE = re.compile(rb'(?<![A-Za-z0-9_])(?:C:[/\\]Users[/\\]|[FG]:[/\\]|/home/[A-Za-z0-9_.-]+/|/work/)[A-Za-z0-9_.-][A-Za-z0-9_./\\ -]{3,}', re.I)


def git(repo, *args, required=True):
    done = subprocess.run(['git', '-C', str(repo), *args], capture_output=True)
    if required and done.returncode:
        raise ValueError(done.stderr.decode('utf-8', 'replace').strip())
    return done.stdout if done.returncode == 0 else b''


def ancestor(repo, commit, ref):
    return bool(commit) and subprocess.run(
        ['git', '-C', str(repo), 'merge-base', '--is-ancestor', commit, ref],
        capture_output=True).returncode == 0


def same_player_inputs(repo, left, right):
    """Preserve reviews across merges, docs and the two read-only audit tools."""
    if not left or not right:
        return False
    first = git(repo, 'rev-parse', '--verify', left + '^{tree}', required=False)
    second = git(repo, 'rev-parse', '--verify', right + '^{tree}', required=False)
    if not first or not second:
        return False
    if first == second:
        return True
    changed = git(repo, 'diff', '--name-only', left, right, '--').decode().splitlines()
    return all(name == 'README.md' or name.startswith('docs/') or name in
               ('tools/title_done.py', 'tools/check_embedded_data.py') for name in changed)


def default_ref(repo):
    value = git(repo, 'symbolic-ref', '--short', 'refs/remotes/origin/HEAD', required=False).decode().strip()
    for ref in (value, 'origin/main', 'origin/master'):
        if ref and git(repo, 'rev-parse', '--verify', ref, required=False):
            return ref
    raise ValueError('Fetch the default branch in ' + str(repo))


class Tree:
    def __init__(self, repo, ref):
        self.repo, self.ref = Path(repo), ref
        self.commit = git(repo, 'rev-parse', '--verify', ref + '^{commit}').decode().strip()
        self.files = {}
        for row in git(repo, 'ls-tree', '-rz', self.commit).split(b'\0'):
            if row:
                meta, name = row.split(b'\t', 1)
                self.files[name.decode('utf-8')] = meta.decode().split()
        self.cache = {}

    def text(self, name):
        if name not in self.cache:
            self.cache[name] = (git(self.repo, 'show', self.commit + ':' + name).decode('utf-8', 'replace')
                                if name in self.files and self.files[name][1] == 'blob' else '')
        return self.cache[name]

    def link(self, name):
        row = self.files.get(name, ())
        return row[2] if row and row[0] == '160000' else ''

    def has(self, name, *needles):
        return all(needle in self.text(name) for needle in needles)


def read_json(path):
    return json.loads(Path(path).read_text(encoding='utf-8')) if path and Path(path).is_file() else {}


def embedded_audit(path, inventory, package, record, original):
    if not path:
        return [('embedded retail-data subsets need the release audit (strings/extensions cannot prove absence)', False)]
    audit = read_json(path)
    if not isinstance(audit, dict):
        return [('embedded-data receipt must be a JSON object', False)]
    source = audit.get('generated_source', {})
    if not isinstance(source, dict):
        source = {}
    source_checks = source.get('checks', {})
    if not isinstance(source_checks, dict):
        source_checks = {}
    generation = record.get('generation', {})
    packaged_input = read_json(package / 'title.json').get('input', {})
    files = audit.get('files', [])
    if not isinstance(files, list):
        files = []
    recorded = {row.get('file'): dict(bytes=row.get('bytes'), sha256=row.get('sha256'))
                for row in files if isinstance(row, dict)}
    required = ('source_digest', 'instruction_count', 'metadata_matches_decoded_instructions',
                'metadata_use', 'original_word_guard', 'scalar_guard_words', 'scalar_guard_use',
                'transcript_fields', 'no_unknown_initialized_arrays')
    return [('embedded-data receipt is missing, failed, or from an unsupported audit',
             audit.get('schema') == 'pspllr.embedded-data.v1' and audit.get('pass') is True),
            ('embedded-data receipt original-image identity differs from title/package admission',
             audit.get('image_sha256') == original.get('sha256') == packaged_input.get('sha256') and
             original.get('byte_size') == packaged_input.get('byte_size')),
            ('embedded-data receipt build/generated-source identity differs from the package',
             audit.get('engine_commit') == record.get('engine_commit') and
             source.get('sha256') == record.get('guest_source_sha256') == generation.get('guest_source_sha256') and
             bool(re.fullmatch('[0-9a-f]{64}', str(source.get('sha256')))) and
             source.get('pass_') is True and
             all(source_checks.get(name) is True for name in required) and
             type(generation.get('compiled_instructions')) is int and generation['compiled_instructions'] > 0 and
             source.get('decoded_instruction_count') == source.get('metadata_word_count') == generation.get('compiled_instructions')),
            ('embedded-data receipt does not cover exactly every current nonempty package file and SHA-256',
             bool(inventory) and len(files) == len(recorded) and recorded == inventory and
             all(isinstance(row, dict) and row.get('findings') == [] for row in files))]


def check(args):
    engine, title = Tree(args.engine, args.engine_ref), Tree(args.title, args.title_ref)
    engine_default = default_ref(args.engine)
    meta = tomllib.loads(title.text('game.toml'))
    rows = []

    def row(index, tests, proof):
        failed = [name for name, passed in tests if not passed]
        rows.append(dict(check=LABELS[index], result='Fail' if failed else 'Pass',
                         reason='; '.join(failed) if failed else proof, evidence=proof))

    origin = git(args.title, 'remote', 'get-url', 'origin').decode().strip()
    owned = bool(re.search(r'github\.com[:/](?:mstan|RetroPortingToolKit)/[^/]+?(?:\.git)?$', origin, re.I))
    pin = title.link('engine')
    pin_match = re.search(r'^\s*sha\s*=\s*([0-9a-f]{40})\s*$', title.text('psprecomp.pin'), re.M)
    row(0, [('non-qualifying title origin', owned), ('engine gitlink/pin disagree', bool(pin_match) and pin == pin_match[1]),
            ('engine pin is outside fetched default history', ancestor(args.engine, pin, engine_default))],
        f'{origin}; game.toml [engine], engine={pin}; merge-base --is-ancestor {pin} {engine_default}')

    bridge = engine.text(P + 'pspllr_launcher.py')
    match = re.search(r"^REVISION\s*=\s*['\"]([0-9a-f]{40})", bridge, re.M)
    ui_pin = match[1] if match else ''
    deps = dict(value.split('=', 1) for value in args.dependency)
    lineage = [('shared UI pin is outside origin/master', ancestor(args.ui, ui_pin, 'origin/master'))]
    modules = configparser.ConfigParser()
    modules.read_string(engine.text('.gitmodules'))
    dep_notes = []
    for section in modules.sections():
        path, url = modules[section]['path'], modules[section]['url']
        clone = Path(deps.get(path.rsplit('/', 1)[-1], str(args.engine / path)))
        try:
            ref = default_ref(clone)
            okay = ancestor(clone, engine.link(path), ref)
        except ValueError:
            ref, okay = 'missing fetched default', False
        lineage.append((path + ' lacks default-lineage proof', okay and url.startswith('https://github.com/')))
        dep_notes.append(path + '=' + engine.link(path) + ' against ' + ref)
    package = args.package
    record = read_json(package / 'build.json') if package else {}
    ui_record = read_json(package / 'third_party/recomp-ui/pspllr-ui.json') if package else {}
    lineage.extend([('package source identities not supplied', bool(record) and bool(ui_record)),
                    ('package engine is outside default history', ancestor(args.engine, record.get('engine_commit'), engine_default)),
                    ('package title source is missing or outside default history', ancestor(args.title, record.get('title_commit'), default_ref(args.title))),
                    ('package UI is outside master', ancestor(args.ui, ui_record.get('revision'), 'origin/master'))])
    row(1, lineage, f'{P}pspllr_launcher.py REVISION={ui_pin}; ' + '; '.join(dep_notes) + '; package build.json/UI receipt')

    cmake = title.text('CMakeLists.txt')
    private = [name for name in title.files if re.search(r'(?:^|/)(?:build|run|package|launcher|make_release)[^/]*\.(?:py|ps1|sh|cmd|cmake|cpp)$', name, re.I)]
    row(2, [('private title build/run/package mechanism: ' + ', '.join(private), not private),
            ('CMake is not a thin engine include', 'engine/cmake/pspllr_title.cmake' in cmake and
             not re.search(r'add_executable|add_custom|execute_process|CMAKE_(?:CXX|C)_FLAGS|PSPLLR_BUILD\s', cmake))],
        'title CMakeLists.txt includes engine/cmake/pspllr_title.cmake; game.toml declares assets and hook_producer')
    build = engine.text(P + 'native_build.py')
    source = engine.text(P + 'native_source.py')
    row(3, [('tracked original-input generation missing', all(name in build for name in ('guest_generate', '--image', '--nand', 'generation')) and
             engine.has(P + 'guest_generate.py', 'from input_generate import generate_inputs')),
            ('tracked source preparation missing', all(name in source for name in ('RUNTIME_REVISION', 'patches', 'install_owned_sources'))),
            ('recursive submodule URLs are not HTTPS', 'url = https://github.com/' in title.text('.gitmodules') and
             all(modules[s]['url'].startswith('https://github.com/') for s in modules.sections()))],
        f'python engine/{P}native_build.py --title game.toml --image <original.iso> --cache <shared-cache> --output <app>; native_source.py')
    diagnostic = json.loads(engine.text(P + 'mods/catalog.json'))
    recording_off = any(f['id'] == 'psp.diagnostics.recording' and f['enabled_by_default'] is False for f in diagnostic['features'])
    row(4, [('quick/native defaults missing', (bool(re.search(r"--profile[^\n]*default='quick'", build)) or "profile='quick'" in build) and bool(re.search(r"--build[^\n]*default='native'", build))),
            ('optimized release profile or quick-package refusal missing', all(s in build for s in ("'release'", '-O2', "args.profile!='release'", 'args.package'))),
            ('named LLE/stop-on-miss variants missing', all(s in build for s in ('qa-stop-on-miss', "args.build=='lle'", 'PSPLLR_STOP_ON_MISS'))),
            ('recording defaults on', recording_off),
            ('shared cache identity incomplete', all(s in build for s in ('fingerprint', 'RUNTIME_REVISION', 'args.build', 'args.profile', 'input_record', 'compiler')))],
        f'{P}native_build.py argparse/profile/fingerprint; mods/catalog.json recording=false')

    policy = engine.text(P + 'game_runtime_policy.py')
    report_header = engine.text('runtime/src/runtime/path_report.h')
    play = read_json(args.play_report)
    terminal = play.get('exit', {})
    completed = play.get('entry', {}).get('exitCode') == 0
    row(5, [('continuing counted player fallback not declared', all(s in policy for s in ('aot-with-residual', 'interpreterDispatches', 'fallbackLinked', 'PermitInterpretation'))),
            ('complete path-stage source report missing', all(s in report_header for s in ('controlWaitNs', 'guestAndServicesNs', 'renderPresentNs', 'bookkeepingNs'))),
            ('startup/exit evidence missing', bool(play.get('startup')) and bool(terminal)),
            ('runtime fallback policy rejected', terminal.get('fallbackLinked') is True and terminal.get('cpuPolicy') == 'aot-with-residual' and completed)],
        f'{P}game_runtime_policy.py; runtime/src/runtime/path_report.h; supplied Play startup/exit reports (partition scope is reported, not inferred)')
    plan = engine.text(P + 'runtime/Core/PspllrModPlan.cpp')
    row(6, [('mod operation/guard/transaction contract missing', all(s in plan for s in ('w.space != "ram" && w.space != "image"', 'rmod_apply(', 'rollbackClean', 'fingerprint', 'expected', 'hooks', 'overlays'))),
            ('blanket memory-write rejection found', bool(re.search(r'Memory::GetPointerWriteUnchecked', plan)) and
             not re.search(r'(?:RAM|image) writes? (?:are |is )?(?:forbidden|unsupported|disabled)', plan, re.I))],
        f'{P}runtime/Core/PspllrModPlan.cpp guarded writes, rmod_apply transaction/fingerprint/rollback, hooks and filesystem overlays; source contract only')
    catalog = json.loads(title.text(meta['launcher']['mod_catalog']))
    wide = next((f for f in catalog['features'] if f['id'] == meta['launcher'].get('widescreen_feature')), {})
    option = next((o for o in wide.get('options', []) if o['id'] == 'aspect'), {})
    manifests = [tomllib.loads(title.text(name)) for name in title.files
                 if name.endswith('/manifest.toml') and '/'+wide.get('id', '')+'/' in name]
    manifest_matches = all(any(feature.get('default_enabled') == wide.get('enabled_by_default')
                               for feature in manifest.get('feature', [])) and
                           any(item.get('id') == 'aspect' and item.get('default') == option.get('default')
                               for item in manifest.get('option', [])) for manifest in manifests)
    provider = engine.text(P + 'psp_launcher/launcher.cpp')
    try:
        ui_text = Tree(args.ui, ui_pin).text('src/common/backends/imgui/launcher_imgui.cpp') if ui_pin else ''
    except ValueError:
        ui_text = ''
    shortcuts = re.search(r'ImGui::(?:Button|MenuItem|Checkbox)\([^;\n]*"(?:Desktop Icon|Create Desktop Shortcut|Add to Steam)"', ui_text)
    row(7, [('shared Mods/friendly persistent controller integration missing', all(s in provider for s in ('game.mods=', 'controller_name', 'get_input', 'set_input', 'recomp_launcher_run_window'))),
            ('declared cover is untracked', meta['launcher'].get('cover') in title.files),
            ('widescreen choices/default mismatch', bool(wide.get('enabled_by_default')) and option.get('default') == 'adaptive' and
             {'adaptive', '16:9', '21:9', '32:9'} <= {c['value'] for c in option.get('choices', [])} and manifest_matches),
            ('native PSP Off aspect missing', engine.has(P + 'mods/PspllrMods.h', '480.0 / 272.0')),
            ('prohibited shortcut control found or UI source absent', bool(ui_text) and not shortcuts)],
        f'title game.toml/Mods catalog/cover; {P}psp_launcher/launcher.cpp; mods/PspllrMods.h; pinned shared UI source')
    row(8, [('original-image read-only admission missing', engine.has(P + 'pspllr_title.py', "path.open('rb')", 'hashlib.file_digest')),
            ('uncompressing to a plain ISO missing', engine.has(P + 'pspllr_image.py', 'make_plain', 'os.replace') and 'menu_answers' in bridge),
            ('shared reusable image library missing', engine.has(P + 'pspllr_inputs.py', 'pspllr.image-library.v1', 'remember_image', 'recalled_image') and
             all(s in bridge for s in ('remember_image', 'recalled_image'))),
            ('automatic extraction missing', engine.has(P + 'input_generate.py', 'iso', 'module'))],
        f'{P}pspllr_title.py admit_image; pspllr_inputs.py reusable SHA-256 library; input_generate.py. MHX boot_target=image needs no NAND/firmware import')

    dirty_tree = [f'{who}/{name}' for who, tree in (('engine', engine), ('title', title))
                  for name in tree.files if PAYLOAD.search(name) or GENERATED.search(name)]
    hygiene = [('tracked generated guest output/original-image candidate: ' + ', '.join(dirty_tree[:8]), not dirty_tree)]
    package_notes = 'No package supplied; embedded retail-data subsets and build paths are unverified'
    if package:
        paths = []
        binary_hashes = {}
        inventory = {}
        payloads = []
        for path in package.rglob('*'):
            if not path.is_file():
                continue
            name = path.relative_to(package).as_posix()
            if PAYLOAD.search(name) or GENERATED.search(name):
                payloads.append(name)
            with path.open('rb') as stream:
                magic = stream.read(4)
            if magic[:2] == b'MZ' or magic == b'\x7fELF':
                data = path.read_bytes()
                binary_hashes[name] = hashlib.sha256(data).hexdigest()
                # Scan real ASCII/UTF-16 strings, not coincidental instruction
                # bytes or text manufactured by removing all binary NULs.
                if not name.startswith('python/'):
                    narrow = (hit[0] for hit in re.finditer(rb'[\x20-\x7e]{6,}', data))
                    wide = (hit[0][::2] for hit in re.finditer(rb'(?:[\x20-\x7e]\x00){6,}', data))
                    if any(MACHINE.search(value) for value in narrow) or any(MACHINE.search(value) for value in wide):
                        paths.append(name)
            if args.embedded_audit and path.stat().st_size:
                if name in binary_hashes:
                    checksum = binary_hashes[name]
                else:
                    with path.open('rb') as stream:
                        checksum = hashlib.file_digest(stream, 'sha256').hexdigest()
                inventory[name] = dict(bytes=path.stat().st_size, sha256=checksum)
        hygiene.extend([('package has original-input/generated-output candidate: ' + ', '.join(payloads[:8]), not payloads),
                        ('package build-machine paths: ' + ', '.join(paths), not paths),
                        ('package runtime/licenses missing', bool(binary_hashes) and (package / 'notices').is_dir() and (package / 'third_party/recomp-ui').is_dir())])
        hygiene.extend(embedded_audit(args.embedded_audit, inventory, package, record, meta['input']))
        package_notes = 'Package path/input/license inventory checked; binary SHA-256=' + json.dumps(binary_hashes, sort_keys=True)
        package_notes += '; embedded-data receipt=' + str(args.embedded_audit or 'not supplied') + ' (bounded exact long runs and generated instruction-source audit)'
    else:
        hygiene.append(('player package not supplied', False))
    row(9, hygiene, 'Git tree inventory only (not all historical refs); ' + package_notes)
    acceptance = read_json(args.acceptance)
    accepted = acceptance.get('items', {})
    prior = bool(accepted) and all(item.get('result') == 'Pass' for item in accepted.values())
    accepted_engine = acceptance.get('engine_commit')
    retained = prior and ancestor(args.engine, accepted_engine, engine.commit)
    row(10, [('current-content build/Play evidence missing', bool(record) and same_player_inputs(args.engine, record.get('engine_commit'), engine.commit) and bool(terminal) and completed and bool(play.get('picture'))),
             ('current owner review missing (existing ancestor Passes remain accepted)' if retained else 'owner Pass receipt missing',
              prior and same_player_inputs(args.engine, accepted_engine, engine.commit))],
        f'acceptance={args.acceptance or "not supplied"}; Play={args.play_report or "not supplied"}; preserved ancestor Passes={retained}; no new audio/controller/gameplay acceptance inferred')
    return dict(schema='pspllr.title-done.v1', engine_commit=engine.commit, title_commit=title.commit,
                engine_default=engine_default, engine_ref=args.engine_ref, title_ref=args.title_ref,
                ui_pin=ui_pin, package=str(package) if package else None,
                embedded_audit=str(args.embedded_audit) if args.embedded_audit else None, checks=rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--ui', type=Path, required=True)
    parser.add_argument('--engine-ref', default='origin/main')
    parser.add_argument('--title-ref', default='origin/main')
    parser.add_argument('--dependency', action='append', default=[], metavar='NAME=CLONE')
    parser.add_argument('--package', type=Path, help='unpacked player package, not a build cache')
    parser.add_argument('--embedded-audit', type=Path, help='actual check_embedded_data.py JSON receipt; hashes verified, image scan not rerun')
    parser.add_argument('--acceptance', type=Path, help='existing owner acceptance JSON; never changes its results')
    parser.add_argument('--play-report', type=Path, help='existing startup/exit/picture report from actual launcher Play')
    parser.add_argument('--json', type=Path, help='optional output; keep private evidence outside the repository')
    parser.add_argument('title', type=Path)
    args = parser.parse_args()
    try:
        result = check(args)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(2, 'title_done: ' + str(error) + '\n')
    print(f'Engine `{result["engine_commit"]}` ({args.engine_ref}); title `{result["title_commit"]}` ({args.title_ref}).')
    print('Source checks read Git objects. Missing external evidence is Fail; earlier human Passes remain accepted.\n')
    print('| Check | Result | Evidence or missing condition |\n|---|---|---|')
    for row in result['checks']:
        print('| ' + ' | '.join(str(row[key]).replace('|', '\\|').replace('\n', ' ') for key in ('check', 'result', 'reason')) + ' |')
    if args.json:
        args.json.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    return int(any(row['result'] == 'Fail' for row in result['checks']))


if __name__ == '__main__':
    sys.exit(main())
