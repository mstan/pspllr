# SPDX-License-Identifier: GPL-3.0-only
"""Widescreen from title data: which compiled instructions carry the picture's shape, and where 2D belongs.

A title names its data file with ``[launcher] wide_scene`` beside ``widescreen_feature``. The generator
adds one call behind each named instruction, so the title's code stays compiled: no guest word changes,
the live-word guard keeps its original word and nothing falls to a slower tier. With widescreen off, or
at the native shape, the calls return the original value. docs/WIDE-SCENE.md describes the file.
"""
import json
import re
import struct

SCHEMA = 'pspllr.wide-scene.v1'
NATIVE = 480 / 272
ANCHORS = dict(left='Left', center='Center', right='Right', stretch='Stretch', native='Native')
WHOLE_TEXTURE = (-4096, -4096, 4096, 4096)
NOTHING = (4096, 4096, -4096, -4096)  # An area every draw covers.
SIZES = {2 ** n: n for n in range(10)}


def _row(value, keys, optional=()):
    if type(value) is not dict or not set(keys) <= set(value) <= set(keys) | set(optional):
        raise ValueError('Invalid wide scene entry')
    return value


def _integer(value, low, high):
    if type(value) is not int or not low <= value <= high:
        raise ValueError('Invalid wide scene number')
    return value


def _pc(value):
    if type(value) is not str or not re.fullmatch('0x[0-9a-f]{8}', value) or int(value, 16) % 4 or \
            not 0x08800000 <= int(value, 16) < 0x0a000000:
        raise ValueError('Invalid wide scene address')
    return int(value, 16)


def _area(value, low, high):
    if type(value) is not list or len(value) != 4:
        raise ValueError('Invalid wide scene area')
    left, top, right, bottom = (_integer(n, low, high) for n in value)
    if left >= right or top >= bottom:
        raise ValueError('Empty wide scene area')
    return left, top, right, bottom


def _texture(value):
    """The PSP's own size code, log2 of height and width in the high and low byte; -1 is untextured."""
    if value == 'none':
        return -1
    size = re.fullmatch(r'(\d+)x(\d+)', value) if type(value) is str else None
    if not size or any(int(n) not in SIZES for n in size.groups()):
        raise ValueError('Invalid wide scene texture size')
    width, height = map(int, size.groups())
    return SIZES[height] << 8 | SIZES[width]


def validate(value):
    """The checked rows of a wide scene file: aspect, screen_matrix and flat 2D rules in file order."""
    _row(value, ('schema', 'aspect'), ('screen_matrix', 'rules'))
    if value['schema'] != SCHEMA:
        raise ValueError('Unsupported wide scene schema')
    lists = {key: value.get(key, []) for key in ('aspect', 'screen_matrix', 'rules')}
    if any(type(rows) is not list or len(rows) > 64 for rows in lists.values()) or not lists['aspect']:
        raise ValueError('Invalid wide scene list')
    aspect = [(_pc(_row(row, ('pc', 'register'))['pc']), _integer(row['register'], 1, 31)) for row in lists['aspect']]
    matrix = [(_pc(_row(row, ('pc', 'register', 'offset'))['pc']), _integer(row['register'], 1, 31),
               _integer(row['offset'], 0, 0x7ffc)) for row in lists['screen_matrix']]
    if any(offset % 4 for _, _, offset in matrix):
        raise ValueError('Invalid wide scene matrix offset')
    pcs = [row[0] for row in aspect + matrix]
    if len(set(pcs)) != len(pcs):
        raise ValueError('Duplicate wide scene address')
    rules = []
    for row in lists['rules']:
        _row(row, ('anchor', 'box'), ('textures', 'uv', 'whole_pixels', 'covers', 'note'))
        if type(row['anchor']) is not str or row['anchor'] not in ANCHORS or type(row.get('note', '')) is not str:
            raise ValueError('Invalid wide scene rule')
        box, uv = _area(row['box'], -512, 1024), _area(row.get('uv', list(WHOLE_TEXTURE)), -4096, 4096)
        whole = row.get('whole_pixels', False)
        if type(whole) is not bool:
            raise ValueError('Invalid wide scene rule')
        covers = _area(row['covers'], -512, 1024) if 'covers' in row else NOTHING
        if covers != NOTHING and (covers[0] < box[0] or covers[1] < box[1] or covers[2] > box[2] or covers[3] > box[3]):
            raise ValueError('Wide scene rule covers more than its box')
        textures = row.get('textures', ['any'])
        if type(textures) is not list or not 0 < len(textures) <= 16:
            raise ValueError('Invalid wide scene textures')
        for texture in textures:
            rules.append((box, -2 if texture == 'any' else _texture(texture), uv, whole, row['anchor'], covers))
    return dict(aspect=aspect, screen_matrix=matrix, rules=rules)


def load(title):
    """The wide scene of a game.toml, or None; it needs the player's switch, widescreen_feature."""
    import tomllib
    from pathlib import Path
    from pspllr_title import source_file
    path = Path(title)
    launcher = tomllib.loads(path.read_text(encoding='utf-8'))['launcher']
    if 'wide_scene' not in launcher:
        return None
    if not launcher.get('widescreen_feature'):
        raise ValueError('wide_scene needs widescreen_feature')
    return validate(json.loads(source_file(path.parent, launcher['wide_scene'], 65536)))


def rules_header(scene):
    """Core/PspllrWideRules.h with a title's rules; the few units that place 2D include it, no compiled shard does."""
    from pathlib import Path
    plain = (Path(__file__).parent / 'runtime/Core/PspllrWideRules.h').read_text(encoding='utf-8')
    head, marker, _ = plain.partition('namespace PspllrWideScene {\ninline constexpr bool Active')
    area = lambda values: '{%d, %d, %d, %d}' % values
    rows = ['{%s, %d, %s, %s, Anchor::%s%s},' % (area(box), texture, area(uv), str(whole).lower(), ANCHORS[anchor],
                                                ', ' + area(covers) if covers != NOTHING else '')
            for box, texture, uv, whole, anchor, covers in scene['rules']]
    if not marker:
        raise ValueError('Unexpected PspllrWideRules.h')
    return (head + 'namespace PspllrWideScene {\ninline constexpr bool Active = true;\ninline constexpr Rule Rules[] = {\n\t' +
            '\n\t'.join(rows + ['{{0, 0, 0, 0}, -2, {0, 0, 0, 0}, false, Anchor::Center}};']) +
            f'\ninline constexpr int RuleCount = {len(rows)};\n}}\n').encode()


def _block(text, pc):
    label = f' L_{pc:x}: {{\n'
    if text.count(label) != 1:
        raise ValueError(f'Missing or duplicate wide scene instruction {pc:08x}')
    start = text.index(label)
    end = text.find('\n L_', start + len(label))
    return start, len(text) if end < 0 else end


def _effect(text, pc, register, pattern):
    """The one register effect of an instruction, and the operand it carries."""
    start, end = _block(text, pc)
    found = re.findall(r'^' + (pattern % (register, register) if pattern.count('%d') == 2 else pattern % register) + '$',
                       text[start:end], re.M)
    if len(found) != 1:
        raise ValueError(f'Unexpected wide scene instruction {pc:08x}')
    return int(found[0], 16)


def _after(text, pc, call):
    """Add call behind an instruction's effect, before the program counter moves on."""
    start, end = _block(text, pc)
    block = text[start:end]
    step = '\nmips->pc+=4;\n'
    if block.count(step) != 1 or 'scalarWords' in block:
        raise ValueError(f'Wide scene instruction {pc:08x} is no plain single instruction')
    return text[:start] + block.replace(step, '\n' + call + step, 1) + text[end:]


def _fused(text):
    """Addresses that a fused stretch runs from its own copy, past any call added behind an instruction."""
    jobs = re.findall(r'ScalarJobReady\(mips,block,checks,(\d+)u,scalarWords,(\d+)u', text)
    # Block jobs are planned around these calls, so they must not be there yet.
    jobs += [(entry, count) for count, entry in re.findall(r'SameCode<(\d+)>\(mips,(\d+)u,jobWords\)', text)]
    return {int(entry) + 4 * n for entry, count in jobs for n in range(int(count))}


def apply(generated, scene):
    """Insert the calls into the generated unit. They are declared where they stand, so only the
    shards that hold a named instruction change."""
    if not scene:
        return generated
    text = generated.decode('utf-8')
    fused = _fused(text)
    for pc in [pc - 4 for pc, _ in scene['aspect']] + [row[0] for row in scene['aspect'] + scene['screen_matrix']]:
        if pc in fused:
            raise ValueError(f'Wide scene instruction {pc:08x} is inside a fused stretch')
    for pc, register in scene['aspect']:
        # The instruction must complete the native shape: this is the check, no game word is stored in the title.
        high = _effect(text, pc - 4, register, r'mips->r\[%d\] = 0x([0-9A-F]+)u;')
        low = _effect(text, pc, register, r'mips->r\[%d\] = mips->r\[%d\] \| 0x([0-9A-F]+)u;')
        value = struct.unpack('<f', struct.pack('<I', high | low))[0]
        if not abs(value - NATIVE) < 1e-5:
            raise ValueError(f'Wide scene instruction {pc:08x} does not load the native shape')
        text = _after(text, pc, f'{{ extern u32 WideAspect(u32); mips->r[{register}]=WideAspect(mips->r[{register}]); }}')
    for pc, register, offset in scene['screen_matrix']:
        text = _after(text, pc, f'{{ extern void WideScreenMatrix(u32); WideScreenMatrix(mips->r[{register}]+{offset}u); }}')
    return text.encode('utf-8')
