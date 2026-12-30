# SPDX-License-Identifier: GPL-3.0-only
"""A made-up disc image with a made-up CPK archive, for the localization tests. No game data."""
import struct

from pspllr_archive import SECTOR,TOC_SEED,WIDTH,checksum


def table(name,columns,rows):
    """@UTF bytes. columns: [(name, kind, own row cells?)]; a shared cell takes the first row's value."""
    strings=bytearray(b'<NULL>\0')
    def text(value):
        at=strings.find(value.encode()+b'\0')
        if at<0:at=len(strings);strings.extend(value.encode()+b'\0')
        return at
    def cell(kind,value):return struct.pack('>I',text(value)) if kind==10 else value.to_bytes(WIDTH[kind],'big')
    title=text(name);head=b''
    for i,(column,kind,own) in enumerate(columns):
        head+=struct.pack('>BI',(0x50 if own else 0x30)|kind,text(column))+(b'' if own else cell(kind,rows[0][i]))
    body=b''.join(cell(kind,row[i]) for row in rows for i,(_,kind,own) in enumerate(columns) if own)
    width=sum(WIDTH[kind] for _,kind,own in columns if own);at=24+len(head);words=at+len(body);end=words+len(strings);end+=-end%8
    data=struct.pack('>IIIIIHHI',end,at,words,end,title,len(columns),width,len(rows))+head+body+bytes(strings)
    return b'@UTF'+data+bytes(end+4-len(data))


def masked(data):
    key=0x655f;out=bytearray()
    for byte in data:out.append(byte^key&255);key=key*0x4115&0xffffffff
    return bytes(out)


def chunk(magic,data,mask=False):
    return magic+struct.pack('<IQ',0 if mask else 0xff,len(data))+(masked(data) if mask else data)


def pack(data,runs=False):
    """CRILAYLA with plain bytes; runs: a run of one byte becomes references, so the decoder's other half works too."""
    bits=[];body=data[256:];to=len(body)
    while to:
        n=0
        if runs and to<len(body):
            while n<to and n<700 and to-1-n+3<len(body) and body[to-1-n]==body[to-1-n+3]:n+=1
        if n<3:bits.append('0'+format(body[to-1],'08b'));to-=1;continue
        rest=n-3;code='1'+format(0,'013b')
        for width in (2,3,5):
            step=min(rest,(1<<width)-1);code+=format(step,f'0{width}b');rest-=step
            if step!=(1<<width)-1:break
        else:
            while True:
                step=min(rest,255);code+=format(step,'08b');rest-=step
                if step!=255:break
        bits.append(code);to-=n
    line=''.join(bits);line+='0'*(-len(line)%8);line=int(line,2).to_bytes(len(line)//8,'big') if line else b'';line=line[::-1]
    return b'CRILAYLA'+struct.pack('<II',len(body),len(line))+line+data[:256]


def archive(members,mask=False,sums=True):
    """members: [(path, bytes, packed?)]. Returns the archive's bytes."""
    stored=[(name,pack(data,True) if packed else data,len(data)) for name,data,packed in members];content=3*SECTOR;at=content;rows=[];body=bytearray()
    for name,data,size in stored:
        folder,_,file=name.rpartition('/');rows.append([folder,file,len(data),size,content+len(body)-SECTOR,checksum(data)])
        body+=data+bytes(-len(data)%SECTOR)
    toc=table('CpkTocInfo',[('DirName',10,True),('FileName',10,True),('FileSize',4,True),('ExtractSize',4,True),('FileOffset',6,True)]+([('CRC',4,True)] if sums else []),[r if sums else r[:5] for r in rows])
    assert len(toc)+16<=2*SECTOR
    head=[('ContentOffset',6,True,content),('ContentSize',6,True,len(body)),('TocOffset',6,True,SECTOR),('TocSize',6,True,len(toc)+16),('EnabledPackedSize',6,True,sum(len(d) for _,d,_ in stored)),('EnabledDataSize',6,True,sum(s for _,_,s in stored)),('Files',4,True,len(rows)),('Align',2,True,SECTOR)]
    if sums:head.append(('TocCrc',4,True,checksum(toc,TOC_SEED)))
    header=table('CpkHeader',[(n,k,o) for n,k,o,_ in head],[[v for *_,v in head]])
    first=chunk(b'CPK ',header,mask);second=chunk(b'TOC ',toc,mask)
    assert len(first)<=SECTOR
    return first+bytes(SECTOR-len(first))+second+bytes(2*SECTOR-len(second))+bytes(body)


def disc(files):
    """An ISO 9660 image. files: {path: bytes}."""
    folders={'':{}}
    for path,data in files.items():
        parts=path.split('/')
        for i in range(1,len(parts)):folders.setdefault('/'.join(parts[:i]),{});folders['/'.join(parts[:i-1])][parts[i-1]]=None
        folders['/'.join(parts[:-1])][parts[-1]]=data
    where={name:18+i for i,name in enumerate(folders)};at=18+len(folders);body=[]
    def record(name,sector,size,folder):
        name=name if type(name) is bytes else name.encode()+(b'' if folder else b';1');n=33+len(name);n+=n%2
        return (bytes([n,0])+struct.pack('<I',sector)+struct.pack('>I',sector)+struct.pack('<I',size)+struct.pack('>I',size)+bytes(7)+bytes([2 if folder else 0,0,0])+struct.pack('<HH',1,256)+bytes([len(name)])+name).ljust(n,b'\0')
    listing=[]
    for folder,items in folders.items():
        parent=folder.rpartition('/')[0];data=record(b'\0',where[folder],SECTOR,True)+record(b'\1',where[parent],SECTOR,True)
        for name,value in sorted(items.items()):
            if value is None:data+=record(name,where[(folder+'/'+name).lstrip('/')],SECTOR,True)
            else:data+=record(name,at,len(value),False);body.append(value+bytes(-len(value)%SECTOR));at+=len(body[-1])//SECTOR
        assert len(data)<=SECTOR
        listing.append(data.ljust(SECTOR,b'\0'))
    volume=bytearray(SECTOR);volume[:7]=b'\1CD001\1';volume[156:190]=record(b'\0',18,SECTOR,True)[:34];struct.pack_into('<I',volume,80,at)
    end=bytearray(SECTOR);end[:7]=b'\xffCD001\1'
    return bytes(16*SECTOR)+bytes(volume)+bytes(end)+b''.join(listing)+b''.join(body)
