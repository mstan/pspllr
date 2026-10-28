#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare bounded through-triangle packets using existing GE implementations.

Reference execution, native build and muted GPU execution are separate commands.
The native executable retains the authenticated packet main/core, not a game
entry. No renderer algorithm or expected pixel coverage is implemented here.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
TASK = Path(r"G:\Temp\Codex\psprecomp\ge-triangles-20261023")
BASE = Path(r"G:\Temp\Codex\psprecomp\gpu-sprite-public\public-exact-root-02\receipt.json")
BASE_SHA256 = "ad16a63b8c4df48feb3ff9d21818e607b63b12e5c0834eb81cacb44a38348067"
TEMPLATE_SHA256 = "dd141d3e90699a05bc98a9bada42eba3ea6abfef4b2fff4f6702c50c6e78ab04"
BUILD_SCHEMA = "psprecomp.gow.ge-triangle-build.v1"
REFERENCE_SCHEMA = "psprecomp.ge-triangle-reference.v1"
COVERAGE_SCHEMA = "psprecomp.ge-coverage-source-reference.v1"

def reference_root() -> Path:
    return module('triangle_reference_paths', HERE.parent/'pspref/ge/triangle_reference.py').REFERENCE_ROOT


def coverage_source() -> Path:
    return module('coverage_reference_paths', HERE.parent/'pspref/ge/coverage_reference.py').SOURCE


def vertices(points: list[tuple[float, float]]) -> list[int]:
    values = []
    for x, y in points:
        values += [0xFF0000FF, *struct.unpack('<III', struct.pack('<fff', x, y, 0.0))]
    return values


CASES = {
    'triangle-cw': vertices([(2, 2), (8, 2), (2, 8)]),
    'triangle-ccw': vertices([(2, 2), (2, 8), (8, 2)]),
    'triangle-quarter': vertices([(2.25, 2.25), (8.25, 2.25), (2.25, 8.25)]),
    'triangle-skew': vertices([(3, 2), (10, 4), (4, 11)]),
}


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def pin(path: Path) -> dict:
    path = path.resolve(strict=True)
    return {'path': str(path), 'sha256': digest(path)}


def write(path: Path, data: object) -> None:
    path.write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8', newline='\n')


def load(path: Path) -> dict:
    return json.loads(path.read_bytes())


def module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def tools():
    if str(HERE) not in sys.path:
        sys.path.insert(0, str(HERE))
    import gpu_contract as gc
    import gpu_source_span as spans
    import run_gpu_contract as runner
    return gc, spans, runner


def fresh(path: Path) -> Path:
    path = path.resolve()
    path.relative_to(TASK.resolve())
    if path == TASK.resolve() or path.drive.upper() != 'G:':
        raise ValueError('Use a fresh child of the G: triangle task directory')
    path.mkdir(parents=True, exist_ok=False)
    return path


def process(command: list[str], cwd: Path, env: dict, label: str, timeout: int = 45):
    result = subprocess.run(command, cwd=cwd, env=env, capture_output=True,
                            timeout=timeout, creationflags=subprocess.CREATE_NO_WINDOW)
    (cwd / (label + '.stdout')).write_bytes(result.stdout)
    (cwd / (label + '.stderr')).write_bytes(result.stderr)
    return result


def reference(output: Path) -> dict:
    gc, _, _ = tools()
    helper = module('triangle_reference_runner', HERE.parent / 'pspref/ge/run_reference.py')
    derive = module('triangle_reference_derivation', HERE.parent / 'pspref/ge/triangle_reference.py')
    root, source, jar, manifest = helper.resolve_reference_root(reference_root())
    template = HERE.parent / 'pspref/ge/GeContractFixture.java'
    if digest(template) != TEMPLATE_SHA256:
        raise ValueError('Frozen software GE template changed')
    generated = derive.derive(template, output, CASES)
    classes = output / 'classes'
    classes.mkdir()
    env = helper.redirected_environment(output)
    java = Path(manifest['java'])
    classpath = os.pathsep.join([str(jar), str(source/'lib/*'), str(source/'lib/lwjgl-3.2.3/*')])
    command = [str(java.with_name('javac.exe')), '-encoding', 'UTF-8', '-classpath', classpath,
               '-d', str(classes), str(generated)]
    compiled = process(command, output, env, 'compile')
    if compiled.returncode:
        raise RuntimeError('Reference adapter compilation failed; see compile.stderr')
    log4j, logging = output/'log4j.properties', output/'logging.properties'
    log4j.write_text('log4j.rootLogger=OFF\n', encoding='ascii', newline='\n')
    logging.write_text('.level=SEVERE\n', encoding='ascii', newline='\n')
    rows = []
    for name, words in CASES.items():
        task = output/name
        task.mkdir()
        env = helper.redirected_environment(task)
        (task/'Settings.properties').write_text('emu.profiler=false\n', encoding='ascii', newline='\n')
        raw = task/'pixels.bin'
        command = [str(java), '-Djava.awt.headless=true', f'-Djava.io.tmpdir={task/"tmp"}',
                   f'-Duser.home={task/"home"}', f'-Djava.util.prefs.userRoot={task/"prefs"}',
                   f'-Dlog4j.configuration=file:{log4j}', f'-Djava.util.logging.config.file={logging}',
                   '-classpath', str(classes)+os.pathsep+classpath,
                   'GeTriangleContractFixture', name, str(raw)]
        result = process(command, task, env, 'reference')
        if result.returncode:
            raise RuntimeError(f'Reference {name} failed; see {task}/reference.stderr')
        observation = json.loads(result.stdout)
        write(task/'observation.json', observation)
        if (observation.get('passed') is not True or observation.get('case') != name or
                observation.get('vertex_contents_preserved') is not True or
                observation.get('framebuffer_guards_preserved') is not True or
                observation.get('triangle_vertices') != [f'0x{x:08X}' for x in words] or
                raw.stat().st_size != 4096 or digest(raw) != observation.get('region_sha256')):
            raise ValueError(f'Incomplete reference input/output witnesses: {name}')
        rows.append({'case': name, 'passed': True, 'stdout_json': observation,
                     'observation': pin(task/'observation.json'), 'raw': pin(raw),
                     'command': command, 'exit_code': result.returncode})
    return {'schema': REFERENCE_SCHEMA, 'status': 'passed', 'cases': rows, 'case_vectors': CASES,
            'fixture': pin(generated), 'template': pin(template), 'derivation': pin(Path(derive.__file__)),
            'reference_root': str(root), 'jar': pin(jar), 'reference_runner': pin(Path(helper.__file__)),
            'runner': pin(Path(__file__)), 'compile_command': compiled.args,
            'gpu_or_game_execution': False, 'callbacks_suppressed': True,
            'clock_and_callback_delivery_qualified': False}


def build(output: Path, origin: str, backend: str = 'gpu') -> dict:
    gc, spans, _ = tools()
    if digest(BASE) != BASE_SHA256:
        raise ValueError('Known bounded packet base changed')
    base, source, build_dir, _, _ = spans.validate_base(BASE, gc, HERE)
    derive = module('triangle_native_derivation', HERE/'ge_triangle_native.py')
    original = Path(base['compiled_objects']['ge_contract_through_rect']['source'])
    derived = derive.derive(original, output/'ge_triangle_contract.c', CASES)
    if backend == 'soft':
        derived = derive.derive_software(derived,output/'ge_triangle_software_contract.c')
    helper = gc.import_build_tools()
    env = gc.make_environment(output/'toolchain')
    env['VCPKG_ROOT'] = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg'
    env, cl, linker = helper.vs_environment(output/'toolchain', env)
    compiled = gc.compile_object(helper, Path(base['toolchain']['compile_tlog']['path']),
                                 source/'runtime/rt_core.c', derived, output,
                                 'ge_triangle_contract', cl, env, build_dir)
    old = Path(base['compiled_objects']['ge_contract_through_rect']['object']).resolve(strict=True)
    obj = Path(compiled['object']).resolve(strict=True)
    replacements = {spans.norm(old): obj}
    renderer = None
    vertex_header = None
    if origin == 'center8':
        header = base['through_rect_selection']['derived_sources']['vertex_header']
        if digest(Path(header['path'])) != header['sha256']:
            raise ValueError('Frozen expanded vertex header changed')
        header_path = output/'rt_gpu.h'
        header_path.write_bytes(Path(header['path']).read_bytes())
        vertex_header = pin(header_path)
        item = base['private_derived_sources']['gesoft']
        original_renderer = Path(item['path'])
        if digest(original_renderer) != item['sha256']:
            raise ValueError('Frozen rectangle renderer source changed')
        text = original_renderer.read_text()
        anchor = ('    for (int i = 0; i < 3; i++) gpu_vertex(&g_gv[g_ngv++], v[i], '
                  'R.through ? 1.0f : v[i]->cw, 1);')
        replacement = ('    int sample_off = R.through && !R.tex && !R.clear && rt_gpu_scale() == 1 &&\n'
                       '                     rt_gpu_aspect_squeeze() == 1.0f ? 0 : 1;\n'
                       '    for (int i = 0; i < 3; i++) gpu_vertex(&g_gv[g_ngv++], v[i], '
                       'R.through ? 1.0f : v[i]->cw, sample_off);')
        if text.count(anchor) != 1:
            raise ValueError('Lost the unique triangle emission sample-origin anchor')
        start=text.index('static void raster_tri(')
        end=text.index('\nstatic ',start+1)
        old_tri=text[start:end]
        new_tri=old_tri
        point='    int px0 = imax((int)ceil_div(minx - 7, 16)'
        if new_tri.count(point)!=1:
            raise ValueError('Lost the unique software triangle bounds anchor')
        new_tri=new_tri.replace(point,
            '    int sample_center = R.through && !R.tex && !R.clear ? 8 : 7;\n'+point,1)
        for coordinate in ['minx','maxx','miny','maxy']:
            key=coordinate+' - 7, 16)'
            if new_tri.count(key)!=1:
                raise ValueError('Ambiguous software triangle sample bound')
            new_tri=new_tri.replace(key,coordinate+' - sample_center, 16)',1)
        key='int64_t sy = (int64_t)y * 16 + 7, sx0 = (int64_t)px0 * 16 + 7;'
        if new_tri.count(key)!=1:
            raise ValueError('Lost the unique software triangle sample position')
        new_tri=new_tri.replace(key,
            'int64_t sy = (int64_t)y * 16 + sample_center, sx0 = (int64_t)px0 * 16 + sample_center;',1)
        text=text[:start]+new_tri+text[end:]
        path = output/'rt_gesoft_triangle_center8.c'
        path.write_text(text.replace(anchor,replacement,1),encoding='utf-8',newline='\n')
        renderer = gc.compile_object(helper,Path(base['toolchain']['compile_tlog']['path']),
                                     source/'runtime/rt_gesoft.c',path,output,
                                     'rt_gesoft_triangle_center8',cl,env,build_dir)
        old_renderer = Path(base['compiled_objects']['rt_gesoft_through_rect']['object'])
        replacements[spans.norm(old_renderer)] = Path(renderer['object']).resolve(strict=True)
    lines = Path(base['build']['response']).read_text().splitlines()
    for old_path, new_path in replacements.items():
        indices = [i for i, line in enumerate(lines) if i and
                   spans.norm(build_dir/line.strip().strip('"')) == old_path]
        if len(indices) != 1:
            raise ValueError('Expected exactly one selected replacement in the bounded link')
        lines[indices[0]] = '"'+str(new_path)+'"'
    for option, extension in [('OUT','exe'),('PDB','pdb'),('IMPLIB','lib')]:
        value = f'/{option}:"{output/("ge-triangle-contract."+extension)}"'
        lines[0], count = re.subn(rf'(?i)/{option}:"[^"\n]+"',lambda _:value,lines[0],count=1)
        if count != 1:
            raise ValueError(f'Missing frozen linker output option {option}')
    rsp = output/'link.rsp'
    rsp.write_text('\n'.join(lines)+'\n', encoding='utf-8', newline='\n')
    linked = copy.deepcopy(base['build']['linked_inputs'])
    for old_path,new_path in replacements.items():
        selected = [item for item in linked if spans.norm(Path(item['path'])) == old_path]
        if len(selected) != 1:
            raise ValueError('Selected old input is not uniquely recorded')
        selected[0].update(pin(new_path))
    actual = spans.parse_response_inputs(rsp.read_text(),build_dir)
    if {spans.norm(p) for p in actual} != {spans.norm(Path(x['path'])) for x in linked}:
        raise ValueError('Triangle link response differs from recorded bounded closure')
    log = gc.run_logged([str(linker),'/MACHINE:X64','@'+str(rsp)],cwd=build_dir,
                        env=env,output=output,label='link-triangles')
    return {'schema': BUILD_SCHEMA, 'status': 'built-unexecuted', 'case_vectors': CASES,
            'base': pin(BASE), 'runtime_image': base['runtime_image'], 'source': pin(derived),
            'derivation': pin(Path(derive.__file__)), 'runner': pin(Path(__file__)),
            'compiled': compiled, 'renderer_compiled': renderer, 'origin':origin,'backend':backend,
            'vertex_header':vertex_header,
            'replaced': pin(old), 'linked_inputs': linked,
            'response': pin(rsp), 'executable': pin(output/'ge-triangle-contract.exe'),
            'link': log, 'unchanged_direct_inputs': 134-len(replacements), 'game_or_gpu_executed': False}


def validate_pair(build_path: Path, reference_path: Path):
    gc, spans, runner = tools()
    b, r = load(build_path), load(reference_path)
    if (b.get('schema') != BUILD_SCHEMA or b.get('status') != 'built-unexecuted' or
            b.get('backend') not in {'soft','gpu'} or
            r.get('schema') != REFERENCE_SCHEMA or r.get('status') != 'passed' or
            b.get('case_vectors') != CASES or r.get('case_vectors') != CASES):
        raise ValueError('Expected matching bounded triangle build/reference receipts')
    if (b['compiled']['source'] != b['source']['path'] or
            b['compiled']['source_sha256'] != b['source']['sha256'] or
            digest(Path(b['compiled']['object'])) != b['compiled']['object_sha256']):
        raise ValueError('Triangle compiled adapter differs from its selected source/object')
    if b['base'] != pin(BASE) or digest(BASE) != BASE_SHA256:
        raise ValueError('Triangle build does not retain the known bounded packet base')
    base, _, build_dir, _, _ = spans.validate_base(BASE, gc, HERE)
    for item in [b['source'],b['response'],b['executable'],
                 r['fixture'],r['template'],r['jar'],*b['linked_inputs']]:
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Frozen triangle artifact changed: '+item['path'])
    old = {spans.norm(Path(x['path'])):(x['sha256'],x['role']) for x in base['build']['linked_inputs']}
    new = {spans.norm(Path(x['path'])):(x['sha256'],x['role']) for x in b['linked_inputs']}
    replacements = {
        spans.norm(Path(base['compiled_objects']['ge_contract_through_rect']['object'])):
        spans.norm(Path(b['compiled']['object']))}
    origin = b.get('origin','baseline')
    if origin == 'center8':
        renderer=b.get('renderer_compiled')
        if not isinstance(renderer,dict):
            raise ValueError('Missing selected center-8 renderer object')
        for path_key,hash_key in [('source','source_sha256'),('object','object_sha256')]:
            if digest(Path(renderer[path_key]))!=renderer[hash_key]:
                raise ValueError('Selected renderer artifact changed')
        header=b.get('vertex_header')
        expected_header=base['through_rect_selection']['derived_sources']['vertex_header']
        if not isinstance(header,dict) or header['sha256']!=expected_header['sha256'] or digest(Path(header['path']))!=header['sha256']:
            raise ValueError('Triangle renderer has a different vertex ABI header')
        replacements[spans.norm(Path(base['compiled_objects']['rt_gesoft_through_rect']['object']))] = \
            spans.norm(Path(b['renderer_compiled']['object']))
    elif origin != 'baseline':
        raise ValueError('Unknown build-selected triangle sample origin')
    if (len(old)!=134 or len(new)!=134 or len(b['linked_inputs'])!=134 or
            not set(replacements).issubset(old) or
            set(new)!=(set(old)-set(replacements))|set(replacements.values()) or
            any(old[p]!=new[p] for p in set(old)-set(replacements))):
        raise ValueError('Triangle build changed an unexpected bounded link input')
    if b['runtime_image'] != base['runtime_image']:
        raise ValueError('Triangle runtime image changed')
    actual = spans.parse_response_inputs(Path(b['response']['path']).read_text(),build_dir)
    if {spans.norm(p) for p in actual} != set(new):
        raise ValueError('Triangle response does not match the exact recorded closure')
    if len(r['cases'])!=len(CASES) or {x['case'] for x in r['cases']}!=set(CASES):
        raise ValueError('Incomplete or duplicate triangle references')
    for row in r['cases']:
        for key in ['raw','observation']:
            if digest(Path(row[key]['path']))!=row[key]['sha256']:
                raise ValueError('Triangle reference capture changed')
        if load(Path(row['observation']['path']))!=row['stdout_json']:
            raise ValueError('Triangle reference summary differs from its observation')
    return b, r, gc, runner


def run(args, output: Path) -> dict:
    b, r, gc, runner = validate_pair(args.build_receipt,args.reference_receipt)
    output = fresh(output)
    refs = {row['case']:row for row in r['cases']}
    results = []
    for name, words in CASES.items():
        task = output/name;task.mkdir()
        env = gc.make_environment(task)
        env.update(SDL_AUDIODRIVER='dummy',SDL_AUDIO_DRIVER='dummy',RT_MUTE='1',RT_VOLUME='0')
        report, raw = task/'observation.json',task/'pixels.bin'
        command = [b['executable']['path'],'--gpu-ge-contract',b['runtime_image']['path'],
                   name,str(report),str(raw)]
        with subprocess.Popen(command,cwd=task,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                              creationflags=subprocess.CREATE_NO_WINDOW) as child:
            timed_out = False
            try: stdout,stderr = child.communicate(timeout=45)
            except subprocess.TimeoutExpired:
                timed_out = True;child.kill();stdout,stderr = child.communicate()
            cpu = runner.process_times(child)
        (task/'stdout').write_bytes(stdout);(task/'stderr').write_bytes(stderr)
        comparison = {'matched':False,'differences':[{'field':'missing_output'}]}
        if report.exists() and raw.exists():
            observation = load(report)
            comparison = (runner.ge_contract.compare_case(name,refs[name],observation,raw.read_bytes())
                          if b.get('backend')=='soft' else
                          runner.compare_packet(name,refs[name],observation,raw.read_bytes()))
            extra = {'triangle_vertices':[f'0x{x:08X}' for x in words],
                     'vertex_contents_preserved':True,'framebuffer_guards_preserved':True,
                     'analytic_rect_metadata_batches':0}
            for field,value in extra.items():
                if observation.get(field)!=value:
                    comparison['differences'].append({'field':field,'expected':value,'observed':observation.get(field)})
            if raw.read_bytes()!=Path(refs[name]['raw']['path']).read_bytes():
                comparison['differences'].append({'field':'actual_reference_raw_bytes'})
            comparison['matched'] = not comparison['differences']
        accepted = child.returncode==0 and not timed_out and comparison['matched'] is True
        results.append({'case':name,'accepted':accepted,'command':command,'exit_code':child.returncode,
                        'timed_out':timed_out,'process_cpu':cpu,'comparison':comparison,
                        'files':{p.name:pin(p) for p in task.iterdir() if p.is_file()}})
    return {'schema':'psprecomp.ge-triangle-comparison.v1','build':pin(args.build_receipt),
            'reference':pin(args.reference_receipt),'runner':pin(Path(__file__)),
            'results':results,'accepted':all(x['accepted'] for x in results),
            'game_or_hardware_used':False,'performance_or_callback_delivery_qualified':False}


def coverage_reference(output: Path) -> dict:
    gc, _, _ = tools()
    derive = module('triangle_coverage_derivation',HERE.parent/'pspref/ge/coverage_reference.py')
    recorded_source = coverage_source()
    source = derive.derive(recorded_source,output,CASES)
    helper = gc.import_build_tools()
    env = gc.make_environment(output/'toolchain')
    env['VCPKG_ROOT'] = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg'
    env, cl, _ = helper.vs_environment(output/'toolchain',env)
    exe = output/'coverage.exe'
    command = [str(cl),'/nologo','/std:c++17','/O2','/EHsc',
               '/Fe:'+str(exe),'/Fo:'+str(output/'coverage.obj'),str(source)]
    compiled = process(command,output,env,'compile-coverage')
    if compiled.returncode:
        raise RuntimeError('Coverage reference compilation failed; see compile-coverage.stderr')
    for mode, directory in [('--sample-center8','center8'),('--control-center7','center7-control')]:
        task = output/directory;task.mkdir()
        result = process([str(exe),mode,str(task)],task,env,'coverage')
        if result.returncode:
            raise RuntimeError('Coverage reference execution failed: '+directory)
    rows = []
    for name in CASES:
        exact,control = output/'center8'/(name+'.center8.bin'),output/'center7-control'/(name+'.center7-control.bin')
        a,b = exact.read_bytes(),control.read_bytes()
        if len(a)!=1024 or len(b)!=1024 or not set(a).issubset({0,1}) or not set(b).issubset({0,1}):
            raise ValueError('Malformed coverage reference mask')
        rows.append({'case':name,'center8':pin(exact),'center7_control':pin(control),
                     'covered_center8':sum(a),'covered_control':sum(b),
                     'control_differing_pixels':sum(x!=y for x,y in zip(a,b))})
    if not any(row['control_differing_pixels'] for row in rows):
        raise ValueError('Coverage phase control was not detected')
    license_path = recorded_source.parents[2]/'LICENSE.TXT'
    (output/'COPYING').write_bytes(license_path.read_bytes())
    return {'schema':COVERAGE_SCHEMA,'status':'passed','case_vectors':CASES,'cases':rows,
            'source':pin(recorded_source),'upstream_commit':derive.PINNED_UPSTREAM_COMMIT,
            'derivation':pin(Path(derive.__file__)),'generated_source':pin(source),
            'executable':pin(exe),'license':pin(output/'COPYING'),'compile_command':command,
            'scope':'original portable edge-start and top-left functions; bounded32x32 coverage only',
            'adapted':'portable vectors, exact fixed16 case inputs, winding normalization and enumerating caller',
            'not_qualified':['full rasterizer','interpolation','color/depth/texture','clipping','very tall triangles','callbacks','guest time'],
            'game_gpu_or_hardware_executed':False}


def coverage_compare(args, output: Path) -> dict:
    captured = load(args.gpu_run_receipt)
    b,r,_,runner = validate_pair(Path(captured['build']['path']),Path(captured['reference']['path']))
    ref = load(args.coverage_receipt)
    if (ref.get('schema')!=COVERAGE_SCHEMA or ref.get('status')!='passed' or
            ref.get('case_vectors')!=CASES or len(ref.get('cases',[]))!=4 or
            {row['case'] for row in ref['cases']}!=set(CASES)):
        raise ValueError('Expected complete bounded source-coverage reference')
    derive = module('validate_triangle_coverage',HERE.parent/'pspref/ge/coverage_reference.py')
    if ref['source']['sha256']!=derive.PINNED_UPSTREAM_SHA256:
        raise ValueError('Coverage reference differs from the pinned original source')
    for item in [ref['source'],ref['generated_source'],ref['executable']]:
        if digest(Path(item['path']))!=item['sha256']:
            raise ValueError('Coverage reference artifact changed')
    originals={row['case']:row for row in r['cases']}
    masks={row['case']:row for row in ref['cases']}
    if len(captured.get('results',[]))!=4 or {row['case'] for row in captured['results']}!=set(CASES):
        raise ValueError('Incomplete bounded GPU batch')
    rows=[]
    for row in captured['results']:
        name=row['case'];original=originals[name]
        for key in ['observation.json','pixels.bin']:
            if digest(Path(row['files'][key]['path']))!=row['files'][key]['sha256']:
                raise ValueError('Captured GPU artifact changed')
        observation=load(Path(row['files']['observation.json']['path']))
        raw=Path(row['files']['pixels.bin']['path']).read_bytes()
        comparison=(runner.ge_contract.compare_case(name,original,observation,raw)
                    if b.get('backend')=='soft' else
                    runner.compare_packet(name,original,observation,raw))
        # Preserve every non-coverage predicate. The legacy pixel results remain
        # recorded disagreements, not an alternate accepted coverage tolerance.
        noncoverage=[d for d in comparison['differences'] if d['field'] not in
                     {'framebuffer_region_sha256','changed_pixels','changed_samples'}]
        extra={'triangle_vertices':[f'0x{x:08X}' for x in CASES[name]],
               'vertex_contents_preserved':True,'framebuffer_guards_preserved':True,
               'analytic_rect_metadata_batches':0}
        for field,value in extra.items():
            if observation.get(field)!=value:
                noncoverage.append({'field':field,'expected':value,'observed':observation.get(field)})
        for field in ['center8','center7_control']:
            item=masks[name][field]
            if digest(Path(item['path']))!=item['sha256']:
                raise ValueError('Captured source mask changed')
        pixels=struct.unpack('<1024I',raw) if len(raw)==4096 else ()
        if len(pixels)!=1024 or not set(pixels).issubset({0xA5A5A5A5,0xA50000FF}):
            noncoverage.append({'field':'unexpected_uniform_fixture_pixel_values'})
        actual=bytes(int(x!=0xA5A5A5A5) for x in pixels)
        expected=Path(masks[name]['center8']['path']).read_bytes()
        control=Path(masks[name]['center7_control']['path']).read_bytes()
        if len(expected)!=1024 or not set(expected).issubset({0,1}):
            raise ValueError('Malformed source coverage mask')
        output_mask=output/(name+'.gpu-mask.bin');output_mask.write_bytes(actual)
        differences=[i for i,(a,c) in enumerate(zip(expected,actual)) if a!=c]
        accepted=(row['exit_code']==0 and row['timed_out'] is False and
                  not noncoverage and actual==expected)
        rows.append({'case':name,'accepted':accepted,'gpu_mask':pin(output_mask),
                     'expected_center8':masks[name]['center8'],'control_center7':masks[name]['center7_control'],
                     'differing_pixels':len(differences),'first_difference':differences[0] if differences else None,
                     'gpu_covered':sum(actual),'reference_covered':sum(expected),
                     'gpu_matches_center7_control':actual==control,'noncoverage_differences':noncoverage})
    return {'schema':'psprecomp.ge-coverage-comparison.v1','gpu_batch':pin(args.gpu_run_receipt),
            'reference':pin(args.coverage_receipt),'case_results':rows,
            'accepted':all(row['accepted'] for row in rows),
            'scope':'bounded through-triangle coverage; no full GE/color/interpolation/3D/game/performance qualification'}


def regress(args, output: Path) -> dict:
    """Run retained GPU sprite/transfer/RTT cases without changing receipt types."""
    b, _, gc, runner = validate_pair(args.build_receipt,args.reference_receipt)
    if b['backend'] != 'gpu':
        raise ValueError('Retained GPU regression requires the GPU packet implementation')
    base=load(BASE)
    reference=load(runner.require_file(base['reference_receipt']))
    references={row['case']:row for row in reference['cases']}
    if len(references)!=5 or set(references)!=set(gc.CORPUS):
        raise ValueError('Incomplete retained packet reference')
    rtt_reference=load(runner.require_file(base['rtt_selection']['software_reference_receipt']))
    results=[]
    for name in [*gc.CORPUS,'rtt-partial']:
        task=output/name;task.mkdir()
        env=gc.make_environment(task)
        env.update(SDL_AUDIODRIVER='dummy',SDL_AUDIO_DRIVER='dummy',RT_MUTE='1',RT_VOLUME='0')
        report,raw=task/'observation.json',task/'pixels.bin'
        command=([b['executable']['path'],'--gpu-rtt-contract',b['runtime_image']['path']]
                 if name=='rtt-partial' else
                 [b['executable']['path'],'--gpu-ge-contract',b['runtime_image']['path'],name])
        command += [str(report),str(raw)]
        result=process(command,task,env,'retained-packet')
        comparison={'matched':False,'differences':[{'field':'missing_output'}]}
        if report.exists() and raw.exists():
            observation=load(report)
            comparison=(runner.compare_rtt(rtt_reference,observation,raw.read_bytes())
                        if name=='rtt-partial' else
                        runner.compare_packet(name,references[name],observation,raw.read_bytes()))
        matched=result.returncode==0 and comparison['matched'] is True
        results.append({'case':name,'command':command,'exit_code':result.returncode,
                        'comparison':comparison,'matched':matched,
                        'eligible_for_contract':name!='transfer',
                        'files':{p.name:pin(p) for p in task.iterdir() if p.is_file()}})
    return {'schema':'psprecomp.ge-triangle-retained-regression.v1',
            'build':pin(args.build_receipt),'runner':pin(Path(__file__)),
            'reference':base['reference_receipt'],
            'rtt_reference':base['rtt_selection']['software_reference_receipt'],
            'results':results,'all_observations_match':all(row['matched'] for row in results),
            'accepted':all(row['matched'] for row in results if row['eligible_for_contract']),
            'illegal_stride2_transfer_diagnostic_only':True,
            'game_hardware_or_product_performance_qualified':False}


def main() -> int:
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest='command',required=True)
    for name in ['reference','build','run','coverage-reference','coverage-compare','regress']:
        p=sub.add_parser(name);p.add_argument('--output',required=True,type=Path)
        if name=='build':
            p.add_argument('--origin',choices=['baseline','center8'],default='baseline')
            p.add_argument('--backend',choices=['gpu','soft'],default='gpu')
        if name in {'run','regress'}:
            p.add_argument('--build-receipt',required=True,type=Path)
            p.add_argument('--reference-receipt',required=True,type=Path)
        if name=='coverage-compare':
            p.add_argument('--gpu-run-receipt',required=True,type=Path)
            p.add_argument('--coverage-receipt',required=True,type=Path)
    args=parser.parse_args()
    try:
        if args.command=='run':
            result=run(args,args.output)
        else:
            output=fresh(args.output)
            if args.command=='reference': result=reference(output)
            elif args.command=='build': result=build(output,args.origin,args.backend)
            elif args.command=='coverage-reference': result=coverage_reference(output)
            elif args.command=='regress': result=regress(args,output)
            else: result=coverage_compare(args,output)
        write(args.output.resolve()/'receipt.json',result)
        print(json.dumps({'command':args.command,'accepted':result.get('accepted'),
                          'status':result.get('status'),'output':str(args.output.resolve()),
                          'cases':[{ 'case':r['case'],'accepted':r.get('accepted',r.get('matched')),
                                     'differences':[x['field'] for x in r['comparison']['differences']]}
                                   for r in result.get('results',[])]}))
        return 0 if result.get('accepted',True) else 1
    except Exception as error:
        print(f'Triangle contract rejected: {type(error).__name__}: {error}',file=sys.stderr)
        return 2


if __name__=='__main__':
    raise SystemExit(main())
