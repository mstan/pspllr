#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The archive overlay on a made-up archive: the reference in Python, and the engine's own against it.

EngineTests compile tests/pspref/archive_contract.cpp; without a compiler they fail, they are not skipped.
Pass ReferenceTests as the argument to run only what needs no compiler.
"""
import hashlib
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import tempfile
import unittest

import archive_fixture as fixture
import pspllr_archive as archive

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
IMAGE='ab'*32
MEMBERS=[('a/one.bin',b'one '*700,True),('a/two.bin',bytes(range(256))*6,False),('b/three.bin',b'three'*900,True),('last.bin',b'z'*5000,True)]
CHANGES={'a/one.bin':[(4,4,b'ONE, and longer. '*400),(2000,8,b'')],'a/two.bin':[(300,3,b'xyz')],'last.bin':[(5000,0,b'end'*50)]}


def reader(data):
    return lambda at,size:data[at:at+size]


def original(**options):
    return fixture.archive(MEMBERS,**options)


def packed(data,changes=CHANGES):
    return archive.write_pack(IMAGE,archive.Cpk(reader(data),len(data)),changes)


def view(data,*packs):
    wanted={}
    for pack in packs:wanted.update(archive.read_pack(pack)[1])
    return archive.View(reader(data),len(data),wanted)


def cases():
    """(name, archive, packs, members that must keep their original). Shared by both implementations."""
    data=original();pack=packed(data);cpk=archive.Cpk(reader(data),len(data));row=cpk.members['a/one.bin'];at=cpk.base+cpk.toc.get('FileOffset',row)
    changed=bytearray(data);changed[at+40]^=1
    _,members=archive.read_pack(pack);wrong=pack.replace(members['a/two.bin']['result_sha'],bytes(32));assert wrong!=pack
    size=struct.pack('<I',members['last.bin']['result_size'])+members['last.bin']['result_sha'];large=pack.replace(size,struct.pack('<I',archive.LIMIT)+members['last.bin']['result_sha']);assert large!=pack
    stranger=pack.replace(b'last.bin',b'lost.bin');assert stranger!=pack
    return [('plain',data,[pack],[]),
        ('masked index',original(mask=True),[pack],[]),
        ('no checksums',original(sums=False),[pack],[]),
        ('two mods',data,[packed(data,{'a/one.bin':CHANGES['a/one.bin']}),packed(data,{'last.bin':CHANGES['last.bin']})],[]),
        ('changed original',bytes(changed),[pack],['a/one.bin']),
        ('wrong result checksum',data,[wrong],['a/two.bin']),
        ('oversized member',data,[large],['last.bin']),
        ('member not in the archive',data,[stranger],['lost.bin'])]


class ReferenceTests(unittest.TestCase):
    def test_edited_members_and_everything_else(self):
        for name,data,packs,kept in cases():
            with self.subTest(name):
                seen=view(data,*packs);self.assertEqual([n for n,_ in seen.faults],kept)
                whole=seen.read(0,seen.size);self.assertEqual(len(whole),seen.size)
                before=archive.Cpk(reader(data),len(data));after=archive.Cpk(reader(whole),len(whole));self.assertEqual(list(after.members),list(before.members))
                wanted={n:row for pack in packs for n,row in archive.read_pack(pack)[1].items() if n not in kept}
                for n in before.members:
                    if n in wanted:self.assertEqual(hashlib.sha256(after.stored(n)).digest(),wanted[n]['result_sha'])
                    else:self.assertEqual(after.stored(n),before.stored(n))
                    if 'CRC' in after.toc.columns and n not in kept:self.assertEqual(after.toc.get('CRC',after.members[n]),archive.checksum(after.stored(n)))
                if 'TocCrc' in after.header.columns:self.assertEqual(after.header.get('TocCrc'),archive.checksum(after.toc.bytes(),archive.TOC_SEED))
                self.assertEqual(whole[before.toc_at+16+len(before.toc.bytes()):len(data)],data[before.toc_at+16+len(before.toc.bytes()):])

    def test_any_read_is_a_slice_of_the_whole(self):
        data=original();seen=view(data,packed(data));whole=seen.read(0,seen.size);draw=random.Random(3)
        for _ in range(400):
            at=draw.randrange(seen.size+50);size=draw.randrange(9000);self.assertEqual(seen.read(at,size),whole[at:at+size])

    def test_all_guards_failing_leaves_the_original(self):
        data=original();other=fixture.archive([(n,b'!'+d[1:],p) for n,d,p in MEMBERS]);seen=view(other,packed(data))
        self.assertEqual(len(seen.faults),3);self.assertEqual(seen.read(0,seen.size),other)


class EngineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder=tempfile.TemporaryDirectory(prefix='pspllr-archive-');cls.addClassCleanup(folder.cleanup);cls.work=Path(folder.name)
        compiler=os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        cls.compiler=[compiler];cls.environment=dict(os.environ,PATH=str(Path(compiler).parent)+os.pathsep+os.environ['PATH'])
        core=ROOT/'external/recomp-mod-core';cls.include=['-I',str(core/'include'),'-I',str(core/'src')];cls.object=cls.work/'sha256.o'
        subprocess.run([compiler,'-xc','-O2',*cls.include,'-c',str(core/'src/rmod_sha256.c'),'-o',str(cls.object)],check=True,env=cls.environment)
        cls.program=cls.build('shipped',lambda text:text)

    @classmethod
    def build(cls,name,change):
        folder=cls.work/name;(folder/'Core').mkdir(parents=True);text=(HERE/'runtime/Core/PspllrArchive.h').read_text('utf-8')
        (folder/'Core/PspllrArchive.h').write_text(change(text),'utf-8',newline='\n');program=folder/'contract.exe'
        subprocess.run([*cls.compiler,'-std=c++17','-Wall','-Wextra','-Werror','-O1','-D_GLIBCXX_ASSERTIONS','-I',str(folder),*cls.include,
            str(ROOT/'tests/pspref/archive_contract.cpp'),str(cls.object),'-o',str(program)],check=True,env=cls.environment)
        return program

    def run_engine(self,data,packs,*commands,program=None):
        folder=Path(tempfile.mkdtemp(dir=self.work));(folder/'in.cpk').write_bytes(data);names=[]
        for i,pack in enumerate(packs):(folder/f'{i}.pack').write_bytes(pack);names.append(str(folder/f'{i}.pack'))
        text=''.join(c.replace('@',(folder/'out').as_posix())+'\n' for c in commands)
        done=subprocess.run([str(program or self.program),str(folder/'in.cpk'),*names],input=text,capture_output=True,encoding='utf-8',env=self.environment,check=True)
        out=folder/'out';return done.stdout.splitlines(),out.read_bytes() if out.exists() else None

    def test_same_bytes_as_the_reference(self):
        for name,data,packs,kept in cases():
            with self.subTest(name):
                seen=view(data,*packs);whole=seen.read(0,seen.size)
                for step in (1<<20,777):
                    lines,out=self.run_engine(data,packs,f'dump disc {step} @')
                    self.assertEqual(lines,[f'view {len(data)} {seen.size} {len(seen.members)}',*(f'fault {n}\t{why}' for n,why in seen.faults),f'dump {len(whole)} {len(whole)}'])
                    self.assertEqual(out,whole)

    def test_any_read(self):
        data=original();pack=packed(data);whole=view(data,pack);draw=random.Random(4)
        spans=[(draw.randrange(whole.size+50),draw.randrange(1,9000)) for _ in range(200)]
        lines,_=self.run_engine(data,[pack],*(f'read disc {at} {size}' for at,size in spans))
        for (at,size),line in zip(spans,lines[1:],strict=True):
            wanted=whole.read(at,size) if at<whole.size else b'';self.assertEqual(line,f'read {len(wanted)} {wanted.hex()}')

    def test_an_installed_copy_stays_original_and_reads_edited(self):
        data=original();pack=packed(data);seen=view(data,pack)
        for step in (1<<20,4096,1000):
            lines,out=self.run_engine(data,[pack],f'install {step}','dump copy 5000 @');words=lines[1].split()
            self.assertEqual(words[:4],['install',str(seen.size),str(len(data)),'1']);self.assertGreater(int(words[4]),0);self.assertEqual(int(words[5]),seen.size-len(data))
            self.assertEqual(out,seen.read(0,seen.size))

    def test_an_unfinished_copy_reads_as_it_is_and_own_bytes_are_kept(self):
        data=original();pack=packed(data);lines,out=self.run_engine(data,[pack],'write 0 77','write 20 78','dump copy 100 @')
        self.assertEqual(lines[1:],['write 1 1','write 1 21','dump 21 21']);self.assertEqual(out,b'M'+bytes(19)+b'N')

    def test_a_member_that_goes_bad_is_a_failed_read_not_a_half_edited_one(self):
        data=original();pack=packed(data);seen=view(data,pack);cpk=archive.Cpk(reader(data),len(data));at=cpk.base+cpk.toc.get('FileOffset',cpk.members['a/one.bin']);start=seen.members['a/one.bin'][0]
        lines,_=self.run_engine(data,[pack],f'damage {at+30}',f'read disc {start} 16');self.assertEqual(lines[1:],['damage','error original bytes differ'])

    def test_refused_packs(self):
        data=original();pack=packed(data)
        for bad,why in ((b'PSPARC02'+pack[8:],'Unknown archive pack'),(pack[:-1],'Truncated archive pack'),(pack+b'x','Trailing archive pack data')):
            self.assertEqual(self.run_engine(data,[bad])[0],['refused '+why])
        self.assertEqual(self.run_engine(data,[pack,pack])[0],['refused Two mods change a/one.bin'])
        self.assertEqual(self.run_engine(b'?'+data[1:],[pack])[0],['refused Unknown archive chunk'])

    def test_seeded_faults_are_caught(self):
        def swap(a,b):
            def change(text):self.assertEqual(text.count(a),1);return text.replace(a,b)
            return change
        faults=dict(guard=swap('Need(hash_(stored.data(), stored.size()) == member.change->storedHash, "original bytes differ");',''),
            index=swap('TocSeed = 0xdeadbeef','TocSeed = 0xdeadbeee'))
        listed={name:(data,packs) for name,data,packs,_ in cases()}
        for name,case in (('guard','changed original'),('index','plain')):
            data,packs=listed[case];program=self.build(name,faults[name]);good=self.run_engine(data,packs,'dump disc 65536 @');self.assertNotEqual(self.run_engine(data,packs,'dump disc 65536 @',program=program),good)


if __name__=='__main__':unittest.main()
