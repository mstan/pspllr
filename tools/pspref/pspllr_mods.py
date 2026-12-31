# SPDX-License-Identifier: GPL-3.0-only
"""Finite PSPLLR catalog/activation adapter; title behavior stays in game hooks.

Uses the shared launcher catalog pattern (stable feature IDs, typed options,
default-off activation and resolved configuration), not another mod SDK.
"""
import copy
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent
from pspllr_title import load as load_title, validate as validate_title, token

ASPECTS = ('adaptive', '16:9', '21:9', '32:9')
RETIRED_RESIZABLE = 'psp.presentation.resizable'


def catalog(target, descriptor=None, extra_features=()):
    descriptor=load_title(target=target) if descriptor is None else validate_title(descriptor)
    if descriptor['target']!=target:raise ValueError('Mod descriptor target mismatch')
    value = json.loads((ROOT/'mods/catalog.json').read_text(encoding='utf-8'))
    # What the title declares for the engine's own switches in a new profile. A saved choice always comes first.
    for feature in value['features']:
        chosen = descriptor['feature_defaults'].get(feature['id'])
        if chosen:
            feature['enabled_by_default'] = chosen['enabled']
            for option in feature['options']:
                option['default'] = chosen.get('options', {}).get(option['id'], option['default'])
    value['features'].extend(descriptor['mod_features'])
    value['features'].extend(copy.deepcopy(list(extra_features)))
    if len({f['id'] for f in value['features']})!=len(value['features']):raise ValueError('Duplicate mod feature identity')
    value['target'] = target
    value['features'] = [x for x in value['features']
                         if (x['id']!='psp.diagnostics.recording' or descriptor['diagnostic_recording'])
                         and (x['id']!='psp.presentation.frame-interpolation' or descriptor['frame_interpolation'])]
    return value


def migrate_selection(state):
    """Retire only the former resize switch; retain every other saved choice."""
    if type(state) is not dict:
        raise ValueError('invalid mod selection')
    value = copy.deepcopy(state)
    if RETIRED_RESIZABLE in value:
        old = value.pop(RETIRED_RESIZABLE)
        if (type(old) is not dict or set(old)-{'enabled', 'options'} or
                type(old.get('enabled', False)) is not bool or
                type(old.get('options', {})) is not dict or old.get('options', {})):
            raise ValueError('invalid retired resize selection')
    return value


RECORDING = 'psp.diagnostics.recording'


def recording_left_on(mods, marker):
    """Diagnostic recording was on by default once, and the menu saves every switch, touched or not. So "on" in a profile
    from before the marker is no choice: it goes off, once, and the menu says so. Recordings stay where they are."""
    if marker.exists() or type(mods.get(RECORDING)) is not dict or mods[RECORDING].get('enabled') is not True:return ''
    mods[RECORDING]['enabled'] = False
    return 'Diagnostic recording is off now: an older version had it on by default. It can be switched on again under Mods.'


def title_toggles(title):
    """Only optionless built-ins can drive boolean native title hooks."""
    return {f['id']: f['enabled_by_default'] for f in title['mod_features']
            if not f['options'] and f['id'] != title['widescreen_feature']}


def _active(target, title, state, extra_features):
    """Every available feature as {id:(enabled, options)}, with the player's saved choices checked."""
    available = {x['id']: x for x in catalog(target,title,extra_features)['features']}
    if state is None:
        state = {}
    state = migrate_selection(state)
    if set(state)-set(available):
        raise ValueError('unknown or unavailable mod selection')
    active = {}
    for identity, descriptor in available.items():
        item = state.get(identity, {})
        if type(item) is not dict or set(item)-{'enabled', 'options'}:
            raise ValueError('invalid mod selection object')
        enabled = item.get('enabled', descriptor['enabled_by_default'])
        if type(enabled) is not bool:
            raise ValueError('mod enabled must be boolean')
        options = copy.deepcopy(item.get('options', {}))
        definitions = {x['id']: x for x in descriptor['options']}
        if type(options) is not dict or set(options)-set(definitions):
            raise ValueError('unknown mod option')
        for name, option in definitions.items():
            value = options.get(name, option['default'])
            kind = int if option['type'] == 'integer' else str
            if type(value) is not kind or value not in [x['value'] for x in option['choices']]:
                raise ValueError('invalid typed mod option')
            options[name] = value
        active[identity] = (enabled, options)
    return active


def stick_camera(target, state=None, *, descriptor=None, extra_features=()):
    """The session's stick camera, or None for a title without one and for a player who has it off."""
    title = load_title(target=target) if descriptor is None else validate_title(descriptor)
    enabled, options = _active(target, title, state, extra_features).get(title['stick_camera_feature'], (False, {}))
    return dict(speed=options['speed'], invert_x=options['horizontal'] == 'inverted',
                invert_y=options['vertical'] == 'inverted') if enabled else None


def resolve_selection(target, state=None, *, input=None, descriptor=None, extra_features=()):
    """Resolve persisted {feature_id:{enabled,options}} without modifying it."""
    title=load_title(target=target) if descriptor is None else validate_title(descriptor)
    active = _active(target, title, state, extra_features)
    wide, wide_options = active.get(title['widescreen_feature'], (False, {'aspect':'adaptive'}))
    internal, internal_options = active['psp.rendering.internal-resolution']
    ssaa, ssaa_options = active.get('psp.rendering.supersampling', (False, {'scale':2}))
    if input is None:
        input = {}
    if type(input) is not dict or set(input)-{'source', 'gamepad_index', 'controller_guid', 'controller_path', 'controller_name'}:
        raise ValueError('invalid input selection')
    source, index = input.get('source', 'auto'), input.get('gamepad_index', 0)
    if type(source) is not str or source not in ('auto','keyboard','gamepad','none','sdl') or type(index) is not int or not 0 <= index <= 3:
        raise ValueError('invalid input source/index')
    guid, path, name = (input.get(key, '') for key in ('controller_guid', 'controller_path', 'controller_name'))
    for text, limit in ((guid, 32), (path, 1024), (name, 255)):
        if type(text) is not str or len(text.encode('utf-8')) > limit or any(ord(c) < 32 or ord(c) == 127 for c in text):
            raise ValueError('invalid SDL controller identity')
    if (guid or path or source == 'sdl') and (len(guid) != 32 or any(c not in '0123456789abcdef' for c in guid) or not path):
        raise ValueError('SDL controller requires exact GUID and device path')
    native_input = dict(source=source, gamepad_index=index)
    if source == 'sdl':
        native_input.update(controller_guid=guid, controller_path=path)
    result = dict(schema='pspllr.mod-selection.v1', target=target,
                resizable=True,
                internal_resolution=internal_options['scale'] if internal else 1,
                supersampling=ssaa_options['scale'] if ssaa else 1,
                widescreen=wide, aspect=wide_options['aspect'],
                input=native_input)
    if 'psp.diagnostics.recording' in active:
        result['diagnostic_recording'] = active['psp.diagnostics.recording'][0]
    smooth, smooth_options = active.get('psp.presentation.frame-interpolation', (False, {}))
    if smooth:
        result['frame_interpolation'] = smooth_options['rate']
    toggles = title_toggles(title)
    if toggles:
        result['title_toggles'] = {name: active[name][0] for name in toggles}
    return result


def apply(files, root, target='xmb', *, supersampling_supported=False, widescreen_supported=False,
          diagnostic_recording_supported=False):
    if (not token(target) or type(supersampling_supported) is not bool or
            type(widescreen_supported) is not bool or type(diagnostic_recording_supported) is not bool or
            (target == 'xmb' and (widescreen_supported or diagnostic_recording_supported))):
        raise ValueError('unsupported native mod profile')
    files = dict(files)
    # root is the donor runtime, while this module/assets travel together in
    # the frozen generator closure.
    template = (ROOT/'mods/PspllrMods.h').read_text(encoding='utf-8')
    files['Core/PspllrMods.h'] = template.replace('@TARGET@', target).replace(
        '@SSAA@', 'true' if supersampling_supported else 'false').replace(
        '@WIDESCREEN@', 'true' if widescreen_supported else 'false').replace(
        '@DIAGNOSTICS@', 'true' if diagnostic_recording_supported else 'false').replace(
        '@TITLE_TOGGLES@', '').encode('utf-8')
    return files


def apply_window_control(files, root):
    """Use the existing debugger for bounded owned-window resize qualification."""
    from xmb_build import git
    from xmb_native_leaf import replace_once
    result = dict(files)
    name = 'Core/Debugger/WebSocket/GameSubscriber.cpp'
    text = result[name].decode() if name in result else git(root, 'show', 'HEAD:' + name) + '\n'
    text = replace_once(text, '#include "Core/Config.h"',
                        '#include "Core/Config.h"\n#include "Core/PspllrMods.h"\n#include "headless/PspllrWindow.h"')
    handler = r'''
// Requests are consumed by the owned window thread through normal WM_SIZE.
// The reply reports the last consumed frame snapshot, not requested dimensions.
static void PspllrPresentation(DebuggerRequest &req) {
    const bool hasWidth = req.HasParam("width"), hasHeight = req.HasParam("height");
    if (hasWidth != hasHeight) { req.Fail("Supply both client width and height"); return; }
    bool queued = false;
    if (hasWidth) {
        uint32_t width = 0, height = 0;
        if (!req.ParamU32("width", &width) || !req.ParamU32("height", &height)) return;
        if (!width || !height || width > 16384 || height > 16384 ||
                !PspllrWindow::RequestResize((int)width, (int)height)) {
            req.Fail("Unavailable resize mod or unsupported client extent"); return;
        }
        queued = true;
    }
    const auto view = PspllrMods::FrameView();
    const auto applied = PspllrMods::GetAppliedScene();
    auto &json = req.Respond();
    json.writeBool("queued", queued);
    json.writeInt("width", view.width); json.writeInt("height", view.height);
    json.writeBool("valid", view.valid); json.writeFloat("aspect", view.aspect);
    json.writeFloat("appliedSceneAspect", applied.aspect);
    json.writeUint("copySequence", applied.sequence);
    json.writeBool("imageDirty", applied.imageDirty);
    json.writeBool("sceneAspectConsumed", applied.sceneAspectConsumed);
    json.writeFloat("sceneAspect", applied.sceneAspect);
    json.writeString("modIdentity", PspllrMods::Identity());
    json.writeInt("internalResolution", view.selection.internalResolution);
    json.writeInt("supersampling", view.selection.supersampling);
}
'''
    text = replace_once(text, 'namespace {', handler + '\nnamespace {')
    text = replace_once(text, '\tmap["game.speed.get"] = &WebSocketGameSpeedGet;',
                        '\tmap["pspllr.presentation"] = &PspllrPresentation;\n'
                        '\tmap["game.speed.get"] = &WebSocketGameSpeedGet;')
    result[name] = text.encode()
    return result
