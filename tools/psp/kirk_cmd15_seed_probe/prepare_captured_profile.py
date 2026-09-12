"""Bind a successful owned-buffer PSP observation to the canonical boot input.

Creates a fresh profile directory. This represents one peripheral transaction,
not the hidden RNG algorithm, its reset state, or later RNG-dependent commands.
"""
import argparse
import hashlib
import json
from pathlib import Path

from normalize_kirk_cmd15_seed_probe import HEADER, parse


def prepare(raw, manifest, boot, latency):
    observation = parse(raw)
    for observed, declared in (
        ('source_bundle_sha256', 'source_sha256'),
        ('profile_sha256', 'profile_sha256'),
        ('uofw_memlmd_sha256', 'memlmd_sha256'),
        ('uofw_kirk_rom_sha256', 'kirk_rom_sha256'),
    ):
        if observation[observed] != manifest[declared]:
            raise ValueError('hardware record does not match frozen probe manifest')
    if (type(latency) is not int or not 0 < latency <= 0xffffffffffffffff or
            manifest['probe_id'] != 'psprecomp-kirk-cmd15-seed-v1'):
        raise ValueError('invalid capture profile identity or functional latency')
    if boot['stop_reason'] != 'memory_access_rejected':
        raise ValueError('boot report did not stop at a rejection')
    accesses = boot['trace'][-1]['accesses']
    if not any(access['kind'] == 'store' and access['address'] == '0xbde0000c'
               and not access['accepted'] and access['size'] == 4
               and access['value'] == '0x00000001'
               and access['detail'] == 'exact captured command-15 trace profile required'
               for access in accesses):
        raise ValueError('boot report did not reject the expected command-15 start')
    programmed = boot['kirk_runtime']['programmed']
    captured = boot['kirk_runtime']['rejected_command15_input']
    fields = HEADER.unpack(raw)
    input_bytes = fields[17][64:92]
    output_bytes = fields[20][64:92]
    input_digest = hashlib.sha256(input_bytes).hexdigest()
    if (programmed['command'] != 15 or captured['size'] != 28 or
            captured['physical_address'] != programmed['source'] or
            input_bytes != bytes.fromhex(captured['hex']) or
            input_digest != captured['sha256'] or
            input_digest != manifest['command15_input_sha256'] or
            input_bytes != bytes.fromhex(manifest['command15_input_hex'])):
        raise ValueError('hardware input does not equal the canonical physical input')
    raw_digest = hashlib.sha256(raw).hexdigest()
    profile = {
        'schema': 'psprecomp.kirk-cmd15-captured-profile.v1',
        'tuple_path': 'tuple.bin',
        'tuple_sha256': hashlib.sha256(input_bytes + output_bytes).hexdigest(),
        'source': int(programmed['source'], 16),
        'destination': int(programmed['destination'], 16),
        'profile_identity': 'psp-owned-cmd15-' + raw_digest,
        'evidence': ('PSP service capture raw SHA256 ' + raw_digest +
                     '; PRX SHA256 ' + manifest['prx_sha256'] +
                     '; same 28-byte input; owned hardware buffers at ' +
                     observation['input_physical_address'] + '/' + observation['output_physical_address'] +
                     '; uOFW DMA source/destination relocation; hidden RNG state opaque; '
                     'no reset or later RNG-command qualification'),
        'latency_cycles': latency,
        'timing_evidence': 'explicit functional scheduling latency; not measured KIRK timing',
    }
    return profile, input_bytes + output_bytes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--raw', type=Path, required=True)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--boot-report', type=Path, required=True)
    parser.add_argument('--latency-cycles', type=int, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    profile, data = prepare(args.raw.read_bytes(), json.loads(args.manifest.read_bytes()),
                            json.loads(args.boot_report.read_bytes()), args.latency_cycles)
    args.output_dir.mkdir(parents=True, exist_ok=False)
    with (args.output_dir / 'tuple.bin').open('xb') as output:
        output.write(data)
    with (args.output_dir / 'profile.json').open('x', encoding='utf-8', newline='\n') as output:
        output.write(json.dumps(profile, indent=2, sort_keys=True) + '\n')
    print(args.output_dir / 'profile.json')


if __name__ == '__main__':
    main()
