# SPDX-License-Identifier: GPL-3.0-only
"""Adopt shared atomic publication without changing PSP serialization or replay.

The default player build applies the committed runtime patch series to pinned
upstream source. This legacy adoption adapter can also compose an explicit
developer overlay. CPU, media, renderer, input and Memory Stick formats are unchanged.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re

CORE_REVISION = '6d5d4a17284a1871087d6c06575c505b8de29ba2'
PREFIX = 'ext/recomp-persistence-core/'
CORE_FILES = ('include/recomp_persistence/atomic_file.h', 'src/atomic_file.c',
              'LICENSE', 'PROVENANCE.md')


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Shared persistence source contract changed: ' + old[:72])
    return text.replace(old, new)


def apply(files, root, core=None, diagnostics=None):
    root = Path(root)
    result = dict(files)
    if core is None:
        candidates = (Path(__file__).resolve().parents[2] / 'external/recomp-persistence-core',
                      root / PREFIX)
        core = next((p for p in candidates if (p / CORE_FILES[0]).is_file()), None)
    if core is None:
        raise ValueError('Initialize the pinned recomp-persistence-core submodule')
    core = Path(core)

    def read(name):
        return result[name].decode('utf-8') if name in result else (root/name).read_text(encoding='utf-8')

    name = 'Common/Serialize/Serializer.cpp'
    text = read(name)
    text = '#include "recomp_persistence/atomic_file.h"\n' + text
    text = replace_once(text, '''\tFile::IOFile pFile(filename, "wb");
\tif (!pFile) {
\t\tERROR_LOG(Log::SaveState, "ChunkReader: Error opening file for write");
\t\tfree(buffer);
\t\treturn ERROR_BAD_FILE;
\t}

''', '')
    start = text.index('\t// Now let\'s start writing out the file...')
    end = text.index('\n\tINFO_LOG(Log::SaveState, "ChunkReader: Done writing %s"', start)
    text = text[:start] + '''\t// Publish exactly the existing header/title/compressed payload as one
\t// shared atomic transaction. A failed replacement preserves the prior file.
\tstd::vector<u8> image;
\ttry {
\t\timage.resize(sizeof(header) + sizeof(titleFixed) + writeLen);
\t} catch (...) {
\t\tfree(buffer);
\t\treturn ERROR_BAD_FILE;
\t}
\tmemcpy(image.data(), &header, sizeof(header));
\tmemcpy(image.data() + sizeof(header), titleFixed, sizeof(titleFixed));
\tif (writeLen) memcpy(image.data() + sizeof(header) + sizeof(titleFixed), writeData, writeLen);
\tfree(buffer);
\tif (!recomp_atomic_file_store(filename.c_str(), image.data(), image.size())) {
\t\tERROR_LOG(Log::SaveState, "ChunkReader: Atomic publication failed");
\t\treturn ERROR_BAD_FILE;
\t}
''' + text[end:]
    result[name] = text.encode('utf-8')

    # Review uses the existing debugger and normal shutdown, without window
    # automation. The first owner-visible frame can wait for the selector.
    name = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    text = read(name)
    text = replace_once(text, 'DebuggerSubscriber *WebSocketCPUCoreInit(DebuggerEventHandlerMap &map) {',
        '''static void PspllrSessionClose(DebuggerRequest &req) {
    req.Respond().writeBool("closing", true);
    Core_Stop();
}

DebuggerSubscriber *WebSocketCPUCoreInit(DebuggerEventHandlerMap &map) {
    map["pspllr.session.close"] = &PspllrSessionClose;''')
    result[name] = text.encode('utf-8')
    name = 'headless/Headless.cpp'
    text = read(name)
    text = replace_once(text, 'if (s.port) args.push_back("--debugger-run=" + std::to_string(s.port));',
        'if (s.port) args.push_back(std::string(std::getenv("PSPLLR_REVIEW_PAUSED") ? "--debugger=" : "--debugger-run=") + std::to_string(s.port));')
    result[name] = text.encode('utf-8')

    name = 'Core/PspllrPlaytest.inl'
    if name in result or (root/name).exists():
        text = '#include "recomp_persistence/atomic_file.h"\n' + read(name)
        text = replace_once(text, ''' std::ofstream out(p,std::ios::binary|std::ios::trunc);out<<text<<'\\n';out.close();if(out.fail())throw std::runtime_error("diagnostic metadata write");''', ''' const auto bytes=text+'\\n';
 if(!recomp_atomic_file_store(p.u8string().c_str(),bytes.data(),bytes.size()))throw std::runtime_error("diagnostic metadata atomic publication");''')
        match = re.search(r'static const char \*Runtime="([0-9a-f]{64})";', text)
        if not match:
            raise ValueError('Shared persistence needs an already resolved runtime identity')
        seed = match[1].encode() + Path(__file__).read_bytes() + result['Common/Serialize/Serializer.cpp']
        for relative in CORE_FILES:
            seed += (core/relative).read_bytes()
        text = text.replace(match[0], 'static const char *Runtime="'+hashlib.sha256(seed).hexdigest()+'";')
        result[name] = text.encode('utf-8')

    # These additions support the complete corresponding-source MSBuild/CMake
    # rebuild as well as targeted ABI-preserving object replacement.
    for name in ('Common/Common.vcxproj', 'Core/Core.vcxproj'):
        text = read(name)
        text = text.replace('<AdditionalIncludeDirectories>',
                            '<AdditionalIncludeDirectories>../ext/recomp-persistence-core/include;')
        if name.startswith('Common/'):
            text = replace_once(text, '\n</Project>', '''\n  <ItemGroup>
    <ClCompile Include="..\\ext\\recomp-persistence-core\\src\\atomic_file.c">
      <CompileAs>CompileAsC</CompileAs>
      <PrecompiledHeader>NotUsing</PrecompiledHeader>
    </ClCompile>
  </ItemGroup>
</Project>''')
        result[name] = text.encode('utf-8')
    name = 'Common/CMakeLists.txt'
    text = read(name)
    text += '''
# PSP state/replay formats stay owned by their existing serializers.
target_sources(Common PRIVATE ../ext/recomp-persistence-core/src/atomic_file.c)
target_include_directories(Common PUBLIC ../ext/recomp-persistence-core/include)
'''
    result[name] = text.encode('utf-8')
    for relative in CORE_FILES:
        result[PREFIX+relative] = (core/relative).read_bytes()
    result[PREFIX+'revision.txt'] = (CORE_REVISION+'\n').encode('ascii')
    from pspllr_shared_diagnostics import apply as apply_diagnostics
    return apply_diagnostics(result, root, diagnostics)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path,
                        help='Fresh overlay folder; the original source kit stays read-only')
    args = parser.parse_args()
    if args.output.exists():
        raise ValueError('Output already exists')
    files = apply({}, args.source)
    args.output.mkdir(parents=True)
    rows = []
    for name, data in files.items():
        dest = args.output/name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        rows.append(dict(path=name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest()))
    (args.output/'shared-services.json').write_text(json.dumps(dict(
        core=CORE_REVISION, files=rows, source=str(args.source.resolve()),
        preserved='PSP CPU/ABI, state envelope/compression, replay events, native saves, HLE/media/input/D3D11'), indent=2)+'\n')


if __name__ == '__main__':
    main()
