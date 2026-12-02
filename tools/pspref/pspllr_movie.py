# SPDX-License-Identifier: GPL-3.0-only
"""Build-selected movie frontend in the one adopted runtime domain.

The original MPEG/PSMF library counterpart shares native kernel and codecs.
It is not whole-machine LLE; PSMFPlayer is absent from the qualified MMX route.
"""
from pathlib import Path
import hashlib
import json

from xmb_native_leaf import replace_once

BACKENDS = ('native', 'original-library')
FILES = (
    'Core/HW/PspllrMovie.inl', 'Core/HW/PspllrAudioPes.h',
    'Core/HW/PspllrAudioPes.inl', 'Core/HW/PspllrMpegSource.h',
    'Core/HW/AvcDecoder.h', 'Core/HW/AvcDecoder.cpp',
    'Core/HW/MediaEngine.h', 'Core/HW/MediaEngine.cpp',
    'Core/HLE/PspllrMpegRingOwnership.h', 'Core/HLE/sceMpeg.h',
    'Core/HLE/sceMpeg.cpp', 'Core/HLE/sceVideocodec.cpp',
    'Core/HLE/PspllrVideocodecReplay.h', 'Common/Serialize/Serializer.h',
)


def package():
    # Repository assets and already-frozen overlay sources each have one copy.
    # A frozen overlay takes precedence even if a stray movie/ directory exists.
    parent = Path(__file__).resolve().parent
    return parent if (parent / 'receipt.json').is_file() else parent / 'movie'


def asset_bytes(name):
    if name not in FILES:
        raise ValueError('Unknown movie source asset')
    source = package()
    target = source / name
    if source.name == 'movie' and source.parent == Path(__file__).resolve().parent:
        return target.read_bytes()
    # overlay_material verifies the generator/helpers, but these C++ inputs
    # must be checked before reading them to derive the expected build sources.
    receipt = json.loads((source / 'receipt.json').read_bytes())
    matches = [row for row in receipt['files']
               if Path(row['path']).resolve() == target.resolve()]
    if len(matches) != 1:
        raise ValueError('Movie source has no unique frozen receipt pin: ' + name)
    row = matches[0]
    data = target.read_bytes()
    if len(data) != row['bytes'] or hashlib.sha256(data).hexdigest() != row['sha256']:
        raise ValueError('Frozen movie source differs from its receipt: ' + name)
    return data


def audio_selection_source(text):
    """Adapt both PSMF callers to the setter's honest void contract."""
    replacements=(
        ('\tif (next == psmfplayer->audioStreamNum || !psmfplayer->mediaengine->setAudioStream(next)) {\n'
         '\t\treturn hleReportError(Log::ME, SCE_PSMFPLAYER_ERROR_INVALID_STREAM, "no stream to switch to");\n\t}\n',
         '\tif (next == psmfplayer->audioStreamNum) {\n'
         '\t\treturn hleReportError(Log::ME, SCE_PSMFPLAYER_ERROR_INVALID_STREAM, "no stream to switch to");\n\t}\n'
         '\tpsmfplayer->mediaengine->setAudioStream(next);\n'),
        ('\tif (psmfplayer->totalAudioStreams < 2 || !psmfplayer->mediaengine->setAudioStream(audioStreamNum)) {\n'
         '\t\treturn hleReportError(Log::ME, SCE_PSMFPLAYER_ERROR_INVALID_STREAM, "unable to change stream");\n\t}\n',
         '\tpsmfplayer->mediaengine->setAudioStream(audioStreamNum);\n'))
    for old,new in replacements:
        if new in text:continue
        text=replace_once(text,old,new)
    return text


def apply(files, root, backend, atrac_backend):
    if backend not in BACKENDS or atrac_backend not in BACKENDS:
        raise ValueError('Unsupported fixed movie/ATRAC selection')
    files = dict(files)
    for name in FILES:
        files[name] = asset_bytes(name)
    from xmb_native_leaf import git
    name='Core/HLE/scePsmf.cpp'
    text=files[name].decode() if name in files else git(root,'show','HEAD:'+name)+'\n'
    files[name]=audio_selection_source(text).encode()

    name = 'Core/HLE/PspllrServices.h'
    text = files[name].decode()
    text = replace_once(text, 'inline constexpr int atracFlag = 2;',
        'inline constexpr bool originalMovie = ' +
        ('true' if backend == 'original-library' else 'false') + ';\n'
        'inline constexpr const char *movieBackend = "' + backend + '";\n'
        'inline constexpr int movieFlags = 4 | 8 | 16;\n'
        'inline constexpr int atracFlag = 2;')
    text = replace_once(text,
        '    return original ? flags | atracFlag : flags & ~atracFlag;',
        '    flags = original ? flags | atracFlag : flags & ~atracFlag;\n'
        '    return originalMovie ? flags | movieFlags : flags & ~movieFlags;')
    text = replace_once(text,
        '    return (flags & atracFlag) == (original ? atracFlag : 0);',
        '    return (flags & atracFlag) == (original ? atracFlag : 0) &&\n'
        '        (flags & movieFlags) == (originalMovie ? movieFlags : 0);')
    text = replace_once(text, 'sectionVersion < 6', 'sectionVersion < 9')
    text = replace_once(text, '    return true;\n}\n}',
        '    int movie = originalMovie ? 1 : 0;\n'
        '    Do(p, movie);\n'
        '    if (p.Failed()) return false;\n'
        '    if (p.mode == p.MODE_READ && movie != (originalMovie ? 1 : 0)) {\n'
        '        p.SetError(p.ERROR_FAILURE);\n        return false;\n    }\n'
        '    return true;\n}\n}')
    files[name] = text.encode()

    name = 'Core/SaveState.cpp'
    files[name] = replace_once(files[name].decode(),
        'p.Section("SaveStart", 1, 6)', 'p.Section("SaveStart", 1, 9)').encode()

    name = 'headless/Headless.cpp'
    text = files[name].decode()
    text = replace_once(text, '"graphics", "debugger_port", "atrac_backend",',
        '"graphics", "debugger_port", "atrac_backend", "movie_backend",')
    text = replace_once(text,
        '    std::string atrac = PspllrServices::backend;',
        '    std::string movie = PspllrServices::movieBackend;\n'
        '    if (!Text(root, "movie_backend", movie, false) ||\n'
        '        movie != PspllrServices::movieBackend) return false;\n'
        '    std::string atrac = PspllrServices::backend;')
    # The reference frontend can load firmware modules from the selected NAND.
    # Reuse the existing bounded VSH input/file-identity protection for them.
    text = replace_once(text,
        '        inputs.push_back(path);\n    }\n    if (s.bootTarget == "vsh") {',
        '        inputs.push_back(path);\n    }\n'
        '    if (s.bootTarget == "vsh" || PspllrServices::originalMovie) {')
    text = replace_once(text,
        'std::filesystem::recursive_directory_iterator it(std::filesystem::u8path(s.nand), error), end;\n'
        '        if (error) return false;',
        'std::filesystem::recursive_directory_iterator it(std::filesystem::u8path(s.nand), error), end;\n'
        '        // Image-only reference modules need no pre-existing NAND.\n'
        '        // A failed iterator is end; only missing image NAND is empty.\n'
        '        if (PspllrServices::originalMovie && s.bootTarget != "vsh" &&\n'
        '            error == std::errc::no_such_file_or_directory) error.clear();\n'
        '        if (error) return false;')
    old = '\\"atrac-streaming\\":\\"' + atrac_backend + '\\"}'
    if text.count(old) != 2:
        raise ValueError('Movie report/description anchors changed')
    text = text.replace(old,
        '\\"atrac-streaming\\":\\"' + atrac_backend +
        '\\",\\"movie\\":\\"' + backend + '\\"}')
    files[name] = text.encode()
    return files
