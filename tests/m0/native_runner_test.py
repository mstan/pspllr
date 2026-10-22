"""Execute self-authored MIPS through real PRX imports and native services."""
from pathlib import Path
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest

BASE = 0x08804000
RUNTIME = Path(sys.argv.pop(1)).resolve()


def guest_prx(unknown=False, loop=False, variables=False):
    data = bytearray(0x500)
    instructions = [
        0x03e0b825,                         # or s7,ra,zero
        0x24040002, 0x3c050880, 0x34a54120, # partition, allocation name
        0x24060000, 0x24070100, 0x24080000,
        0x0c000000 | ((BASE + 0x180) >> 2), 0,
        0x00408025, 0x00402025,             # preserve UID, pass UID
        0x0c000000 | ((BASE + 0x188) >> 2), 0,
        0x00408825, 0x3c081234, 0x35085678,
        0xae280000, 0x8e320000,             # store/load allocated memory
        0x02002025,
        0x0c000000 | ((BASE + 0x190) >> 2), 0,
        0x0c000000 | ((BASE + 0x198) >> 2), 0,
        0x00409825,
        0x0c000000 | ((BASE + 0x1a0) >> 2), 0,
        0x02401025, 0x02e00008, 0,
    ]
    if loop:
        instructions = [0x1000ffff, 0]
    struct.pack_into('<' + 'I' * len(instructions), data, 0, *instructions)
    data[0x100:0x112] = b'SysMemUserForUser\0'
    data[0x120:0x126] = b'smoke\0'
    nids = [0x237dbd4f, 0x9d9a5ba1, 0xb6d61d02, 0xf919f628, 0xa291f107]
    if unknown:
        nids[0] = 0xdeadbeef
    struct.pack_into('<5I', data, 0x140, *nids)
    for at in range(0x180, 0x1a8, 8):
        struct.pack_into('<2I', data, at, 0x03e00008, 0x0000000c)
    struct.pack_into('<IHHBBHII', data, 0x200, BASE + 0x100, 0, 0, 5, 0, 5,
                     BASE + 0x140, BASE + 0x180)
    if variables:
        data[0x208] = 6
        data[0x209] = 1
        struct.pack_into('<I', data, 0x214, BASE + 0x220)
        struct.pack_into('<2I', data, 0x220, BASE + 0x240, 0x12345678)
    names = b'\0.text\0.data\0.lib.stub\0.shstrtab\0'
    output = bytearray(0x700 + 5 * 40)
    output[:16] = b'\x7fELF\x01\x01\x01' + bytes(9)
    struct.pack_into('<HHIIIIIHHHHHH', output, 16,
                     0xffa0, 8, 1, 0, 52, 0x700, 0, 52, 32, 1, 40, 5, 4)
    struct.pack_into('<8I', output, 52, 1, 0x100, 0, 0, len(data), len(data), 7, 0x10)
    output[0x100:0x600] = data
    output[0x600:0x600 + len(names)] = names
    for index, (name, kind, flags, addr, offset, size) in enumerate([
        (1, 1, 6, 0, 0x100, 0x100),
        (7, 1, 3, 0x100, 0x200, 0x100),
        (13, 1, 2, 0x200, 0x300, 24 if variables else 20),
        (23, 3, 0, 0, 0x600, len(names)),
    ], 1):
        struct.pack_into('<10I', output, 0x700 + 40 * index,
                         name, kind, flags, addr, offset, size, 0, 0, 4, 0)
    return bytes(output)


class NativeRunnerTests(unittest.TestCase):
    def invoke(self, root, prx, name='run', *extra):
        source = root / 'guest.prx'
        source.write_bytes(prx)
        output = root / name
        result = subprocess.run([str(RUNTIME), '--prx', str(source),
                                 '--output-dir', str(output), '--budget', '100', *extra],
                                capture_output=True, text=True, check=False)
        report_path = output / 'last_run_report.json'
        report = json.loads(report_path.read_bytes()) if report_path.exists() else None
        return result, report

    def test_stage_exports_linked_bytes_without_executing_guest(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            result, run_report = self.invoke(root, guest_prx(loop=True), 'staged', '--stage-only')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIsNone(run_report)
            capsule = json.loads((root / 'staged/capsule.json').read_bytes())
            self.assertFalse(capsule['executed'])
            self.assertEqual(capsule['modules'][0]['entry'], '0x08804000')
            self.assertEqual(len(capsule['host_or_unresolved_function_imports']), 5)
            for segment in capsule['modules'][0]['segments']:
                data = (root / 'staged' / segment['file']).read_bytes()
                self.assertEqual(len(data), segment['size'])
                self.assertEqual(hashlib.sha256(data).hexdigest(), segment['sha256'])
            self.assertTrue((root / 'staged/capsule.txt').read_text().startswith('psprecomp-native-capsule 1\n'))
            original = (root / 'staged/capsule.json').read_bytes()
            repeated, _ = self.invoke(root, guest_prx(loop=True), 'staged', '--stage-only')
            self.assertEqual(repeated.returncode, 1)
            self.assertIn('output directory already exists', repeated.stderr)
            self.assertEqual((root / 'staged/capsule.json').read_bytes(), original)

    def test_stage_rejects_unresolved_data_before_export(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            result, report = self.invoke(root, guest_prx(variables=True), 'staged', '--stage-only')
            self.assertEqual(result.returncode, 1, result.stderr)
            self.assertIsNone(report)
            self.assertFalse((root / 'staged').exists())

    def test_guest_allocates_writes_reads_frees_and_returns(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            prx = guest_prx()
            result, report = self.invoke(root, prx)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(report['stop_reason'], 'returned')
            self.assertEqual(report['v0'], '0x12345678')
            self.assertEqual(report['prx_sha256'], hashlib.sha256(prx).hexdigest())
            self.assertEqual(report['cpu_backend'], 'interpreter-bridge')
            self.assertFalse(report['firmware_boot'])
            self.assertEqual([call['nid'] for call in report['service_calls']],
                             ['0x237dbd4f', '0x9d9a5ba1', '0xb6d61d02', '0xf919f628', '0xa291f107'])
            self.assertEqual(report['service_calls'][1]['result'], '0x09000000')
            self.assertEqual(report['service_calls'][3]['result'], '0x00f00000')
            self.assertEqual(report['service_calls'][4]['result'], '0x00f00000')
            repeated, repeated_report = self.invoke(root, prx, 'repeat')
            self.assertEqual(repeated.returncode, 0, repeated.stderr)
            self.assertEqual(report, repeated_report)

    def test_unknown_import_stops_before_success(self):
        with tempfile.TemporaryDirectory() as directory:
            result, report = self.invoke(Path(directory), guest_prx(unknown=True))
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertEqual(report['stop_reason'], 'unsupported_import')
            self.assertEqual(report['pc'], '0x08804180')
            self.assertEqual(report['service_calls'], [])

    def test_budget_and_overlap_are_honest_failures(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            result, report = self.invoke(root, guest_prx(loop=True))
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertEqual(report['stop_reason'], 'instruction_budget')
            self.assertEqual(report['retired_instructions'], 100)
            result, report = self.invoke(root, guest_prx(), 'overlap', '--heap-base', hex(BASE))
            self.assertEqual(result.returncode, 1)
            self.assertIn('overlaps', result.stderr)
            self.assertIsNone(report)

    def test_data_import_must_be_linked_before_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            result, report = self.invoke(Path(directory), guest_prx(variables=True))
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertEqual(report['stop_reason'], 'unresolved_variable_import')
            self.assertEqual(report['retired_instructions'], 0)
            self.assertEqual(report['service_calls'], [])
            self.assertEqual(report['unresolved_variable_imports'],
                             [{'library': 'SysMemUserForUser', 'nid': '0x12345678'}])


if __name__ == '__main__':
    unittest.main()
