# SPDX-License-Identifier: GPL-3.0-only
"""Compile a title's translations into archive packs, and offer them in Mods.

The title keeps a catalog, a map of text fields (offsets, sizes and hashes,
never original text) and one dictionary per language. A language can include
layers: corrections, drafts, glyphs and pictures, each its own file. Later
layers win. Adding a language is one catalog entry and its files.

A build has the player's image, so every rule that compares a translation with
the original string is checked here. Any broken rule refuses the whole pack.
"""
from concurrent.futures import ProcessPoolExecutor
from contextlib import contextmanager
from pathlib import Path
import argparse
import hashlib
import json
import re
import struct
import sys

from pspllr_archive import ArchiveError,Cpk,apply,disc_reader,read_pack,unpack,write_pack
from pspllr_plans import LANGUAGE,PACKED
from pspllr_title import SYSTEM,sha,source_file,text as plain,token

SCHEMA='pspllr.localization.v1'
FEATURE=LANGUAGE
LIMIT=64<<20
CODE=re.compile(r'%[-+0#]*\d*(?:\.\d+)?[a-zA-Z%]|%\d')
SPACED=re.compile(r'% +\d*[a-zA-Z]')
COMMAND=re.compile(rb'<[A-Za-z]+[^<>]*>')
TAG=re.compile(r'<([A-Za-z]+)([^<>]*)>')


class Refused(ValueError):
    def __init__(self,problems):
        self.problems=problems
        shown=[f'{where}: {why}' for where,why in problems[:200]]
        if len(problems)>200:shown.append(f'and {len(problems)-200} more')
        super().__init__('Translation refused\n'+'\n'.join(shown))


def _object(pairs):
    result={}
    for key,value in pairs:
        if key in result:raise ValueError('Duplicate translation key: '+key)
        result[key]=value
    return result


def read(root,name):
    return json.loads(source_file(Path(root).absolute(),name,LIMIT).decode('utf-8'),object_pairs_hook=_object)


def catalog(root):
    value=read(root,'catalog.json')
    if set(value)!={'schema','image','archive','languages'} or value['schema']!=SCHEMA or not sha(value['image']):
        raise ValueError('Invalid localization catalog')
    archive=value['archive']
    if set(archive)!={'path','copies'} or not re.fullmatch(r'disc0:/[^\\:]+',archive['path']) or '..' in archive['path']:
        raise ValueError('Invalid localized archive')
    if type(archive['copies']) is not list or len(archive['copies'])>4 or any(
            type(p) is not str or not re.fullmatch(r'ms0:/[^\\:]+',p) or '..' in p for p in archive['copies']):
        raise ValueError('Invalid localized archive copy')
    seen=set()
    if type(value['languages']) is not list or not 0<len(value['languages'])<=8:raise ValueError('A localization needs one to eight languages') # what the launcher's list takes
    for row in value['languages']:
        if set(row)!={'id','label','system_language','credit'} or not re.fullmatch('[a-z0-9-]{1,32}',row['id']) or row['id'] in seen or not plain(row['label'],63) or not plain(row['credit'],200):
            raise ValueError('Invalid or duplicate language')
        if row['system_language'] is not None and row['system_language'] not in SYSTEM['language']:raise ValueError('Unknown console language')
        seen.add(row['id'])
    return value


def layers(root,language):
    """The language file, then what it includes in order: [(name, value)]."""
    main=read(root,language+'.json');result=[(language,main)]
    for name in main.get('include',[]):
        if type(name) is not str or not re.fullmatch('[a-z0-9_-]{1,64}',name) or any(name==n for n,_ in result):raise ValueError('Invalid translation layer')
        result.append((name,read(root,name+'.json')))
    for name,value in result:
        extra=set(value)-{'about','text','entries','assets'}-({'include','characters','stand_ins'} if name==language else set())
        if extra:raise ValueError(f'Unknown fields in {name}: {sorted(extra)}')
    return result


def merge(stack):
    """One text dictionary {file: {key: text}} and one asset map from all layers."""
    texts,assets={},{}
    for name,value in stack:
        for file,rows in value.get('text',{}).items():texts.setdefault(file,{}).update(rows)
        for row in value.get('entries',[]):texts.setdefault(row['file'],{})[row['key']]=row['text']
        for file,row in value.get('assets',{}).items():
            if set(row)!={'sha256','edits','result'} or not sha(row['result']):raise ValueError(f'Invalid asset {file} in {name}')
            kept=assets.setdefault(file,dict(sha256=row['sha256'],edits=[],made=[]))
            if kept['sha256']!=row['sha256']:raise ValueError(f'Two originals for {file}')
            edits=[(o,n,bytes.fromhex(h)) for o,n,h in row['edits']];kept['edits']+=edits;kept['made'].append((name,edits,row['result']))
    # A layer drops an earlier translation with null: the original stays.
    return {file:{k:v for k,v in rows.items() if v is not None} for file,rows in texts.items()},assets


def cells(line,icon=4):
    """Width in half-width letters. A button picture counts as four, unless its box says otherwise."""
    line=TAG.sub(lambda m:' '*icon if m[1].startswith('icon') else '',line)
    line=CODE.sub(lambda m:'%' if m[0].endswith('%') else '0'*max(1,int(re.search(r'\d*',m[0][1:].lstrip('-+ 0#'))[0] or 1)),line)
    return sum(1 if ord(c)<128 or 0xff61<=ord(c)<=0xff9f else 2 for c in line)


def box(rule,text,key=''):
    """The limits for one text. A table can hold texts for different boxes, told apart by how they start or by key."""
    ours=lambda style:key in style['keys'] if 'keys' in style else text.startswith(style['starts'])
    return {**rule,**next((style for style in rule.get('styles',()) if ours(style)),{})}


def check(text,original,rule,characters,key=''):
    """Why the game could not show this text in place of the original, if so."""
    problems=[];rule=box(rule,original,key)
    if not text.strip():problems.append('empty')
    if '\0' in text or any(ord(c)<32 and c!='\n' for c in text):problems.append('control character')
    if rule['separator']!='\0' and rule['separator'] in text and rule['separator'] not in original:
        problems.append(f"holds the table's separator {rule['separator']!r}")
    if CODE.search(original) and SPACED.search(text) and not SPACED.search(original):problems.append('a percent sign the game would read as a code')
    # Values are filled in by position. A percent sign and one digit is a picture and can stand anywhere.
    codes=lambda s:[c for c in CODE.findall(s) if not c[-1].isdigit()]+sorted(c for c in CODE.findall(s) if c[-1].isdigit())
    if codes(text)!=codes(original):problems.append(f'codes {CODE.findall(text)} for {CODE.findall(original)}')
    blank=lambda rows:next((n for n,row in enumerate(rows) if TAG.sub('',row).strip()),0);edge=lambda s:(blank(s.split('\n')),blank(s.split('\n')[::-1]))
    closed=text
    if rule.get('still') and text.endswith('\n') and not original.endswith('\n'):closed=text[:-1]
    if edge(closed)!=edge(original):problems.append('other line breaks at its start or end; the game may join it to another text')
    icons=lambda s:sorted(m[0] for m in TAG.finditer(s) if not m[1].startswith('color'))
    if icons(text)!=icons(original):problems.append('different pictures or commands in the line')
    if rule.get('balloons'):
        count=lambda s:sum(bool(p.strip()) for p in re.split('<color[0-9A-Fa-f]{6}>',s))
        if count(text)!=count(original):problems.append(f'{count(text)} balloons for {count(original)}')
    lost=sorted({c for c in TAG.sub('',text) if not (32<=ord(c)<127 or c=='\n' or c in characters)})
    if lost:problems.append('no letter in the font for '+' '.join(lost))
    if rule.get('still'):
        length=len(TAG.sub(lambda m:' ' if m[1].startswith('icon') else '',text))
        if length>rule['still'] and '\n' not in text:problems.append(f"{length} letters; the game scrolls it and draws only {rule['still']} at a time, unless a line break closes it")
    if rule['cells']:
        parts=re.sub('<color[0-9A-Fa-f]{6}>','\n',text) if rule.get('balloons') else text
        wide=max(cells(line,rule.get('icon',4)) for line in parts.replace('\\n','\n').split('\n'))
        if wide>rule['cells']:problems.append(f"{wide} cells, {wide-rule['cells']} over the limit")
    if rule.get('rows'):
        rows=lambda s:s.replace('\\n','\n').rstrip('\n').count('\n')+1;room=max(rule['rows'],rows(original))
        if rows(text)>room:problems.append(f'{rows(text)} rows for {room}')
    return problems


def trim(text,original=''):
    """Centred lines count spaces at their end, so none may stay there. A label stays apart from the value the game puts behind it."""
    joined=text.endswith(' ') and original[-1:] in tuple(':(\uff1a\uff08\u300c\u300e\u3010')
    return '\n'.join(line.rstrip(' ') for line in text.split('\n'))+(' ' if joined else '')


def text_edits(name,original,source,rows,language):
    """Byte edits for one file, with the length fields around them kept right."""
    edits,problems=[],[];characters=set(language.get('characters',''))|set(language.get('stand_ins',{}))
    known={key:(offset,size,*old) for offset,size,key,*old in source['fields']}
    for key in sorted(set(rows)-set(known)):problems.append((f'{name}|{key}','no such text in the game'))
    for key,(offset,size,*encoding) in sorted(known.items(),key=lambda item:item[1]):
        if key not in rows:continue
        old=original[offset:offset+size].decode(encoding[0] if encoding else 'utf-8');new=trim(rows[key],old)
        problems+=[(f'{name}|{key}',why) for why in check(new,old,source['tables'][key.rsplit('|',1)[0]],characters,key)]
        for letter,code in language.get('stand_ins',{}).items():new=new.replace(letter,code)
        if new==old:continue
        if key in source.get('parts',{}):
            try:edits+=part_edits(original,offset,size,new,source['parts'][key])
            except ValueError as error:problems.append((f'{name}|{key}',str(error)))
        else:edits.append((offset,size,new.encode('utf-8')))
    return edits,problems


def part_edits(original,offset,size,text,parts):
    """A text the game shows in parts, each by its own byte length and place: [length offset, place offset, start, stop].

    Every part starts with a command, so the same commands in the translation show where it is cut.
    """
    number=lambda at:struct.unpack_from('<I',original,at)[0];first=number(parts[0][1]);old=original[offset:offset+size]
    if parts[0][2]!=offset or parts[-1][3]!=offset+size or any(a[3]!=b[2] for a,b in zip(parts,parts[1:])) or any(
            number(length)!=stop-start or number(place)-first!=start-offset for length,place,start,stop in parts):raise ValueError('its parts are not where the game has them')
    # The commands are looked for in bytes: a damaged original part may not be readable text.
    marks=[m.start() for m in COMMAND.finditer(old)];data=text.encode('utf-8');found=[m for m in COMMAND.finditer(data)]
    if [m[0] for m in found]!=[m[0] for m in COMMAND.finditer(old)] or any(start-offset not in marks for _,_,start,_ in parts):raise ValueError('other commands than the original, so its parts cannot be told apart')
    cuts=[found[marks.index(start-offset)].start() for _,_,start,_ in parts]+[len(data)]
    if cuts[0]:raise ValueError('text before its first part')
    edits=[];place=first
    for (length,at,start,stop),a,b in zip(parts,cuts,cuts[1:]):
        new=data[a:b].rstrip(b' ');edits+=[(length,4,struct.pack('<I',len(new))),(at,4,struct.pack('<I',place)),(start,stop-start,new)];place+=len(new)
    return edits


def settle(original,edits,lengths):
    """Pad each counted chunk to words and rewrite its count: [count offset, start, end]."""
    result=[];edits=sorted(edits,key=lambda e:e[:2]);end=0
    for offset,removed,data in edits:
        if offset<end or offset+removed>len(original):raise ValueError('Overlapping edits')
        end=offset+removed
    for at,start,stop in lengths:
        inside=[e for e in edits if start<=e[0] and e[0]+e[1]<=stop]
        change=sum(len(e[2])-e[1] for e in inside)
        if not change:continue
        if (stop-start)%4 or struct.unpack_from('<I',original,at)[0]*4!=stop-start:raise ValueError('Unexpected chunk length')
        size=stop-start+change;pad=-size%4
        result.append((at,4,struct.pack('<I',(size+pad)//4)))
        if pad:
            last=inside[-1]
            if last[0]+last[1]==stop:edits[edits.index(last)]=(last[0],last[1],last[2]+bytes(pad))
            else:result.append((stop,0,bytes(pad)))
    return sorted(edits+result,key=lambda e:e[:2])


@contextmanager
def _disc(path):
    """The image as a stream; a compressed copy is the same disc."""
    with open(path,'rb') as stream:
        if stream.read(4) not in (b'CISO',b'ZISO'):
            yield stream;return
    from image_source import open_image
    with open_image(path) as image:yield _Logical(image)


class _Logical:
    def __init__(self,image):self.image,self.at=image,0
    def seek(self,at):self.at=at
    def read(self,size):
        size=max(0,min(size,self.image.size-self.at));data=self.image.read(self.at,size);self.at+=size;return data


def _one(job):
    image,path,name,source,rows,asset,language=job
    with _disc(image) as stream:
        reader,size=disc_reader(stream,path);archive=Cpk(reader,size)
        if name not in archive.members:return name,None,[(name,'not in the archive')]
        original=unpack(archive.stored(name))
        for guard in [x['sha256'] for x in (source if rows else None,asset) if x]:
            if hashlib.sha256(original).hexdigest()!=guard:return name,None,[(name,'made for another original file')]
        # An asset layer says what its edits must make: a stale or damaged one never reaches a pack.
        for layer,made,result in asset['made'] if asset else []:
            try:right=hashlib.sha256(apply(original,sorted(made,key=lambda e:e[:2]))).hexdigest()==result
            except ArchiveError:right=False
            if not right:return name,None,[(name,f'the edits in {layer} do not make the picture they were written for')]
        edits,problems=text_edits(name,original,source,rows,language) if rows else ([],[])
        try:edits=settle(original,edits+(asset['edits'] if asset else []),source['lengths'] if rows else [])
        except ValueError as error:problems.append((name,str(error)))
        edits=[e for e in edits if original[e[0]:e[0]+e[1]]!=e[2]]
        if problems or not edits:return name,None,problems
        return name,write_pack('00'*32,archive,{name:edits})[44:],[]


def compile_language(root,language,image,workers=3):
    """The pack for one language as bytes, or Refused with every broken rule."""
    settings=catalog(root);fields=read(root,'fields.json')['files'];stack=layers(root,language);texts,assets=merge(stack)
    lost=[(name,'no fields for this file') for name in texts if name not in fields]
    lost+=[(name,'fields this compiler does not know: '+', '.join(sorted(extra))) for name,row in fields.items() if (extra:=set(row)-{'sha256','lengths','tables','fields','parts'})]
    if lost:raise Refused(lost)
    path=settings['archive']['path'].removeprefix('disc0:/');names=sorted({n for n,rows in texts.items() if rows}|set(assets))
    jobs=[(str(image),path,name,fields.get(name),texts.get(name),assets.get(name),{k:v for k,v in stack[0][1].items() if k in ('characters','stand_ins')}) for name in names]
    if workers>1 and len(jobs)>8:
        with ProcessPoolExecutor(workers) as pool:rows=list(pool.map(_one,jobs,chunksize=8))
    else:rows=[_one(job) for job in jobs]
    problems=[p for _,_,found in rows for p in found]
    if problems:raise Refused(problems)
    parts=[(name.encode('utf-8'),data) for name,data,_ in rows if data]
    if not parts:raise ValueError('The language changes nothing')
    pack=b'PSPARC01'+bytes.fromhex(settings['image'])+struct.pack('<I',len(parts))+b''.join(data for _,data in sorted(parts))
    if len(pack)>LIMIT:raise ValueError('The language pack passes 64 MiB')
    read_pack(pack)
    return pack


def source_key(root,settings):
    """Everything a pack is made from, so an unchanged one is not made again."""
    state=hashlib.sha256()
    names={'catalog.json','fields.json'}
    for row in settings['languages']:names|={name+'.json' for name,_ in layers(root,row['id'])}
    here=Path(__file__).resolve().parent
    for path in [*(Path(root)/n for n in sorted(names)),*sorted((Path(root)/'notices').glob('*.txt')),here/'pspllr_archive.py',here/'pspllr_localization.py']:
        state.update(path.name.encode()+b'\0'+hashlib.sha256(path.read_bytes()).digest())
    return state.hexdigest()


def emit(title,image,cache,descriptor):
    """Compile all languages of a title into cache; returns their folder or None."""
    import shutil,tempfile,tomllib
    if title is None:return None
    title=Path(title).absolute();relative=tomllib.loads(title.read_text(encoding='utf-8'))['launcher'].get('localization')
    if not relative:return None
    root=title.parent/relative;settings=catalog(root)
    if settings['image']!=descriptor['input']['sha256']:raise ValueError('The localization is for another image')
    output=Path(cache)/'localization'/source_key(root,settings)
    if (output/'catalog.json').is_file():return output
    # A refused language stops the build here, before anything is written.
    packs={row['id']:compile_language(root,row['id'],image) for row in settings['languages']}
    output.parent.mkdir(parents=True,exist_ok=True);work=Path(tempfile.mkdtemp(dir=output.parent))
    rows=[]
    for row in settings['languages']:
        pack=packs[row['id']];(work/(row['id']+'.pack')).write_bytes(pack)
        rows.append(dict(row,sha256=hashlib.sha256(pack).hexdigest(),members=len(read_pack(pack)[1])))
    if (root/'notices').is_dir():
        for path in sorted((root/'notices').glob('*.txt')):
            (work/'notices').mkdir(exist_ok=True);(work/'notices'/path.name).write_bytes(source_file(root/'notices',path.name,1<<20))
    (work/'catalog.json').write_text(json.dumps(dict(schema=PACKED,target=descriptor['target'],image=settings['image'],
        archive=settings['archive'],languages=rows),indent=2)+'\n',encoding='utf-8')
    if output.exists():shutil.rmtree(output)
    work.rename(output)
    return output


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path);parser.add_argument('image',type=Path);parser.add_argument('language');parser.add_argument('output',type=Path)
    args=parser.parse_args()
    try:pack=compile_language(args.source,args.language,args.image)
    except Refused as error:print(error,file=sys.stderr);return 1
    args.output.write_bytes(pack);print(len(pack),'bytes',len(read_pack(pack)[1]),'files',hashlib.sha256(pack).hexdigest())
    return 0


if __name__=='__main__':sys.exit(main())
