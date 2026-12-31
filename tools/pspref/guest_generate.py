# SPDX-License-Identifier: GPL-3.0-only
"""Compile original input words; host composition uses committed patch series."""
from pathlib import Path
import hashlib
import json

def generate(engine, upstream, cache, toolchain, jobs, coverage, *, title=None, image=None, nand=None):
    import pspllr_block_jobs
    import xmb_aot
    from input_generate import generate_inputs
    from xmb_live_overlay import index_dispatch
    plan, module, targets, input_record = generate_inputs(
        engine, upstream, cache, toolchain, jobs, coverage, image=image, nand=nand)
    compiler = Path(__file__).resolve().parent / 'third_party/allegrex-compiler'
    xmb_aot.compiler_files(compiler)
    identity=hashlib.sha256(input_record.read_bytes())
    # Everything of the engine that this reads, by content: a commit elsewhere
    # leaves the program, and with it every compiled object, as it is.
    from upstream_source import RUNTIME_REVISION
    identity.update(RUNTIME_REVISION.encode())
    tools=engine/'tools/pspref'
    for name in (*sorted(x for x in tools.glob('*.py') if not x.name.endswith('_test.py')),*sorted(x for x in compiler.rglob('*') if x.is_file() and '__pycache__' not in x.parts),
                 tools/'runtime/Core/MIPS/NativeXmbProfile.h'):
        identity.update(name.relative_to(tools).as_posix().encode());identity.update(name.read_bytes())
    if title:
        identity.update(Path(title).read_bytes())
        from pspllr_wide_scene import apply as wide_scene, load as load_wide_scene
        scene=load_wide_scene(title)
        identity.update(repr(scene).encode())
        from pspllr_stick_camera import apply as stick_camera, load as load_stick_camera
        camera=load_stick_camera(title)
        identity.update(repr(camera).encode())
        for folder in (Path(title).parent/'tools',Path(title).parent/'src/mods'):
            for name in sorted(folder.glob('*')):
                if name.is_file():identity.update(name.name.encode());identity.update(name.read_bytes())
    selection=cache/'guest-selections'/identity.hexdigest()
    if selection.is_file():
        previous=json.loads(selection.read_text());output=cache/'guest-source'/previous.get('directory','invalid-legacy-entry')
        target=output/'NativeXmbAot.inl'
        if previous.get('directory')==identity.hexdigest() and target.is_file() and hashlib.sha256(target.read_bytes()).hexdigest()==previous['sha256']:
            files={name:(output/'headers'/name).read_bytes() for name in previous['headers']}
            return target,files,output/'generation.json'
    original = xmb_aot.extended_expression
    if title:
        from game_native_cpu import expression
        from game_native_syscall import expression as syscall_expression, HEADER_INCLUDES
        xmb_aot.extended_expression = lambda instruction, emitter: (
            syscall_expression(instruction) if instruction.op == 'syscall' else
            expression(instruction, emitter, original))
    try:
        generated, summary = xmb_aot.render(upstream, None, None, compiler,
            limit=plan['limit'], scope='whole', reached_blocks=True,
            scalar_jobs=bool(plan.get('scalar_jobs')), block_jobs=bool(plan.get('block_jobs')), targets_override=(module, targets), guest_only=True)
    finally:
        xmb_aot.extended_expression = original
    builder = summary.pop('block_jobs', None)
    if title:
        generated = HEADER_INCLUDES.encode() + generated
    generated, dispatch = index_dispatch(generated)
    if title:
        from pspllr_memory import apply as code_guard
        from pspllr_diagnostics import apply_instruction_calls
        from game_overlay import title_module
        import tomllib
        metadata = tomllib.loads(Path(title).read_text(encoding='utf-8'))
        hooks = metadata['launcher'].get('hook_producer')
        files = code_guard({xmb_aot.HEADER: generated}, upstream)
        files['Core/MIPS/NativeXmbProfile.h'] = (
            engine / 'tools/pspref/runtime/Core/MIPS/NativeXmbProfile.h').read_bytes()
        files = apply_instruction_calls(files, summary['compiled_instructions'])
        stepped = files[xmb_aot.HEADER]
        if hooks:
            files = title_module(Path(title).parent / hooks).apply_guest(stepped)
            generated = files.pop(xmb_aot.HEADER)
        else:
            # A title without declared hooks runs its original code unchanged.
            generated, files = stepped, {}
        generated = stick_camera(wide_scene(generated, scene), camera)
    else:
        files, stepped = {}, generated
    if builder:
        # Hooks and the wide scene edit the single-step code of an instruction. A job in
        # front of an edited one would skip the edit, so it is left out.
        text = generated.decode()
        changed = set() if generated == stepped else pspllr_block_jobs.changed_instructions(stepped.decode(), text)
        text, dropped = pspllr_block_jobs.insert(text, builder.jobs, changed)
        generated = text.encode()
        dispatch['block_jobs'] = dict(policy=pspllr_block_jobs.POLICY, jobs=len(builder.jobs), left_to_hooks=dropped,
            instructions=builder.instructions, compiled_instructions=summary['compiled_instructions'])
    import pspllr_outline
    generated = pspllr_outline.apply(generated)
    dispatch['rare_paths'] = pspllr_outline.POLICY
    key = hashlib.sha256(generated).hexdigest()
    # Hook bodies may change while the generated instruction source stays
    # identical. Keep their files under the full input identity as well.
    output = cache / 'guest-source' / identity.hexdigest()
    output.mkdir(parents=True, exist_ok=True)
    target = output / 'NativeXmbAot.inl'
    if not target.is_file() or hashlib.sha256(target.read_bytes()).hexdigest()!=key: target.write_bytes(generated)
    for name,data in files.items():
        header=output/'headers'/name;header.parent.mkdir(parents=True,exist_ok=True);header.write_bytes(data)
    (output / 'generation.json').write_text(json.dumps(dict(
        schema='pspllr.input-generation.v1', input_record=str(input_record),
        guest_source_sha256=key, compiled_instructions=summary['compiled_instructions'],
        compiled_groups=summary['functions'], dispatch=dispatch,
        compiler_revision=xmb_aot.DONOR_REVISION), indent=2) + '\n')
    selection.parent.mkdir(parents=True,exist_ok=True)
    selection.write_text(json.dumps(dict(sha256=key,directory=identity.hexdigest(),headers=sorted(files)))+'\n')
    return target, files, output / 'generation.json'
