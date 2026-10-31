# SPDX-License-Identifier: GPL-3.0-only
"""Executable inventory of bounded original references and fixed selections.

An original frontend sharing a native kernel/codec is not whole-hardware LLE.
This inventory adds no guest service, alternate kernel or live switching.
"""
import hashlib
import json

from pspllr_services import BACKENDS
from xmb_native_leaf import replace_once

SCHEMA = 'pspllr.reference-boundaries.v1'
HEADER = 'Core/HLE/PspllrReferences.h'

# Immutable receipts, not mutable private paths or shipping firmware contents.
EVIDENCE = {'native-atrac-build': {'artifact': 'pspllr-headless-services-19-native/receipt.json',
                        'bytes': 24161,
                        'sha256': 'd78ef7ef41586d5cd4b5bbe7eafc26fffc0b84ed5d8a5b2824ed7352c3294a9e',
                        'executableSha256': '15b0e433a2c33b261a3c3f262b748b77d26fc55e46cf1616575e704f56f84004',
                        'overlaySha256': '3c2466dde35625844bac3980542470da9456e037aa06625d20b82d30fd16dbb5',
                        'donorRevision': '31e94fcf68e55d4794e436236dfcde10c817c0fb'},
 'original-atrac-build': {'artifact': 'pspllr-headless-services-18-original-library/receipt.json',
                          'bytes': 24551,
                          'sha256': 'fcd524665a687aea233d0bdd17d935814dfa79580ad2910d40027dcaaffbaeb5',
                          'executableSha256': 'acc12cf873e54969bc977eea91fba65f6471b37179d3a748a98ee0118a424df9',
                          'overlaySha256': 'b714d0304a19940797a422e48c3a2c6579d0365532500f578e7fe22d884eb000',
                          'donorRevision': '31e94fcf68e55d4794e436236dfcde10c817c0fb'},
 'native-atrac-original-movie-prefix': {'artifact': 'route-services-19-native/receipt.json',
                                        'bytes': 9486484,
                                        'sha256': 'e7cfe90bb0148a7af735a83fc193b54f69823be7c32720f2f595ac27bb510cbe'},
 'original-atrac-prefix': {'artifact': 'route-services-18-original-library/receipt.json',
                           'bytes': 9626687,
                           'sha256': '0a43f33a78c2ec36c4af8434f3d5c6a21ea4160229cd4856afdbc45fb8b553f1'},
 'movie-failure': {'repositoryEvidence': 'docs/reference-results/PSPLLR-MOVIE-GROUP-VIABILITY-20261028.json',
                   'bytes': 14104,
                   'sha256': 'f3f3534fdd34b74c28fe13955aa5bc36114936d0547ae1c74b6bbfa099b4610a'},
 'sas-admission': {'repositoryEvidence': 'docs/reference-results/PSPLLR-SAS-COUNTERPART-VIABILITY-20261028.json',
                   'bytes': 8419,
                   'sha256': '218b2e0d9d326ffee1d510fbd367c9b9a149a974900ce3265cf91f0f30cbfb04'},
 'meaning': 'Retained bounded references; not current-host gameplay, whole-game LLE, independent native '
            'codec agreement or performance qualification',
 'isoSha256': 'da9d4b1a4af58a8e7b4fab325dcc95c44df7e2124f9b1edbf4284491bc69db27',
 'compilerSources': [{'relative': 'recomp/allegrex.py',
                      'sha256': '4745782c7ceaebd2610bc3960161042e6091923f80ff4d4e79a6486e2032b7f3'},
                     {'relative': 'recomp/emitc.py',
                      'sha256': 'ead24beda7c6a95a992e99de078288f36e6945aaf25b43b00a3ce2c808a09445'},
                     {'relative': 'LICENSE',
                      'sha256': 'e57f1c320b8cf8798a7d2ff83a6f9e06a33a03585f6e065fea97f1d86db84052'}]}


def inventory(backend, movie_backend=None):
    if backend not in BACKENDS:
        raise ValueError('Reference inventory requires an implemented ATRAC selection')
    catalog = dict(schema=SCHEMA, domain='adopted-single-domain-v1',
        wholeGameLleAvailable=False, finalComparison='required-deferred',
        evidenceScope='MMX ULUS10068 v1.01 bounded prefixes; not current-image qualification',
        evidence=EVIDENCE,
        boundaries={
            'atrac-streaming': dict(selected=backend, selectable=['native', 'original-library'],
                originalCounterpart='runnable-bounded-frontend',
                originalScope='ATRAC firmware frontend; not kernel or codec',
                sharedNative=['memory', 'kernel', 'UIDs', 'scheduler', 'sceAudiocodec'],
                originalInput=dict(bytes=17458,
                    sha256='f973a6596291c8030211971824bceae304ca583200714d720bac3c689d9df8cb'),
                originalAssetAdmission='exact-owned-library-required-before-lifecycle',
                comparison='required-deferred'),
            'movie': dict(selected='inherited-module-policy', selectable=[],
                enforcedSelection=False, evidenceSelection='original-MPEG-PSMF-on-MMX-prefix',
                originalCounterpart='MPEG-PSMF-prefix-runnable',
                originalScope='MPEG and PSMF frontend; PSMFPlayer absent and unreached',
                nativeViability='failed-24-video-decodes-black-output',
                sharedNative=['memory', 'kernel', 'UIDs', 'scheduler',
                              'sceVideocodec', 'sceMpegbase', 'sceAudiocodec'],
                coherentSelection='unimplemented', comparison='required-deferred'),
            'sas-synthesis': dict(selected='native', selectable=['native'],
                originalCounterpart='unavailable-ME-closure',
                missingOriginal=['sceMeCore_driver::3D5F109C',
                                 'sceMeMemory_driver::C86500E3',
                                 'sceMeMemory_driver::5AD660FA'],
                comparison='required-deferred')})
    if movie_backend is not None:
        if movie_backend not in BACKENDS:
            raise ValueError('Reference inventory requires an implemented movie selection')
        catalog['finalComparison'] = 'required-open'
        catalog['boundaries']['movie'].update(
            selected=movie_backend, selectable=list(BACKENDS), enforcedSelection=True,
            nativeViability='bounded-movie-menu-highway-and-active-state-passed',
            coherentSelection='build-selected-fixed', comparison='required-open',
            originalAssetAdmission='original-modules-from-owned-image-or-firmware; missing imports fail',
            stateScope='native component active-movie load and continuation; original counterpart states, flush/rewind/rollback unqualified')
        catalog['evidence'] = dict(EVIDENCE, **{
            'native-movie-active-state': dict(
                artifact='owned-mmx-movie-r3-20261030/source19-active-state/active-state-route-01/receipt.json',
                executableSha256='0f99bf75523b93a4eae3398ca372abdbd276f9326f246c45997e4514d72a9f7f',
                scope='Reviewed bounded component evidence, not this newly built selection, A/V quality or full LLE')})
    return catalog


def selection(backend, movie_backend=None):
    catalog = json.dumps(inventory(backend, movie_backend), sort_keys=True, separators=(',', ':'))
    return dict(schema=SCHEMA, sha256=hashlib.sha256(catalog.encode()).hexdigest())


REQUESTS = r'''
static bool ReferenceSelections(const JsonValue &root) {
    for (auto node : root) {
        if (std::strcmp(node->key, "reference_selections")) continue;
        if (node->value.getTag() != JSON_OBJECT) return false;
        std::set<std::string> seen;
        for (auto request : node->value) {
            if (request->value.getTag() != JSON_STRING ||
                !seen.insert(request->key).second ||
                !PspllrReferences::Admit(request->key, request->value.toString())) return false;
        }
    }
    return true;
}
'''


def apply(files, backend, movie_backend=None):
    catalog = json.dumps(inventory(backend, movie_backend), sort_keys=True, separators=(',', ':'))
    digest = hashlib.sha256(catalog.encode()).hexdigest()
    files = dict(files)
    files[HEADER] = ('''// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstring>
namespace PspllrReferences {
inline bool Admit(const char *group, const char *backend) {
    if (!std::strcmp(group, "atrac-streaming")) return !std::strcmp(backend, "@@ATRAC@@");
    if (!std::strcmp(group, "sas-synthesis")) return !std::strcmp(backend, "native");
    // A working original movie prefix is not an implemented coherent selector.
    // Whole-game LLE and unknown groups are unavailable, never silent fallback.
    return false;
}
}
'''.replace('@@ATRAC@@', backend)).encode()
    if movie_backend is not None:
        text = files[HEADER].decode()
        text = replace_once(text, '    // A working original movie prefix',
            '    if (!std::strcmp(group, "movie")) return !std::strcmp(backend, "' + movie_backend + '");\n'
            '    // A working original movie prefix')
        text = text.replace('A working original movie prefix is not an implemented coherent selector.',
            'The movie frontend is fixed; the original selection still shares native lower layers.')
        files[HEADER] = text.encode()
    name = 'headless/Headless.cpp'
    text = files[name].decode()
    text = replace_once(text, '#include "ext/gason/gason.h"',
                        '#include "ext/gason/gason.h"\n#include "Core/HLE/PspllrReferences.h"')
    text = replace_once(text, 'static bool Parse(std::string input, Session &s) {',
                        REQUESTS+'\nstatic bool Parse(std::string input, Session &s) {')
    text = replace_once(text, '"graphics", "debugger_port", "atrac_backend",',
                        '"graphics", "debugger_port", "atrac_backend", "reference_selections",')
    text = replace_once(text, '    // Whole-game \'lle\' remains unavailable; this is one selected library group.',
                        '    if (!ReferenceSelections(root)) return false;\n'
                        '    // Whole-game \'lle\' remains unavailable; this is one selected library group.')
    # Both report and --describe contain ordinary C++ string literals. The
    # inventory has no printf format directives; escape it once as literal data.
    if '%' in catalog:
        raise ValueError('Inventory must not add printf directives')
    escaped = catalog.replace('\\', '\\\\').replace('"', '\\"')
    identity = '\\"hleOptOutAvailable\\":false,'
    if text.count(identity) != 2:
        raise ValueError('Owned entry inventory anchors changed')
    text = text.replace(identity, identity+'\\"referenceInventory\\":'+escaped+','
                        '\\"referenceInventorySha256\\":\\"'+digest+'\\",')
    files[name] = text.encode()
    return files


def validate_report(report, exit_code, runtime):
    from pspllr_services import validate_report as service_report
    plain = dict(report)
    catalog = plain.pop('referenceInventory', None)
    selected = runtime.get('reference_inventory')
    if (not isinstance(catalog, dict) or catalog.get('schema') != SCHEMA or
            not isinstance(selected, dict) or set(selected) != {'schema', 'sha256'} or
            selected['schema'] != SCHEMA):
        raise ValueError('PSPLLR reference inventory has no frozen build identity')
    digest = hashlib.sha256(json.dumps(catalog, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    # The verified build receipt binds this digest and the retained generator.
    # Do not compare an old build with today's mutable inventory contents.
    if (digest != selected['sha256'] or plain.pop('referenceInventorySha256', None) != digest):
        raise ValueError('PSPLLR reference inventory differs from the selected build')
    service_report(plain, exit_code, runtime)
    return report
