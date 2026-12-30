# SPDX-License-Identifier: GPL-3.0-only
"""Edited members of a CPK archive, presented without changing the disc.

This is the build-time reader and the reference for Core/PspllrArchive.h: both
turn the same original archive and the same pack into the same bytes.

A pack names members, the SHA-256 of each one's original bytes and the byte
ranges to replace in its unpacked form. The archive the game sees keeps every
original byte in place. Its index rows for edited members point past the end of
the original file, where the edited bytes stand unpacked.
"""
from bisect import bisect_right
import hashlib
import struct

MAGIC=b'PSPARC01'
SECTOR=2048
LIMIT=0x7fffffff
KEY=0x655f
WIDTH={0:1,1:1,2:2,3:2,4:4,5:4,6:8,7:8,8:4,10:4,11:8}
TOC_SEED=0xdeadbeef


class ArchiveError(ValueError):
    pass


def need(condition,message):
    if not condition:raise ArchiveError(message)


def checksum(data,seed=None):
    """The archive library's sum. A file starts from its length, the index from a constant."""
    h=len(data) if seed is None else seed
    for byte in data:h=(h*769+byte)&0xffffffff
    return ~h&0xffffffff if h else 0xfffffffe


def unpack(data):
    """CRILAYLA: 256 plain bytes, then a bit stream read from the end backwards."""
    if data[:8]!=b'CRILAYLA':return bytes(data)
    need(len(data)>=16,'Short packed member')
    size,at=struct.unpack_from('<II',data,8)
    need(16+at+256<=len(data) and size<=LIMIT,'Invalid packed member')
    source=data[16:16+at];plain=data[16+at:16+at+256];out=bytearray(size);to=size;pool=left=0
    def refill():
        # Sixteen bytes at a time; past the start of the stream there is nothing.
        nonlocal at,pool,left
        n=min(16,at)
        if n:pool=pool<<8*n|int.from_bytes(source[at-n:at][::-1],'big');at-=n;left+=8*n
    while to:
        if left<32:refill()
        need(left>=9,'Truncated packed member')
        left-=1
        if not pool>>left&1:left-=8;to-=1;out[to]=pool>>left&255
        else:
            need(left>=15,'Truncated packed member')
            left-=13;distance=(pool>>left&8191)+3;length=3
            for n in (2,3,5):
                if left<n:refill();need(left>=n,'Truncated packed member')
                left-=n;step=pool>>left&(1<<n)-1;length+=step
                if step!=(1<<n)-1:break
            else:
                while True:
                    if left<8:refill();need(left>=8,'Truncated packed member')
                    left-=8;step=pool>>left&255;length+=step
                    if step!=255:break
            need(length<=to and to-1+distance<size,'Invalid packed reference')
            if distance>=length:out[to-length:to]=out[to-length+distance:to+distance]
            else:
                for i in range(to-1,to-length-1,-1):out[i]=out[i+distance]
            to-=length
        pool&=(1<<left)-1
    return bytes(plain)+bytes(out)


def _cipher(data):
    key=KEY;out=bytearray(len(data))
    for i,byte in enumerate(data):out[i]=byte^key&255;key=key*0x4115&0xffffffff
    return bytes(out)


class Table:
    """One @UTF table, big-endian, with its fixed-width cells writable in place."""
    def __init__(self,data):
        self.masked=data[:4]!=b'@UTF'
        self.data=bytearray(_cipher(data) if self.masked else data)
        need(len(self.data)>=32 and self.data[:4]==b'@UTF','Unknown archive table')
        size,rows,strings,blobs,_,columns,width,count=struct.unpack_from('>IIIIIHHI',self.data,4)
        need(size+8<=len(self.data) and rows+width*count<=size,'Invalid archive table')
        self.rows=rows+8;self.strings=strings+8;self.width=width;self.count=count;self.columns={}
        at=32;cell=0
        for _ in range(columns):
            need(at+5<=len(self.data),'Truncated archive table')
            flags,name=struct.unpack_from('>BI',self.data,at);at+=5;kind=flags&15
            need(kind in WIDTH and flags&0xf0 in (0x10,0x30,0x50),'Unknown archive column')
            place=None
            if flags&0xf0==0x30:place=(at,False);at+=WIDTH[kind]
            elif flags&0xf0==0x50:place=(cell,True);cell+=WIDTH[kind]
            self.columns[self.text(name)]=(kind,place)
        need(cell<=width,'Invalid archive row')

    def text(self,offset):
        start=self.strings+offset;end=self.data.find(b'\0',start)
        need(start<=len(self.data) and end>=0,'Invalid archive string')
        return bytes(self.data[start:end]).decode('cp932')

    def place(self,name,row=0):
        need(name in self.columns,'Missing archive column: '+name)
        kind,place=self.columns[name]
        if place is None:return kind,None,False
        need(0<=row<self.count,'Invalid archive row')
        return kind,place[0]+(self.rows+row*self.width if place[1] else 0),place[1]

    def get(self,name,row=0):
        kind,at,_=self.place(name,row)
        if at is None:return None
        if kind==10:return self.text(struct.unpack_from('>I',self.data,at)[0])
        need(kind<8,'Unexpected archive column type')
        return int.from_bytes(self.data[at:at+WIDTH[kind]],'big')

    def set(self,name,row,value):
        kind,at,own=self.place(name,row)
        need(at is not None and own and kind<8,'Archive column cannot change: '+name)
        need(0<=value<1<<8*WIDTH[kind],'Archive value does not fit: '+name)
        self.data[at:at+WIDTH[kind]]=value.to_bytes(WIDTH[kind],'big')

    def bytes(self):
        return _cipher(self.data) if self.masked else bytes(self.data)


def table_at(read,size,at,magic):
    head=read(at,16)
    need(len(head)==16 and head[:4]==magic,'Unknown archive chunk')
    length=struct.unpack_from('<Q',head,8)[0]
    need(length<=64<<20 and at+16+length<=size,'Invalid archive chunk')
    return Table(read(at+16,length))


class Cpk:
    """The index of an archive reached through read(offset, size)."""
    def __init__(self,read,size):
        self.read,self.size=read,size
        self.header=table_at(read,size,0,b'CPK ')
        self.toc_at=self.header.get('TocOffset');content=self.header.get('ContentOffset')
        need(self.toc_at and content,'The archive has no name index')
        self.toc=table_at(read,size,self.toc_at,b'TOC ')
        self.base=min(self.toc_at,content);self.members={}
        for row in range(self.toc.count):
            folder=self.toc.get('DirName',row);name=self.toc.get('FileName',row)
            name=folder+'/'+name if folder else name
            need(name not in self.members,'Duplicate archive member')
            self.members[name]=row

    def stored(self,name):
        row=self.members[name];at=self.base+self.toc.get('FileOffset',row);size=self.toc.get('FileSize',row)
        need(at+size<=self.size,'Member outside the archive')
        data=self.read(at,size);need(len(data)==size,'Short archive read')
        return data


def disc_reader(stream,path):
    """(read, size) for a file on an ISO 9660 image, by its path on the disc."""
    stream.seek(16*SECTOR);volume=stream.read(SECTOR)
    need(volume[:6]==b'\1CD001','Not a disc image')
    at,size=struct.unpack_from('<I',volume,158)[0],struct.unpack_from('<I',volume,166)[0];folder=True
    for part in path.split('/'):
        need(folder and size<=16<<20,'Not on the disc: '+path)
        stream.seek(at*SECTOR);data=stream.read(size);o=0;found=None
        while o<size:
            length=data[o]
            if not length:o=(o//SECTOR+1)*SECTOR;continue
            name=data[o+33:o+33+data[o+32]].split(b';')[0]
            if name.lower()==part.lower().encode():
                need(found is None,'Ambiguous disc path')
                found=(struct.unpack_from('<I',data,o+2)[0],struct.unpack_from('<I',data,o+10)[0],bool(data[o+25]&2))
            o+=length
        need(found is not None,'Not on the disc: '+path)
        at,size,folder=found
    need(not folder,'Not a file: '+path)
    def read(offset,length):
        stream.seek(at*SECTOR+offset);return stream.read(max(0,min(length,size-offset)))
    return read,size


def apply(original,edits):
    out=bytearray();at=0
    for offset,removed,data in edits:
        need(at<=offset and offset+removed<=len(original),'Edit outside its member')
        out+=original[at:offset]+data;at=offset+removed
    return bytes(out+original[at:])


def sha(data):
    return hashlib.sha256(data).digest()


def write_pack(image,archive,changes):
    """changes: member name to sorted [(offset, removed, bytes)] in its unpacked form."""
    out=bytearray(MAGIC+bytes.fromhex(image)+struct.pack('<I',len(changes)))
    for name,edits in sorted(changes.items()):
        need(name.isascii(),'Member names must be ASCII: '+name) # the engine compares their bytes
        need(name in archive.members,'Not in the archive: '+name)
        stored=archive.stored(name);original=unpack(stored);result=apply(original,edits)
        need(result and result!=original,'No change to '+name)
        path=name.encode('utf-8')
        out+=struct.pack('<I',len(path))+path+struct.pack('<I',len(stored))+sha(stored)
        out+=struct.pack('<I',len(result))+sha(result)+struct.pack('<I',len(edits))
        for offset,removed,data in edits:out+=struct.pack('<III',offset,removed,len(data))+data
    return bytes(out)


def read_pack(data):
    at=0
    def take(n):
        nonlocal at
        need(n<=len(data)-at,'Truncated archive pack')
        at+=n;return data[at-n:at]
    def number():return struct.unpack('<I',take(4))[0]
    need(take(8)==MAGIC,'Unknown archive pack')
    image=take(32).hex();members={}
    for _ in range(number()):
        name=take(number()).decode('utf-8');need(name and name not in members,'Invalid archive pack member')
        row=dict(stored_size=number(),stored_sha=take(32),result_size=number(),result_sha=take(32),edits=[]);end=0
        for _ in range(number()):
            offset,removed,length=number(),number(),number()
            need(offset>=end,'Overlapping edits');end=offset+removed
            row['edits'].append((offset,removed,take(length)))
        members[name]=row
    need(at==len(data),'Trailing archive pack data')
    return image,members


class View:
    """The archive as the game reads it. A member whose guard fails keeps its original row."""
    def __init__(self,read,size,pack):
        self.source,self.base_size=read,size;self.faults=[];self.members={}
        archive=Cpk(read,size)
        ends=self.size=(size+SECTOR-1)//SECTOR*SECTOR
        packed=unpacked=0
        for name,wanted in sorted(pack.items()):
            try:
                need(name in archive.members,'not in the archive')
                row=archive.members[name];stored=archive.stored(name)
                need(len(stored)==wanted['stored_size'] and sha(stored)==wanted['stored_sha'],'original bytes differ')
                original=unpack(stored)
                need(len(original)==archive.toc.get('ExtractSize',row),'unpacked size differs')
                result=apply(original,wanted['edits'])
                need(len(result)==wanted['result_size'] and sha(result)==wanted['result_sha'],'edited bytes differ')
                need(ends+len(result)<=LIMIT,'archive would pass 2 GiB')
            except ArchiveError as error:
                self.faults.append((name,str(error)));continue
            for column,value in (('FileSize',len(result)),('ExtractSize',len(result)),('FileOffset',ends-archive.base)):
                archive.toc.set(column,row,value)
            if archive.toc.columns.get('CRC',(0,None))[1]:archive.toc.set('CRC',row,checksum(result))
            packed+=len(result)-len(stored);unpacked+=len(result)-len(original)
            self.members[name]=(ends,result);ends=self.size=(ends+len(result)+SECTOR-1)//SECTOR*SECTOR
        self.patches=[]
        if self.members:
            toc=archive.toc.bytes();header=archive.header
            header.set('ContentSize',0,self.size-header.get('ContentOffset'))
            for column,change in (('EnabledPackedSize',packed),('EnabledDataSize',unpacked)):
                if header.columns.get(column,(0,None))[1]:header.set(column,0,max(0,header.get(column)+change))
            if header.columns.get('TocCrc',(0,None))[1]:header.set('TocCrc',0,checksum(toc,TOC_SEED))
            self.patches=[(16,header.bytes()),(archive.toc_at+16,toc)]
        else:self.size=size
        self.order=sorted((at,data) for at,data in self.members.values());self.starts=[at for at,_ in self.order]

    def read(self,at,length):
        length=max(0,min(length,self.size-at));out=bytearray(length)
        if at<self.base_size:
            data=self.source(at,min(length,self.base_size-at));out[:len(data)]=data
        for start,data in self.patches:self._lay(out,at,start,data)
        for start,data in self.order[max(0,bisect_right(self.starts,at)-1):bisect_right(self.starts,at+length)]:self._lay(out,at,start,data)
        return bytes(out)

    @staticmethod
    def _lay(out,at,start,data):
        begin,end=max(at,start),min(at+len(out),start+len(data))
        if begin<end:out[begin-at:end-at]=data[begin-start:end-start]
