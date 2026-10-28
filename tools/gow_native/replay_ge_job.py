#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Bounded offline native replay; match the actual game's complete captured job."""
import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'pspref/ge'))
from job_reference import compare, validate_capture
from run_rtt_reference import redirected_environment, run, save_logs, sha256


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--build-receipt', type=Path, required=True)
    p.add_argument('--capture', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--inject-post-byte', type=int, help='Explicit comparator fault, not a renderer change')
    a = p.parse_args()
    capture = a.capture.resolve(strict=True); output = a.output.resolve()
    output.relative_to(Path(r'G:\Temp\Codex\psprecomp'))
    if output.exists() or output == Path(r'G:\Temp\Codex\psprecomp'):
        raise ValueError('Use fresh private child output')
    if a.inject_post_byte is not None and not 0 <= a.inject_post_byte < 0x00200000:
        raise ValueError('Fault must remain inside the captured VRAM span')
    _, provenance = validate_capture(capture)
    build_path = a.build_receipt.resolve(strict=True)
    build = json.loads(build_path.read_bytes())
    if (build.get('schema') != 'psprecomp.gow.ge-job-replay-build.v1' or
            build.get('ge_job_replay', {}).get('required_renderer') != 'soft'):
        raise ValueError('Expected separate software-job replayer, not a product/packet binary')
    executable = Path(build['executable'])
    if sha256(executable) != build['executable_sha256']:
        raise ValueError('Replay executable changed')
    for item in build['linked_inputs'] + build['ge_job_replay']['sources'] + [build['response']]:
        if sha256(Path(item['path'])) != item['sha256']:
            raise ValueError('Replay input changed: ' + item['path'])
    inputs = {x.name: sha256(x) for x in capture.glob('ge-job-*')}
    output.mkdir(parents=True)
    env = redirected_environment(output)
    env.update(SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy', RT_GE_THREADS='2')
    # No original main/HLE dispatcher runs on this branch and no host window,
    # renderer device or audio context is initialized.
    command = [str(executable), '--ge-job-replay', str(capture)]
    result, seconds = run(command, output, env, 90)
    save_logs(output, 'replay', result)
    if result.returncode == 0 and a.inject_post_byte is not None:
        path = output / 'replay-post.vram'
        with path.open('r+b') as stream:
            stream.seek(a.inject_post_byte); value = stream.read(1)
            stream.seek(a.inject_post_byte); stream.write(bytes([value[0] ^ 1]))
    rows = [compare(capture / ('ge-job-post.' + kind), output / ('replay-post.' + kind))
            for kind in ['state', 'vertex', 'ram', 'vram']] if result.returncode == 0 else []
    if inputs != {x.name: sha256(x) for x in capture.glob('ge-job-*')}:
        raise ValueError('Capture changed during native replay')
    matched = result.returncode == 0 and len(rows) == 4 and all(x['exact'] for x in rows)
    receipt = dict(schema='psprecomp.gow.ge-job-replay.v1', capture_provenance=provenance,
        capture_inputs=inputs, build_receipt=str(build_path), build_sha256=sha256(build_path),
        executable_sha256=sha256(executable), runner_sha256=sha256(Path(__file__)),
        command=command, environment={'RT_GE_THREADS': '2'}, returncode=result.returncode,
        elapsed_seconds=seconds, injected_post_vram_byte=a.inject_post_byte,
        comparisons=rows, matched=matched, scope='Completed software-GE job only; no CPU, dispatcher, GPU ownership or performance qualification')
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(dict(matched=matched, elapsed_seconds=seconds, comparisons=rows)))
    return 0 if matched else (result.returncode or 1)


if __name__ == '__main__':
    raise SystemExit(main())
