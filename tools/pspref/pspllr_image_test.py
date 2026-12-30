# SPDX-License-Identifier: MIT
"""Uncompress-first: what comes out is the plain ISO or nothing, and the given file is never touched."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pspllr_image as images
import pspllr_inputs
import pspllr_launcher as launcher
from pspllr_title import admit_image

DISC = bytearray(hashlib.sha256(b'authored disc').digest() * 64 * 40)  # 40 sectors
DISC[4096:30000] = bytes(30000 - 4096)
DISC[0x8000:0x8006] = b'\1CD001'
DISC[images.DISC_ID:images.DISC_ID + 11] = b'TEST-00001|'
DISC = bytes(DISC)
TITLE = dict(schema='pspllr.title.v1', target='test-title', title='Test', disc_id='TEST00001', disc_version='1.00',
             input=dict(format='iso', byte_size=len(DISC), sha256=hashlib.sha256(DISC).hexdigest()))


def cso(data, magic=b'CISO', version=1, block=2048):
    """deflate for CISO, uncompressed blocks for ZISO: both mark a stored block with the top bit."""
    count = -(-len(data) // block); position = 24 + 4 * (count + 1); index, body = [], b''
    for at in range(0, len(data), block):
        raw = data[at:at + block]
        packer = zlib.compressobj(9, zlib.DEFLATED, -15); packed = packer.compress(raw) + packer.flush()
        plain = magic == b'ZISO' or len(packed) >= len(raw)
        index.append((position + len(body)) | (0x80000000 if plain else 0)); body += raw if plain else packed
    index.append(position + len(body))
    return struct.pack('<4sIQIBB2x', magic, 24, len(data), block, version, 0) + struct.pack(f'<{count + 1}I', *index) + body


def crc16(data):
    value = 0xffff
    for byte in data:
        value ^= byte << 8
        for _ in range(8): value = (value << 1 ^ (0x1021 if value & 0x8000 else 0)) & 0xffff
    return value


def chd(data, unit, metadata, codec, hunk):
    """A version 5 CHD as chdman writes it: each block deflated, a Huffman-coded map, one metadata entry."""
    data += bytes(-len(data) % hunk); blocks, body = [], b''
    for at in range(0, len(data), hunk):
        raw = data[at:at + hunk]; pack = lambda value: (p := zlib.compressobj(9, zlib.DEFLATED, -15)).compress(value) + p.flush()
        if codec == b'cdzl':  # sector bytes and subcode bytes apart, after a bitmap of rebuilt sectors and the first length
            frames = range(0, hunk, 2448); base = pack(b''.join(raw[f:f + 2352] for f in frames))
            packed = bytes((len(frames) + 7) // 8) + struct.pack('>H', len(base)) + base + pack(b''.join(raw[f + 2352:f + 2448] for f in frames))
        else: packed = pack(raw)
        kind = 4 if len(packed) >= hunk else 0
        blocks.append((kind, raw if kind else packed, crc16(raw)))
    text = metadata[1] + b'\0'; first = 124 + 16 + len(text)
    bits = '0100' * 16  # sixteen codes of four bits each: every code is its own number
    bits += ''.join(f'{kind:04b}' for kind, _, _ in blocks); table = b''; offset = first
    for kind, packed, crc in blocks:
        bits += (f'{len(packed):024b}' if kind == 0 else '') + f'{crc:016b}'
        table += struct.pack('>B', kind) + len(packed).to_bytes(3, 'big') + offset.to_bytes(6, 'big') + struct.pack('>H', crc)
        offset += len(packed); body += packed
    bits += '0' * (-len(bits) % 8); packed_map = int(bits, 2).to_bytes(len(bits) // 8, 'big')
    header = struct.pack('>8sII4s12xQQQII60x', b'MComprHD', 124, 5, codec, len(data), offset, 124, hunk, unit)
    entry = metadata[0] + struct.pack('>I', 1 << 24 | len(text)) + bytes(8) + text
    return header + entry + body + struct.pack('>I', len(packed_map)) + first.to_bytes(6, 'big') + struct.pack('>HBBBx', crc16(table), 24, 0, 0) + packed_map + b'\0'


def cd(type, offset):
    """DISC as the frames of a CD-type CHD, padded to whole groups of four."""
    data = b''.join(b'\xee' * offset + DISC[at:at + 2048] + b'\xee' * (304 - offset) + bytes(96) for at in range(0, len(DISC), 2048))
    return chd(data, 2448, (b'CHT2', b'TRACK:1 TYPE:%s SUBTYPE:NONE FRAMES:%d PREGAP:0 PGTYPE:MODE1 PGSUB:RW POSTGAP:0' % (type, len(DISC) // 2048)), b'cdzl', 2448 * 8)


class PlainImage(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='pspllr-image-'); self.addCleanup(folder.cleanup)
        self.root = Path(folder.name); self.out = self.root / 'UserData/Image'
        patcher = mock.patch('pspllr_title.validate', side_effect=lambda value: value); patcher.start(); self.addCleanup(patcher.stop)
        patcher = mock.patch.dict(os.environ, PSPLLR_INPUT_LIBRARY=str(self.root / 'library/images.json')); patcher.start(); self.addCleanup(patcher.stop)

    def file(self, name, data):
        path = self.root / name; path.write_bytes(data); return path

    def zip(self, name, **members):
        path = self.root / name
        with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as archive:
            for member, data in members.items(): archive.writestr(member.replace('_', '.'), data)
        return path

    def refused(self, path, words, title=TITLE, **more):
        before = path.read_bytes()
        with self.assertRaisesRegex(images.Refused, words) as caught: images.make_plain(path, self.out, title, **more)
        self.assertLess(len(str(caught.exception)), 240)
        self.assertEqual(path.read_bytes(), before)
        self.assertEqual(list(self.out.rglob('*')) if self.out.exists() else [], [])

    def test_every_supported_form_gives_the_plain_disc(self):
        for path in (self.file('a.cso', cso(DISC)), self.file('b.zso', cso(DISC, b'ZISO')), self.zip('c.zip', readme_txt=b'x', disc_iso=DISC),
                     self.zip('d.zip', disc_cso=cso(DISC)), self.file('named.bin', cso(DISC))):
            with self.subTest(path.name):
                before, out = path.read_bytes(), self.root / ('out ' + path.name)
                seen = []
                plain = images.plain_image(path, out, TITLE, lambda done, total: seen.append((done, total)) or True)
                self.assertEqual((plain.name, plain.read_bytes(), path.read_bytes()), ('TEST00001.iso', DISC, before))
                self.assertEqual([p.name for p in out.iterdir()], ['TEST00001.iso'])
                self.assertEqual(seen[-1], (len(DISC), len(DISC)))
                self.assertEqual(admit_image(plain, TITLE), plain.resolve())
        path = self.file('plain.iso', DISC)
        self.assertEqual(images.plain_image(path, self.out, TITLE), path); self.assertFalse(self.out.exists())

    def test_dvd_and_cd_chds_give_the_plain_disc(self):
        dvd = chd(DISC, 2048, (b'DVD ', b''), b'zlib', 4096)
        with mock.patch.dict(os.environ, PSPLLR_CHD_READER=str(self.root / 'none')): self.refused(self.file('a.chd', dvd), 'reads CHD images is missing')
        if not (os.environ.get('PSPLLR_CHD_READER') or shutil.which('pspllr-chd')): self.skipTest('no built pspllr-chd in PSPLLR_CHD_READER')
        for name, data in dict(dvd=dvd, cooked=cd(b'MODE1', 0), raw=cd(b'MODE1_RAW', 16), mode2=cd(b'MODE2_RAW', 24)).items():
            with self.subTest(name):
                path, out = self.file(name + '.chd', data), self.root / ('out ' + name)
                self.assertEqual((images.make_plain(path, out, TITLE).read_bytes(), path.read_bytes()), (DISC, data))
                self.assertEqual([p.name for p in out.iterdir()], ['TEST00001.iso'])
        self.assertEqual(images.make_plain(self.zip('z.zip', disc_chd=dvd), self.root / 'zipped', TITLE).read_bytes(), DISC)
        self.refused(self.file('cut.chd', dvd[:len(dvd) // 2]), 'CHD file is damaged')
        broken = bytearray(dvd); broken[len(dvd) // 3] ^= 0xff
        self.refused(self.file('flipped.chd', bytes(broken)), 'CHD file is damaged')
        self.refused(self.file('audio.chd', cd(b'AUDIO', 0)), 'not a data track')

    def test_a_copy_that_fits_is_kept_and_a_changed_one_is_made_again(self):
        path = self.file('a.cso', cso(DISC)); plain = images.make_plain(path, self.out, TITLE)
        with mock.patch.object(images.tempfile, 'mkstemp', side_effect=AssertionError('written again')):
            self.assertEqual(images.make_plain(path, self.out, TITLE), plain)
        plain.write_bytes(DISC[:-1] + b'?')
        self.assertEqual(images.make_plain(path, self.out, TITLE).read_bytes(), DISC)

    def test_wrong_and_damaged_files_leave_nothing(self):
        other = DISC[:-1] + bytes([DISC[-1] ^ 1]); foreign = DISC.replace(b'TEST-00001', b'TEST-00002')
        self.refused(self.file('a.cso', cso(other)), 'another release or a bad dump. Needed: TEST00001 1.00, SHA-256 .*Nothing was kept')
        self.refused(self.file('b.cso', cso(foreign)), 'this is TEST00002')
        self.refused(self.file('c.cso', cso(DISC + bytes(2048))), r'bytes; this image has')
        self.refused(self.file('d.cso', cso(DISC)[:-30]), 'damaged')
        self.refused(self.zip('e.zip', a_iso=DISC, b_iso=DISC), '2 disc images')
        self.refused(self.zip('f.zip', a_txt=b'x'), 'no disc image')
        broken = bytearray(self.zip('g.zip', a_iso=DISC).read_bytes()); broken[len(broken) // 2] ^= 0xff
        self.refused(self.file('g.zip', bytes(broken)), 'damaged')
        for magic, name in images.OTHERS: self.refused(self.file('h.bin', magic + bytes(64)), name + ', which is not supported. Extract it')
        self.refused(self.file('i.iso', bytes(0x9000)), 'not a PSP disc image')

    def test_cancel_and_a_full_drive_leave_nothing(self):
        path = self.file('a.cso', cso(DISC))
        self.refused(path, 'Cancelled', report=lambda done, total: False)
        with mock.patch.object(images.shutil, 'disk_usage', return_value=mock.Mock(free=5)): self.refused(path, r'GB needed, 0\.0 GB free in .*Image')

    def test_an_unchanged_image_is_not_read_again(self):
        path = self.file('plain.iso', DISC); answer, admitted = launcher.disc_answers(TITLE, self.root / 'profile')
        self.assertIsNone(pspllr_inputs.unchanged_image(path, TITLE))
        self.assertEqual(answer('check', str(path), None), (path.resolve(), 'iso'))
        record = pspllr_inputs.unchanged_image(path, TITLE); self.assertEqual(record['size'], len(DISC))
        with mock.patch.object(launcher, 'admit_image', side_effect=AssertionError('read again')): self.assertEqual(admitted(path), path.resolve())
        path.write_bytes(DISC[:-1] + b'?'); os.utime(path, ns=(1, 1))
        with self.assertRaisesRegex(ValueError, 'another release or a bad dump'): admitted(path)
        # An older build reads and writes the same library without the new field.
        library = self.root / 'library/images.json'; value = json.loads(library.read_text()); self.assertEqual(value['schema'], 'pspllr.image-library.v1'); del value['files']
        library.write_text(json.dumps(value)); self.assertIsNone(pspllr_inputs.unchanged_image(path, TITLE))

    def menu(self, script):
        """run_menu with a stand-in for the menu program."""
        program = self.file('menu.py', b"import sys\nask=lambda *a:print(*a,flush=True)\nhear=lambda:sys.stdin.readline().split()\n" + script.encode())
        answer, _ = launcher.disc_answers(TITLE, self.root / 'profile')
        return launcher.run_menu([sys.executable, '-B', str(program)], cwd=self.root, env=dict(os.environ), answer=answer)

    def test_the_menu_talks_to_its_host(self):
        path = launcher.hx(str(self.file('a.cso', cso(DISC)))); other = launcher.hx(str(self.file('b.rar', b'Rar!' + bytes(64))))
        result = self.menu(f"""
ask('pspllr-ask check {path}');a=hear();assert a[0]=='ready' and a[2]=='cso',a
ask('pspllr-ask check {other}');a=hear();assert a[0]=='refused' and b'RAR archive' in bytes.fromhex(a[1]),a
ask('pspllr-ask prepare {path}')
while (a:=hear())[0]=='progress':last=a
assert last[1]=='1000' and a[0]=='ready' and a[2]=='iso',(last,a)
assert open(bytes.fromhex(a[1]).decode(),'rb').read()==open(r'{self.file('plain.iso', DISC)}','rb').read()
""")
        self.assertEqual(result.returncode, 0)
        self.assertEqual([p.name for p in (self.root / 'profile/Image').iterdir()], ['TEST00001.iso'])

    def test_a_cancel_or_a_closed_menu_stops_the_copy(self):
        path = launcher.hx(str(self.file('a.cso', cso(DISC)))); real = images.CHUNK
        for ending in ("ask('pspllr-cancel')\nwhile (a:=hear())[0]=='progress':pass\nassert a[0]=='refused',a\n", "sys.exit(0)\n"):
            with self.subTest(ending[:12]):
                def slow(source, folder, descriptor, report):
                    def wait(done, total):
                        import time
                        for _ in range(100):
                            if not report(done, total): return False
                            time.sleep(.02)
                        raise AssertionError('nobody stopped it')
                    return images_make(source, folder, descriptor, wait)
                images_make = images.make_plain
                with mock.patch.object(images, 'make_plain', slow):
                    self.assertEqual(self.menu(f"ask('pspllr-ask prepare {path}');hear()\n" + ending).returncode, 0)
                self.assertEqual(list((self.root / 'profile/Image').iterdir()), [])


if __name__ == '__main__': unittest.main()
