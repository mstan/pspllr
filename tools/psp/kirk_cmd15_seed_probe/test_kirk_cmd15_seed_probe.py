#!/usr/bin/env python3
import importlib.util
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
import prepare_captured_profile

ROOT=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('normalizer', ROOT/'normalize_kirk_cmd15_seed_probe.py')
normalizer=importlib.util.module_from_spec(spec); spec.loader.exec_module(normalizer)

class NormalizeTests(unittest.TestCase):
    def record(self):
        source=b'a'*64; input_before=bytes((0x31+i)&0xff for i in range(192))
        output_before=bytes((0xb1+i)&0xff for i in range(192)); output_after=bytearray(output_before)
        output_after[64:92]=bytes(range(28))
        return normalizer.HEADER.pack(0x4B505350,0x3135314B,1,1,source,source,source,source,0x04000001,
            normalizer.SIZE,0,1,0,0x88001040,0x08001040,0x88002040,0x08002040,
            input_before,input_before,output_before,bytes(output_after),normalizer.SIZE,0x3152444B)
    def test_accepts_owned_service_record(self):
        raw=self.record(); self.assertEqual(len(raw),normalizer.SIZE)
        result=normalizer.parse(raw); self.assertEqual(result['service_result'],0)
        self.assertEqual(result['input_before_sha256'],result['input_after_sha256'])
    def test_rejects_modified_input(self):
        raw=bytearray(self.record()); raw[308+192] ^= 1
        with self.assertRaises(ValueError): normalizer.parse(bytes(raw))
    def test_rejects_output_guard_mutation(self):
        raw=bytearray(self.record()); raw[308+384] ^= 1
        with self.assertRaises(ValueError): normalizer.parse(bytes(raw))

    def test_profile_requires_matching_hardware_and_canonical_input(self):
        raw = self.record()
        data = normalizer.HEADER.unpack(raw)[17][64:92]
        digest = hashlib.sha256(data).hexdigest()
        manifest = dict(probe_id='psprecomp-kirk-cmd15-seed-v1', source_sha256='a'*64,
                        profile_sha256='a'*64, memlmd_sha256='a'*64, kirk_rom_sha256='a'*64,
                        prx_sha256='b'*64, command15_input_hex=data.hex(),
                        command15_input_sha256=digest)
        boot = {'stop_reason': 'memory_access_rejected',
                'trace': [{'accesses': [{'kind': 'store', 'address': '0xbde0000c',
                    'accepted': False, 'size': 4, 'value': '0x00000001',
                    'detail': 'exact captured command-15 trace profile required'}]}],
                'kirk_runtime': {'programmed': {'command': 15, 'source': '0x08002000',
                    'destination': '0x08002000'}, 'rejected_command15_input': {
                    'size': 28, 'physical_address': '0x08002000', 'hex': data.hex(), 'sha256': digest}}}
        profile, data_tuple = prepare_captured_profile.prepare(raw, manifest, boot, 7)
        self.assertEqual(len(data_tuple), 56)
        self.assertEqual(data_tuple[:28], data)
        self.assertEqual(profile['tuple_sha256'], hashlib.sha256(data_tuple).hexdigest())
        for change in ('manifest', 'input', 'start', 'location'):
            with self.subTest(change=change):
                modified_manifest = dict(manifest)
                modified_boot = json.loads(json.dumps(boot))
                if change == 'manifest': modified_manifest['source_sha256'] = 'c'*64
                if change == 'input': modified_boot['kirk_runtime']['rejected_command15_input']['hex'] = '00'*28
                if change == 'start': modified_boot['trace'][0]['accesses'][0]['accepted'] = True
                if change == 'location': modified_boot['kirk_runtime']['programmed']['source'] = '0x08003000'
                with self.assertRaises(ValueError):
                    prepare_captured_profile.prepare(raw, modified_manifest, modified_boot, 7)

    def test_launcher_rejects_duplicate_json_and_input_output_alias(self):
        sys.path.insert(0, str(ROOT.parents[2] / 'tools' / 'boot'))
        import run_boot
        with self.assertRaises(ValueError):
            json.loads('{"source":1,"source":2}', object_pairs_hook=run_boot.unique_json_object)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            alias = root / 'last_run_report.json'
            data = bytes(range(56))
            alias.write_bytes(data)
            profile = {'schema': 'psprecomp.kirk-cmd15-captured-profile.v1',
                       'tuple_path': alias.name, 'tuple_sha256': hashlib.sha256(data).hexdigest(),
                       'source': 0x08002000, 'destination': 0x08002000, 'latency_cycles': 7,
                       'profile_identity': 'synthetic-test', 'evidence': 'test fixture',
                       'timing_evidence': 'functional cycles'}
            profile_path = root / 'capture.json'
            profile_path.write_text(json.dumps(profile), encoding='utf-8')
            args = SimpleNamespace(recipe='reboot-producer', module_input='personalized',
                                   kirk_cmd15_profile=profile_path)
            with self.assertRaisesRegex(ValueError, 'aliases a launcher output'):
                run_boot.prepare(root, args)
            self.assertEqual(alias.read_bytes(), data)
if __name__=='__main__': unittest.main()
