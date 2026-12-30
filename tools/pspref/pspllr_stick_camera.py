# SPDX-License-Identifier: GPL-3.0-only
"""A second stick for a title's own camera, from title data: where its program turns the camera by hand.

A title names its data file with ``[launcher] stick_camera`` beside ``stick_camera_feature``. The generator
adds one call behind the named instruction; no guest word changes. docs/STICK-CAMERA.md describes the file.
"""
import json
import re

from pspllr_wide_scene import _after, _fused, _integer, _pc, _row

SCHEMA = 'pspllr.stick-camera.v1'


def _address(value, align):
    if type(value) is not str or not re.fullmatch('0x[0-9a-f]{8}', value) or int(value, 16) % align or \
            not 0x08800000 <= int(value, 16) < 0x0a000000:
        raise ValueError('Invalid stick camera address')
    return int(value, 16)


def _axis(value, extra=()):
    row = _row(value, ('field', 'step', 'reverse', 'direction', *extra))
    if row['direction'] not in (1, -1) or type(row['direction']) is not int or _integer(row['field'], 0, 0x7ffc) % 4:
        raise ValueError('Invalid stick camera axis')
    return row['field'], _address(row['step'], 4), _address(row['reverse'], 1), row['direction']


def validate(value):
    """The checked numbers of a stick camera file."""
    _row(value, ('schema', 'pc', 'register', 'moved', 'busy', 'turn', 'tilt'), ('note',))
    if value['schema'] != SCHEMA or type(value.get('note', '')) is not str:
        raise ValueError('Unsupported stick camera schema')
    register, moved = _integer(value['register'], 1, 31), _integer(value['moved'], 1, 31)
    if register == moved:
        raise ValueError('Invalid stick camera register')
    return dict(pc=_pc(value['pc']), register=register, moved=moved, busy=_integer(value['busy'], 0, 0x7fff),
                turn=_axis(value['turn']), tilt=_axis(value['tilt'], ('low', 'high')),
                low=_address(value['tilt']['low'], 4), high=_address(value['tilt']['high'], 4))


def load(title):
    """The stick camera of a game.toml, or None; it needs the player's switch, stick_camera_feature."""
    import tomllib
    from pathlib import Path
    from pspllr_title import source_file
    path = Path(title)
    launcher = tomllib.loads(path.read_text(encoding='utf-8'))['launcher']
    if ('stick_camera' in launcher) != bool(launcher.get('stick_camera_feature')):
        raise ValueError('stick_camera and stick_camera_feature belong together')
    if 'stick_camera' not in launcher:
        return None
    return validate(json.loads(source_file(path.parent, launcher['stick_camera'], 65536)))


def apply(generated, camera):
    """Insert the call into the generated unit; only the shard that holds the instruction changes."""
    if not camera:
        return generated
    text = generated.decode('utf-8')
    if camera['pc'] in _fused(text):
        raise ValueError(f"Stick camera instruction {camera['pc']:08x} is inside a fused stretch")
    axis = lambda row: '0x%xu,0x%08xu,0x%08xu,%d' % row
    values = f"0x{camera['busy']:x}u, {axis(camera['turn'])}, {axis(camera['tilt'])}, 0x{camera['low']:08x}u,0x{camera['high']:08x}u"
    return _after(text, camera['pc'], f"{{ extern bool StickCamera(u32,u32,u32,u32,u32,int,u32,u32,u32,int,u32,u32); "
                  f"if (StickCamera(mips->r[{camera['register']}], {values})) mips->r[{camera['moved']}]=1u; }}").encode('utf-8')
