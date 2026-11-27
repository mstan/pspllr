# SPDX-License-Identifier: GPL-3.0-only
"""Compose the shared opaque recorder owner into the corresponding-source kit.

Only the native recorder codec remains in PspllrPlaytestWriter.h. The provider
is MIT; PPSSPP replay/state/HTTP/WebSocket services remain in their adapters.
"""
from pathlib import Path
import hashlib
import re

REVISION = 'baaf819f6e9b01efe248d67ff911f7c2c8f8e3e6'
PREFIX = 'ext/recomp-diagnostics-core/'
FILES = ('include/recomp_diagnostics/opaque_writer.hpp', 'src/opaque_writer.cpp',
         'LICENSE', 'LICENSE-SCOPE.md', 'PROVENANCE.md')


def apply(files, root, core=None):
    root = Path(root)
    if core is None:
        core = Path(__file__).resolve().parents[2] / 'external/recomp-diagnostics-core'
    core = Path(core)
    if not (core/FILES[0]).is_file():
        raise ValueError('Initialize the pinned shared diagnostics submodule')
    result = dict(files)

    def read(name):
        return result[name].decode('utf-8') if name in result else (root/name).read_text(encoding='utf-8')

    for name in ('Common/Common.vcxproj', 'Core/Core.vcxproj'):
        text = read(name)
        text = text.replace('<AdditionalIncludeDirectories>',
            '<AdditionalIncludeDirectories>$(ProjectDir)..\\ext\\recomp-diagnostics-core\\include;')
        if name.startswith('Common/'):
            if text.count('\n</Project>') != 1:
                raise ValueError('Shared diagnostics Common project anchor changed')
            text = text.replace('\n</Project>', '''
  <ItemGroup>
    <ClCompile Include="..\\ext\\recomp-diagnostics-core\\src\\opaque_writer.cpp">
      <CompileAs>CompileAsCpp</CompileAs>
      <PrecompiledHeader>NotUsing</PrecompiledHeader>
      <LanguageStandard>stdcpp17</LanguageStandard>
    </ClCompile>
  </ItemGroup>
</Project>''')
        result[name] = text.encode('utf-8')
    name = 'Common/CMakeLists.txt'
    result[name] = (read(name) + '''
# Shared bounded recorder worker; native replay/state codecs remain in Core.
target_sources(Common PRIVATE ../ext/recomp-diagnostics-core/src/opaque_writer.cpp)
target_include_directories(Common PUBLIC ../ext/recomp-diagnostics-core/include)
target_compile_features(Common PRIVATE cxx_std_17)
''').encode('utf-8')
    for relative in FILES:
        result[PREFIX+relative] = (core/relative).read_bytes()
    result[PREFIX+'revision.txt'] = (REVISION+'\n').encode('ascii')
    name = 'Core/PspllrPlaytest.inl'
    if name in result or (root/name).exists():
        text = read(name)
        match = re.search(r'static const char \*Runtime="([0-9a-f]{64})";', text)
        if not match:
            raise ValueError('Shared diagnostic owner requires a resolved runtime identity')
        seed = match[1].encode() + Path(__file__).read_bytes()
        for relative in FILES:
            seed += result[PREFIX+relative]
        text = text.replace(match[0], 'static const char *Runtime="'+hashlib.sha256(seed).hexdigest()+'";')
        result[name] = text.encode('utf-8')
    return result
