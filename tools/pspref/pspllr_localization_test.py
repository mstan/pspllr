#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The pack compiler and the reference archive view, on a made-up game."""
import hashlib
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest

import archive_fixture as fixture
import pspllr_archive as archive
import pspllr_localization as localization

LINES=['こんにちは','%sを手に入れた','一行目\n二行目','<color000000>一<color000000>二','攻撃%0','<iconok>決定','100%']
SHEET={'0':'Hello','1':'Got %s','2':'Line one  \nLine two ','3':'<color000000>One<color000000>Two','4':'Attack%0','5':'<iconok>OK','6':'100%'}

TAIL=b'tail'*100


def text_file(lines):
    """A counted chunk of NUL-ended strings, the way the made-up game keeps text."""
    body=b''.join(s.encode()+b'\0' for s in lines);body+=bytes(-len(body)%4)
    fields=[];at=8
    for i,line in enumerate(lines):n=len(line.encode());fields.append([at,n,f'T|{i}']);at+=n+1
    return struct.pack('<II',7,len(body)//4)+body+TAIL,fields,[[4,8,8+len(body)]]


class Game:
    def __init__(self,root,english=None,layers=None,**changes):
        self.root=Path(root);self.text,fields,lengths=text_file(LINES);self.picture=bytes(range(256))*8
        self.members=[('a/text.bin',self.text,True),('a/other.bin',b'untouched'*400,False),('b/picture.bin',self.picture,False),('last.bin',b'z'*5000,True)]
        self.cpk=fixture.archive(self.members);self.iso=self.root/'game.iso';self.iso.write_bytes(fixture.disc({'DATA/files.cpk':self.cpk,'readme.txt':b'x'}))
        self.source=self.root/'translations';self.source.mkdir()
        self.save('catalog',dict(schema=localization.SCHEMA,image=hashlib.sha256(self.iso.read_bytes()).hexdigest(),archive=dict(path='disc0:/DATA/files.cpk',copies=['ms0:/PSP/SAVEDATA/COPY/FILES.CPK']),languages=[dict(id='en',label='English',system_language='en',credit='Translation by nobody.')]))
        self.save('fields',dict(files={'a/text.bin':dict(sha256=hashlib.sha256(self.text).hexdigest(),lengths=lengths,tables={'T':dict(dict(separator='\0',cells=20),**changes.pop('rule',{}))},fields=fields)}))
        lines={'T|'+key:text for key,text in dict(SHEET,**(english or {})).items()}
        self.save('en',dict(include=sorted(layers or {}),characters='\u2019',stand_ins={'\u00fc':'\uff69'},text={'a/text.bin':lines}))
        for name,value in (layers or {}).items():self.save(name,value)

    def save(self,name,value):(self.source/(name+'.json')).write_text(json.dumps(value,ensure_ascii=False),'utf-8')
    def pack(self):return localization.compile_language(self.source,'en',self.iso,workers=1)
    def reader(self):return archive.disc_reader(io.BytesIO(self.iso.read_bytes()),'DATA/files.cpk')
    def view(self,pack):read,size=self.reader();return archive.View(read,size,archive.read_pack(pack)[1])


def unpacked(view,name):
    return archive.unpack(archive.Cpk(view.read,view.size).stored(name))


class CompilerTests(unittest.TestCase):
    def setUp(self):
        folder=tempfile.TemporaryDirectory();self.addCleanup(folder.cleanup);self.folder=folder.name;self.games=0
    def game(self,*a,**k):
        self.games+=1;root=Path(self.folder)/str(self.games);root.mkdir();return Game(root,*a,**k)
    def refused(self,english,why,**k):
        with self.assertRaises(localization.Refused) as caught:self.game(english,**k).pack()
        self.assertIn(why,str(caught.exception))

    def test_text_goes_in_and_lengths_follow(self):
        game=self.game();view=game.view(game.pack());data=unpacked(view,'a/text.bin');size=struct.unpack_from('<I',data,4)[0]*4
        self.assertEqual(view.faults,[]);self.assertEqual(data[8+size:],TAIL);self.assertEqual(data[:4],b'\7\0\0\0')
        lines=data[8:8+size].split(b'\0')[:len(LINES)]
        self.assertEqual([x.decode() for x in lines],['Hello','Got %s','Line one\nLine two','<color000000>One<color000000>Two','Attack%0','<iconok>OK','100%'])
        for name,original,_ in game.members:
            if name!='a/text.bin':self.assertEqual(unpacked(view,name),original)

    def parted(self,english,spoil=None):
        """A table of records (name, length, place) before one text shown in three parts, a zero record between them."""
        parts=['<color000000>一二三','<color000000>四\n五','<color0000FF>六'];sizes=[len(x.encode()) for x in parts];head=12+4*16;places=[head,head+sizes[0],0,head+sum(sizes[:2])];sizes.insert(2,0)
        body=b'scene'.ljust(8,b'\0')+struct.pack('<I',4)+b''.join(f'PART{i}'.encode().ljust(8,b'\0')+struct.pack('<II',n,p) for i,(n,p) in enumerate(zip(sizes,places)))+''.join(parts).encode()+b'\0';body+=bytes(-len(body)%4)
        data=struct.pack('<II',7,len(body)//4)+body+TAIL;rows=[[8+12+16*i+8,8+12+16*i+12,8+places[i],8+places[i]+sizes[i]] for i in (0,1,3)]
        source=dict(tables={'T':dict(separator='\0',cells=40,balloons=True)},fields=[[8+head,sum(sizes),'T|0']],parts={'T|0':rows})
        if spoil:spoil(rows)
        edits,problems=localization.text_edits('x',data,source,{'T|0':english},{})
        if problems:return problems[0][1]
        made=archive.apply(data,localization.settle(data,edits,[[4,8,8+len(body)]]));count=struct.unpack_from('<I',made,16)[0];base=8
        self.assertEqual(made[8+struct.unpack_from('<I',made,4)[0]*4:],TAIL)
        found=[struct.unpack_from('<II',made,20+16*i+8) for i in range(count)];return [made[base+p:base+p+n].decode() for n,p in found if n]

    def test_unknown_fields_are_refused(self):
        game=self.game();value=json.loads((game.source/'fields.json').read_text('utf-8'));value['files']['a/text.bin']['pieces']={};game.save('fields',value)
        with self.assertRaisesRegex(localization.Refused,'does not know: pieces'):game.pack()

    def test_a_text_shown_in_parts(self):
        text='<color000000>One, two  <color000000>\nThree\nfour<color0000FF>...five.'
        self.assertEqual(self.parted(text),['<color000000>One, two','<color000000>\nThree\nfour','<color0000FF>...five.'])
        self.assertIn('other commands',self.parted(text.replace('0000FF','FF0000')));self.assertIn('text before',self.parted('  '+text))
        self.assertIn('not where the game has them',self.parted(text,lambda rows:rows[1].__setitem__(3,rows[1][3]-1)))
        self.assertIn('not where the game has them',self.parted(text,lambda rows:rows[1].__setitem__(1,rows[0][1])))

    def test_a_box_that_scrolls(self):
        rule=dict(separator='\0',cells=40,styles=[dict(keys=['T|1'],cells=20,rows=1,still=8,icon=2)]);old='<iconOK> go'
        why=lambda text,key='T|1':localization.check(text,old,rule,set(),key)
        self.assertEqual(why('<iconOK> run!'),[]);self.assertEqual(why('Now press <iconOK>!\n'),[])
        self.assertIn('scrolls',why('Now press <iconOK>!')[0]);self.assertIn('over the limit',why('Now press <iconOK> at once!\n')[0])
        self.assertEqual(why('Now press <iconOK> at once!','T|2'),[]);self.assertIn('start or end',why('Now press <iconOK>!\n','T|2')[0])

    def test_spaces_at_the_end(self):
        self.assertEqual(localization.trim('One \nTwo ','A\nB'),'One\nTwo')
        for label in ('A:','\u5024\uff1a','\u5024\u300e'):self.assertEqual(localization.trim('One \nValue: ',label),'One\nValue: ')

    def test_refusals(self):
        self.refused({'1':'Got it'},'codes');self.refused({'1':'Got %d'},'codes');self.refused({'4':'Attack'},'codes')
        self.refused({'1':'Got % s'},'codes');self.refused({'1':'Got %s, 50% sure'},'percent sign')
        self.refused({'5':'OK'},'pictures or commands');self.refused({'0':'Hello \u4e16'},'no letter in the font')
        self.refused({'0':'x'*21},'1 over the limit');self.refused({'0':'\t'},'empty');self.refused({'0':'a\tb'},'control character')
        self.refused({'9':'No such line'},'no such text')
        self.refused({'0':'\nHello'},'start or end');self.refused({'2':'One\nTwo\n'},'start or end')
        rule=dict(separator='\0',cells=9);self.assertEqual(localization.check('One\n','A\n\u3000',rule,set()),[])   # a last row of spaces only
        self.refused({'0':'a\nb'},'2 rows for 1',rule=dict(rows=1))
        self.refused({'2':'a\nb\nc'},'3 rows for 2',rule=dict(rows=1))
        self.refused({'3':'<color000000>x\ny<color000000>'+'z'*12},'over the limit',rule=dict(styles=[dict(starts='<color000000>',cells=10)]))
        self.refused({'3':'<color000000>x\ny<color000000>z'},'2 rows for 1',rule=dict(rows=4,styles=[dict(starts='<color000000>',rows=1)]))
        self.game({'2':'One\nTwo','0':'x\ny'},rule=dict(rows=2,styles=[dict(starts='<color000000>',rows=1)])).pack()
        self.refused({'3':'<color000000>One'},'1 balloons for 2',rule=dict(balloons=True))
        self.refused({'0':'a,b'},"separator ','",rule=dict(separator=','))
        self.game({'2':'x'*20+'   \n'+'y'*20}).pack() # spaces at the end are cut, not counted

    def test_every_problem_is_named(self):
        with self.assertRaises(localization.Refused) as caught:self.game({'0':'x'*30,'1':'Got it'}).pack()
        self.assertEqual(len(caught.exception.problems),2)

    def test_stand_in_letters(self):
        game=self.game({'0':'M\u00fcller\u2019s'});self.assertIn('M\uff69ller\u2019s'.encode(),unpacked(game.view(game.pack()),'a/text.bin'))

    def test_layers_in_order_and_null(self):
        entry=lambda text:dict(entries=[dict(file='a/text.bin',key='T|0',text=text,kind='draft',note='')])
        game=self.game(layers=dict(l1=entry('First'),l2=entry('Second')));self.assertIn(b'\0\0Second\0'[2:],unpacked(game.view(game.pack()),'a/text.bin'))
        game=self.game(layers=dict(l1=entry('First'),l2=dict(text={'a/text.bin':{'T|0':None}})));self.assertIn(LINES[0].encode(),unpacked(game.view(game.pack()),'a/text.bin'))
        with self.assertRaises(ValueError):self.game(layers=dict(l1=dict(surprise=1))).pack()

    def test_picture_layer(self):
        picture=self.game().picture;sha=lambda data:hashlib.sha256(data).hexdigest();made=picture[:4]+b'\xaa\xbb\xcc'+picture[7:]
        def layer(edits=[[4,3,'aabbcc']],before=sha(picture),result=sha(made)):return dict(p=dict(assets={'b/picture.bin':dict(sha256=before,edits=edits,result=result)}))
        game=self.game(layers=layer());self.assertEqual(unpacked(game.view(game.pack()),'b/picture.bin'),made)
        for bad,why in ((layer(before='0'*64),'another original'),(layer(edits=[[4,3,'aabbcc'],[6,1,'00']]),'do not make the picture'),
                        (layer(edits=[[4,3,'aabbcd']]),'do not make the picture'),(layer(edits=[[4,2,'aabb']]),'do not make the picture'),(layer(edits=[[9999,1,'00']]),'do not make the picture')):
            with self.assertRaises(localization.Refused) as caught:self.game(layers=bad).pack()
            self.assertIn(why,str(caught.exception))

    def test_another_original_is_refused(self):
        game=self.game();fields=json.loads((game.source/'fields.json').read_text('utf-8'));fields['files']['a/text.bin']['sha256']='1'*64;game.save('fields',fields)
        with self.assertRaises(localization.Refused):game.pack()

    def test_emit_makes_a_catalog_once(self):
        game=self.game();title=game.root/'game.toml';title.write_text('[launcher]\nlocalization = "translations"\n','utf-8');image=json.loads((game.source/'catalog.json').read_text('utf-8'))['image']
        descriptor=dict(target='made-up',input=dict(sha256=image));folder=localization.emit(title,game.iso,game.root/'cache',descriptor);made=json.loads((folder/'catalog.json').read_text('utf-8'))
        self.assertEqual((made['target'],made['image'],[r['id'] for r in made['languages']]),('made-up',image,['en']))
        self.assertEqual(hashlib.sha256((folder/'en.pack').read_bytes()).hexdigest(),made['languages'][0]['sha256'])
        self.assertEqual(localization.emit(title,game.iso,game.root/'cache',descriptor),folder)
        with self.assertRaises(ValueError):localization.emit(title,game.iso,game.root/'cache',dict(target='made-up',input=dict(sha256='0'*64)))


class ArchiveTests(unittest.TestCase):
    def setUp(self):
        folder=tempfile.TemporaryDirectory();self.addCleanup(folder.cleanup);self.game=Game(folder.name);self.pack=self.game.pack()

    def test_reads_at_every_boundary(self):
        view=self.game.view(self.pack);whole=view.read(0,view.size);self.assertEqual(len(whole),view.size)
        for at in (0,15,16,2047,2048,2063,2064,len(self.game.cpk)-1,len(self.game.cpk),view.size-1):
            for n in (0,1,17,2048,5000):self.assertEqual(view.read(at,n),whole[at:at+n],(at,n))
        self.assertEqual(whole[3*2048:len(self.game.cpk)],self.game.cpk[3*2048:]) # every original member stays in place

    def test_checksums_hold(self):
        view=self.game.view(self.pack);cpk=archive.Cpk(view.read,view.size);toc=view.read(cpk.toc_at+16,len(cpk.toc.data))
        self.assertEqual(cpk.header.get('TocCrc'),archive.checksum(toc,archive.TOC_SEED))
        for name,row in cpk.members.items():self.assertEqual(cpk.toc.get('CRC',row),archive.checksum(cpk.stored(name)),name)
        self.assertEqual(cpk.header.get('ContentSize'),view.size-cpk.header.get('ContentOffset'))

    def test_a_failed_guard_serves_the_original(self):
        _,members=archive.read_pack(self.pack);read,size=self.game.reader()
        for change in (dict(stored_sha=bytes(32)),dict(stored_size=5),dict(result_sha=bytes(32)),dict(result_size=1),dict(edits=[(10**6,1,b'x')])):
            view=archive.View(read,size,{'a/text.bin':dict(members['a/text.bin'],**change)})
            self.assertEqual([n for n,_ in view.faults],['a/text.bin'],change);self.assertEqual(view.size,size);self.assertEqual(view.read(0,size),self.game.cpk)
        view=archive.View(read,size,dict(members,**{'not/there':members['a/text.bin']}));self.assertEqual([n for n,_ in view.faults],['not/there']);self.assertEqual(sorted(view.members),['a/text.bin'])

    def test_packs_are_checked(self):
        for bad in (b'',self.pack[:-1],self.pack+b'x',b'PSPARC02'+self.pack[8:]):
            with self.assertRaises(archive.ArchiveError):archive.read_pack(bad)

    def test_masked_index(self):
        cpk=fixture.archive(self.game.members,mask=True);read=lambda at,n:cpk[at:at+n];view=archive.View(read,len(cpk),archive.read_pack(self.pack)[1])
        self.assertEqual(view.faults,[]);self.assertIn(b'Hello',unpacked(view,'a/text.bin'));self.assertEqual(view.read(0,2080)[16:20]==b'@UTF',False)

    def test_an_archive_without_checksums(self):
        cpk=fixture.archive(self.game.members,sums=False);view=archive.View(lambda at,n:cpk[at:at+n],len(cpk),archive.read_pack(self.pack)[1])
        self.assertEqual(view.faults,[]);self.assertIn(b'Hello',unpacked(view,'a/text.bin'))

    def test_unpacker(self):
        for data in (bytes(256),bytes(300),b'abc'*900,bytes(range(256))*9,b'q'*40000):
            self.assertEqual(archive.unpack(fixture.pack(data)),data);self.assertEqual(archive.unpack(fixture.pack(data,True)),data)
        broken=fixture.pack(b'abc'*900,True)
        with self.assertRaises(archive.ArchiveError):archive.unpack(broken[:20])
        with self.assertRaises(archive.ArchiveError):archive.unpack(broken[:8]+struct.pack('<I',10**6)+broken[12:])

    def test_disc_paths(self):
        for path in ('DATA','DATA/none','none/files.cpk','readme.txt/x'):
            with self.assertRaises(archive.ArchiveError):archive.disc_reader(io.BytesIO(self.game.iso.read_bytes()),path)
        with self.assertRaises(archive.ArchiveError):archive.disc_reader(io.BytesIO(bytes(40000)),'a')


if __name__=='__main__':unittest.main()
