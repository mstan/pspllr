#!/usr/bin/env python3
"""Build a consistent donor host closure with reached native service families.

All header consumers are rebuilt together. Frozen inputs and generated guest
archives remain untouched; no incompatible old Kernel objects are mixed in.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil

from allocator_patch import corrected_source


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError('Kernel family source anchor changed')
    return text.replace(old, new)


def derive_header(original: str, registry: bool = False, registry_worker_caller: bool = False,
                  registry_category: bool = False, registry_key: bool = False) -> str:
    declarations = '''
    struct LightweightMutex { std::string name; std::uint32_t workarea; };
    std::map<std::int32_t, LightweightMutex> lw_mutexes_;
    void sceKernelCreateLwMutex(Ctx &ctx);
    void sceKernelDeleteLwMutex(Ctx &ctx);
    void sceKernelTryLockLwMutex(Ctx &ctx);
    void sceKernelLockLwMutex(Ctx &ctx);
    void sceKernelUnlockLwMutex(Ctx &ctx);
    void sceKernelTotalMemSize(Ctx &ctx);
    void sceKernelSetCompiledSdkVersion660(Ctx &ctx);
    void sceKernelGetCompiledSdkVersion(Ctx &ctx);
    void sceKernelSetCompilerVersion(Ctx &ctx);
    std::uint32_t compiled_sdk_version_{}, compiler_version_{};
    bool compiled_sdk_known_{}, compiler_version_known_{};
    std::filesystem::path flash1_root_;
    std::uint32_t try_lwmutex(std::uint32_t area, std::int32_t count);
'''
    if registry:
        declarations += '''
    struct RegistryState;
    std::shared_ptr<RegistryState> registry_state_;
    void sceRegOpenRegistry(Ctx &ctx);
    void sceRegCloseRegistry(Ctx &ctx);
'''
    if registry_category:
        declarations += '''
    void sceRegOpenCategory(Ctx &ctx);
    void sceRegCloseCategory(Ctx &ctx);
'''
    if registry_key:
        declarations += '''
    void sceRegGetKeyInfoByName(Ctx &ctx);
    void sceRegGetKeyValueByName(Ctx &ctx);
'''
    public_methods = '''    explicit Kernel(psprecomp::Runtime &runtime);
    void set_flash1_root(std::filesystem::path root) { flash1_root_ = std::move(root); }
    // PSP thread attributes distinguish kernel, VSH, USB/WLAN and user callers.
    [[nodiscard]] unsigned current_user_level() const noexcept {
        const auto found = threads_.find(current_uid_);
        if (found == threads_.end()) return 0;
        const auto role = found->second.attr & 0xE0000000u;
        return role == 0xC0000000u ? 4u : role == 0xA0000000u ? 2u :
               (role & 0x80000000u) != 0 ? 1u : 8u;
    }'''
    if registry_worker_caller:
        public_methods += '''
    [[nodiscard]] std::int32_t current_thread_id() const noexcept { return current_uid_; }
    [[nodiscard]] std::uint32_t current_thread_attributes() const noexcept {
        const auto found = threads_.find(current_uid_);
        return found == threads_.end() ? 0u : found->second.attr;
    }
    [[nodiscard]] bool current_thread_stack_contains(std::uint32_t pointer) const noexcept {
        const auto found = threads_.find(current_uid_);
        return found != threads_.end() && pointer <= found->second.stack_top &&
               pointer >= found->second.stack_top - found->second.stack_size;
    }'''
    original = replace_once(original, '    explicit Kernel(psprecomp::Runtime &runtime);', public_methods)
    original = replace_once(original,
        'void boot(std::uint32_t entry, std::uint32_t gp, const std::string &module_path);',
        'void boot(std::uint32_t entry, std::uint32_t gp, const std::string &module_path, std::uint32_t attr = 0);')
    return replace_once(original, '    std::string halt_reason_;\n', '    std::string halt_reason_;\n' + declarations)


def derive_source(original: str, registry: bool = False, registry_category: bool = False,
                  registry_key: bool = False) -> str:
    registrations = '''
    hle(tm, 0x19CFF145u, "sceKernelCreateLwMutex", &Kernel::sceKernelCreateLwMutex);
    hle(tm, 0x60107536u, "sceKernelDeleteLwMutex", &Kernel::sceKernelDeleteLwMutex);
    hle("Kernel_Library", 0xDC692EE3u, "sceKernelTryLockLwMutex", &Kernel::sceKernelTryLockLwMutex);
    hle("Kernel_Library", 0xBEA46419u, "sceKernelLockLwMutex", &Kernel::sceKernelLockLwMutex);
    hle("Kernel_Library", 0x15B6446Bu, "sceKernelUnlockLwMutex", &Kernel::sceKernelUnlockLwMutex);
    hle("SysMemUserForUser", 0xACBD88CAu, "sceKernelTotalMemSize", &Kernel::sceKernelTotalMemSize);
    hle("SysMemUserForUser", 0x358CA1BBu, "sceKernelSetCompiledSdkVersion660", &Kernel::sceKernelSetCompiledSdkVersion660);
    hle("SysMemUserForUser", 0xFC114573u, "sceKernelGetCompiledSdkVersion", &Kernel::sceKernelGetCompiledSdkVersion);
    hle("SysMemUserForUser", 0xB4F00CB5u, "sceKernelGetCompiledSdkVersion660", &Kernel::sceKernelGetCompiledSdkVersion);
'''
    if registry:
        registrations += '''
    hle("sceReg", 0x92E41280u, "sceRegOpenRegistry", &Kernel::sceRegOpenRegistry);
    hle("sceReg", 0xFA8A5739u, "sceRegCloseRegistry", &Kernel::sceRegCloseRegistry);
'''
    if registry_category:
        registrations += '''
    hle("sceReg", 0x1D8A762Eu, "sceRegOpenCategory", &Kernel::sceRegOpenCategory);
    hle("sceReg", 0x0CAE832Bu, "sceRegCloseCategory", &Kernel::sceRegCloseCategory);
'''
    if registry_key:
        registrations += '''
    hle("sceReg", 0xC5768D02u, "sceRegGetKeyInfoByName", &Kernel::sceRegGetKeyInfoByName);
    hle("sceReg", 0x30BE0259u, "sceRegGetKeyValueByName", &Kernel::sceRegGetKeyValueByName);
'''
    text = replace_once(corrected_source(original), '    const char *tm = "ThreadManForUser";\n',
                        '    const char *tm = "ThreadManForUser";\n' + registrations)
    text = replace_once(text, 'hle(sm, 0xF77D77CBu, "sceKernelSetCompilerVersion", &Kernel::return_zero);',
                        'hle(sm, 0xF77D77CBu, "sceKernelSetCompilerVersion", &Kernel::sceKernelSetCompilerVersion);')
    text = replace_once(text,
        'void Kernel::boot(std::uint32_t entry, std::uint32_t gp, const std::string &module_path) {',
        'void Kernel::boot(std::uint32_t entry, std::uint32_t gp, const std::string &module_path, std::uint32_t attr) {')
    text = replace_once(text, '    t.name = "pspweb_loader";\n', '    t.name = "pspweb_loader";\n    t.attr = attr;\n')
    return replace_once(text,
        '    const std::filesystem::path &root =\n'
        '        (device.rfind("ms", 0) == 0 || device.rfind("fatms", 0) == 0) ? memstick_root_ : disc_root_;',
        '''    if (device == "flash0") return resolve_case(flash_root_, rest);
    if (device == "flash1") {
        if (flash1_root_.empty()) throw std::runtime_error("native flash1 root is not configured");
        return resolve_case(flash1_root_, rest);
    }
    const std::filesystem::path &root =
        (device.rfind("ms", 0) == 0 || device.rfind("fatms", 0) == 0) ? memstick_root_ : disc_root_;''')


def validate_frozen_sources(candidate: Path, manifest: dict) -> dict[str, str]:
    expected_sources = {entry['path']: entry['sha256'].lower() for entry in manifest['source_closure']['files']}
    # Generated guest files remain immutable link inputs, never scan targets.
    for relative, expected in expected_sources.items():
        if not (relative.startswith('PSPRecomp/profiles/web/host/') or
                relative.startswith('PSPRecomp/include/') or
                (relative.startswith('PSPRecomp/profiles/web/third_party/at3_standalone/') and
                 Path(relative).suffix in {'.h', '.hpp'})):
            continue
        if digest(candidate / 'overlay' / relative) != expected:
            raise ValueError('Frozen native source/header changed: ' + relative)
    return expected_sources


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--link-inputs', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--registry-family', action='store_true',
                        help='select the separate GPL Registry handle candidate for bounded comparison')
    parser.add_argument('--registry-worker-caller', action='store_true',
                        help='build the separate Registry worker-caller candidate; requires paired qualification')
    parser.add_argument('--registry-category-family', action='store_true',
                        help='select bounded category operations with owned image parsing; requires worker caller')
    parser.add_argument('--registry-key-family', action='store_true',
                        help='select bounded read-only integer key operations; requires category family')
    parser.add_argument('--rtc-registration-family', action='store_true',
                        help='select bounded same-owner RTC callback registration; requires Registry key family')
    args = parser.parse_args()
    if args.registry_worker_caller and not args.registry_family:
        parser.error('--registry-worker-caller requires --registry-family')
    if args.registry_category_family and not args.registry_worker_caller:
        parser.error('--registry-category-family requires --registry-family --registry-worker-caller')
    if args.registry_key_family and not args.registry_category_family:
        parser.error('--registry-key-family requires --registry-family --registry-worker-caller --registry-category-family')
    if args.rtc_registration_family and not args.registry_key_family:
        parser.error('--rtc-registration-family requires --registry-family --registry-worker-caller --registry-category-family --registry-key-family')
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    rtc_patch = None
    if args.rtc_registration_family:
        import rtc_registration_patch as rtc_patch
    output.mkdir(parents=True, exist_ok=False)
    host = output / 'host'
    objects = output / 'objects'
    host.mkdir()
    objects.mkdir()
    repo = Path(__file__).resolve().parents[2]
    spec = importlib.util.spec_from_file_location('native_player_builder', repo / 'tools/native_player/build_player.py')
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'scratch')
    original_host = args.candidate / 'overlay/PSPRecomp/profiles/web/host'
    manifest = builder.require_manifest(args.candidate)
    inputs = builder.validate_link_inputs(args.link_inputs, args.candidate, manifest)
    expected_sources = validate_frozen_sources(args.candidate, manifest)
    source_records = []
    for original in sorted(original_host.iterdir()):
        if original.suffix not in {'.hpp', '.cpp'}:
            continue
        relative = original.relative_to(args.candidate / 'overlay').as_posix()
        if relative not in expected_sources or digest(original) != expected_sources[relative]:
            raise ValueError('Host source is absent from the frozen closure: ' + relative)
        target = host / original.name
        text = original.read_text(encoding='utf-8')
        if original.name == 'kernel.hpp':
            text = derive_header(text, args.registry_family, args.registry_worker_caller,
                                 args.registry_category_family, args.registry_key_family)
            if rtc_patch is not None:
                text = rtc_patch.derive_header(text)
        elif original.name == 'kernel.cpp':
            text = derive_source(text, args.registry_family, args.registry_category_family,
                                 args.registry_key_family)
            if rtc_patch is not None:
                text = rtc_patch.derive_kernel_source(text)
        elif original.name == 'devices.cpp' and rtc_patch is not None:
            text = rtc_patch.derive_devices_source(text)
        target.write_text(text, encoding='utf-8', newline='\n')
        source_record = {'path': str(target), 'original_sha256': digest(original), 'sha256': digest(target)}
        if args.rtc_registration_family and original.name == 'devices.cpp':
            source_record.update({'license': 'GPL-3.0-or-later',
                                  'notice': 'RTC_REGISTRATION_NOTICE.md',
                                  'object_role': 'host:devices.cpp.o'})
        source_records.append(source_record)
    extra = Path(__file__).with_name('lwmutex.cpp')
    shutil.copyfile(extra, host / extra.name)
    source_records.append({'path': str(host / extra.name), 'sha256': digest(extra), 'authored_source': str(extra)})
    provider_memory = Path(__file__).with_name('provider_memory.cpp')
    shutil.copyfile(provider_memory, host / provider_memory.name)
    source_records.append({'path': str(host / provider_memory.name), 'sha256': digest(provider_memory), 'authored_source': str(provider_memory)})
    registry_sources = []
    category_sources = []
    key_sources = []
    license_records = []
    if args.registry_family:
        registry_source = Path(__file__).with_name('registry.cpp')
        if args.registry_worker_caller:
            text = registry_source.read_text(encoding='utf-8')
            guard = 'current_uid_ <= 0 || current_user_level() != 4'
            if text.count(guard) != 2:
                raise ValueError('Registry caller-scope anchors changed')
            text = text.replace(guard, 'current_uid_ <= 0 || (current_user_level() != 4 && '
                                      'current_thread_attributes() != 0x00104000u)')
            text = replace_once(text,
                'std::uint32_t address, std::uint32_t size) {\n'
                '    if ((address & 3) != 0 || address < 0x08800000 ||',
                'std::uint32_t address, std::uint32_t size, bool worker = false) {\n'
                '    if ((address & 3) != 0 || address < (worker ? 0x08000000u : 0x08800000u) ||')
            for arguments in ('param, 0x110', 'output, 4'):
                text = replace_once(text, 'require_user_span(memory, ' + arguments + ');',
                    'require_user_span(memory, ' + arguments + ', current_thread_attributes() == 0x00104000u);')
            if args.registry_category_family:
                import registry_category_patch
                category_sources = [Path(registry_category_patch.__file__).resolve(),
                                    Path(__file__).with_name('registry_category.cpp'),
                                    Path(__file__).with_name('registry_image.hpp'),
                                    repo / 'runtime/src/crypto/sha1.cpp',
                                    repo / 'runtime/src/crypto/sha1.hpp']
                for extra_source in category_sources[2:]:
                    target = host / extra_source.name
                    shutil.copyfile(extra_source, target)
                    source_records.append({'path': str(target), 'sha256': digest(target),
                                           'authored_source': str(extra_source)})
            if args.registry_key_family:
                import registry_key_patch
                text = registry_key_patch.derive(text)
                key_sources = [Path(registry_key_patch.__file__).resolve(),
                               Path(__file__).with_name('registry_key.cpp')]
                for extra_source in key_sources[1:]:
                    target = host / extra_source.name
                    shutil.copyfile(extra_source, target)
                    source_records.append({'path': str(target), 'sha256': digest(target),
                                           'authored_source': str(extra_source), 'license': 'GPL-3.0-or-later'})
            elif args.registry_category_family:
                import registry_category_patch
                text = registry_category_patch.derive(text)
            (host / registry_source.name).write_text(text, encoding='utf-8', newline='\n')
        else:
            shutil.copyfile(registry_source, host / registry_source.name)
        source_records.append({'path': str(host / registry_source.name), 'sha256': digest(host / registry_source.name),
                               'authored_source': str(registry_source), 'license': 'GPL-3.0-or-later'})
        registry_sources.append(registry_source)
        notices = [Path(__file__).with_name('REGISTRY_NOTICE.md'),
                   repo / 'docs/licenses/GPL-3.0.txt',
                   repo / 'docs/licenses/NAKAGAWA-NOTICE-42eb5a7.md']
        if args.registry_category_family:
            notices.append(Path(__file__).with_name('REGISTRY_CATEGORY_NOTICE.md'))
        if args.registry_key_family:
            notices.append(Path(__file__).with_name('REGISTRY_KEY_NOTICE.md'))
        if args.rtc_registration_family:
            notices.append(Path(__file__).with_name('RTC_REGISTRATION_NOTICE.md'))
        for notice in notices:
            target = output / 'licenses' / notice.name
            target.parent.mkdir(exist_ok=True)
            shutil.copyfile(notice, target)
            license_records.append({'path': str(target), 'source': str(notice), 'sha256': digest(target)})
    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    overlay = args.candidate / 'overlay/PSPRecomp'
    flags = ['/usr/bin/c++', '-O3', '-DNDEBUG', '-std=c++20', '-Wall', '-Wextra',
             '-I' + builder.wsl_path(overlay / 'include'), '-I' + builder.wsl_path(host),
             '-I' + builder.wsl_path(overlay / 'profiles/web/third_party/at3_standalone'), *cflags]
    object_records = []
    commands = []
    names = [*builder.HOST_OBJECT_NAMES, 'lwmutex.cpp.o', 'provider_memory.cpp.o']
    if args.registry_family:
        names.append('registry.cpp.o')
    if args.registry_category_family:
        names.append('sha1.cpp.o')
    for name in names:
        source = host / name[:-2]
        target = objects / name
        command = [*flags, '-c', builder.wsl_path(source), '-o', builder.wsl_path(target)]
        if args.registry_key_family and name == 'registry.cpp.o':
            command.insert(1, '-DPSP_REGISTRY_KEY_FAMILY=1')
        result = builder.run_wsl(command, capture=True, check=False)
        (output / (name + '.stdout')).write_text(result.stdout, encoding='utf-8', newline='\n')
        (output / (name + '.stderr')).write_text(result.stderr, encoding='utf-8', newline='\n')
        if result.returncode:
            raise RuntimeError(f'Native host compilation failed: {name}; see preserved stderr')
        object_records.append({'role': 'host:' + name, 'path': str(target), 'sha256': digest(target)})
        commands.append(command)
        print(json.dumps({'compiled': name}), flush=True)
    receipt = {'schema': 'native-kernel-family-build.v1', 'candidate': str(args.candidate.resolve()),
               'capabilities': ['explicit-flash-mounts-v1'] + (['registry-handle-candidate-v1'] if args.registry_family else [])
                               + (['registry-worker-caller-candidate-v1'] if args.registry_worker_caller else [])
                               + (['registry-category-candidate-v1'] if args.registry_category_family else [])
                               + (['registry-key-candidate-v1'] if args.registry_key_family else [])
                               + (['rtc-registration-candidate-v1'] if args.rtc_registration_family else []),
               'frozen_inputs': inputs, 'header': str(host / 'kernel.hpp'),
               'sources': source_records, 'objects': object_records, 'compile_commands': commands,
               'linux_environment': builder.wsl_environment(),
               'licenses': license_records,
               'qualification': 'build only; allocator and lightweight mutex comparison still required',
               'patch_sources': {str(path): digest(path) for path in (
                   Path(__file__).resolve(), Path(__file__).with_name('allocator_patch.py'), extra,
                   provider_memory, *registry_sources, *category_sources, *key_sources,
                   *((Path(rtc_patch.__file__).resolve(), Path(__file__).with_name('RTC_REGISTRATION_NOTICE.md'))
                     if rtc_patch is not None else ()))}}
    if rtc_patch is not None:
        receipt['historical_private_rtc_candidate_sources'] = {
            'build_dependency': False,
            'files': rtc_patch.HISTORICAL_PRIVATE_CANDIDATE_SOURCE_PINS,
        }
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
