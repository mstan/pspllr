# SPDX-License-Identifier: MIT
"""Preserve recorded host-file timestamps as explicit comparison inputs."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path

from xmb_foundation import checked,pin,write


class FileTime(ctypes.Structure):
    _fields_=[('low',wintypes.DWORD),('high',wintypes.DWORD)]


def times(path,values=None):
    k=ctypes.windll.kernel32
    k.CreateFileW.argtypes=[wintypes.LPCWSTR,wintypes.DWORD,wintypes.DWORD,ctypes.c_void_p,wintypes.DWORD,wintypes.DWORD,wintypes.HANDLE]
    k.CreateFileW.restype=wintypes.HANDLE
    k.GetFileTime.argtypes=[wintypes.HANDLE,*[ctypes.POINTER(FileTime)]*3]
    k.SetFileTime.argtypes=k.GetFileTime.argtypes
    k.CloseHandle.argtypes=[wintypes.HANDLE]
    handle=k.CreateFileW(str(path),0x180 if values is not None else 0x80,7,None,3,0x02000000,None)
    if handle in (None,ctypes.c_void_p(-1).value):raise ctypes.WinError()
    fields=[FileTime() for _ in range(3)]
    try:
        if values is not None:
            if len(values)!=3 or any(type(v) is not int or not 0<v<2**63 for v in values):raise ValueError('Invalid file metadata')
            for field,value in zip(fields,values):field.low=value&0xffffffff;field.high=value>>32
            if not k.SetFileTime(handle,*[ctypes.byref(f) for f in fields]):raise ctypes.WinError()
        if not k.GetFileTime(handle,*[ctypes.byref(f) for f in fields]):raise ctypes.WinError()
        result=[f.low|(f.high<<32) for f in fields]
        if values is not None and values!=result:raise ValueError('Filesystem did not retain paired metadata')
        return result
    finally:k.CloseHandle(handle)


def prepare(out,copies,foundation,from_profile=None,input_path=None):
    if from_profile is None and input_path is None:return None
    paths={str(relative):False for _,relative,_ in copies}
    for _,relative,_ in copies:
        for parent in relative.parents:
            if str(parent)!='.':paths[str(parent)]=True
    if from_profile:
        source=json.loads(from_profile.read_bytes())
        if source.get('status')!='captured' or source.get('foundation')!=foundation:raise ValueError('Different recorded filesystem inputs')
        pending=[(Path('memstick'),0)]
        while pending:
            relative,depth=pending.pop();directory=from_profile.resolve().parent/relative
            if not directory.is_dir():raise ValueError('Missing recorded Memory Stick directory')
            paths[str(relative)]=True
            if sum(n.startswith('memstick') for n in paths)>128:raise ValueError('Memory Stick directory bound exceeded')
            for entry in os.scandir(directory):
                if entry.is_symlink() or not entry.is_dir(follow_symlinks=False):
                    raise ValueError('Only an empty recorded Memory Stick directory tree is supported')
                if depth>=4:raise ValueError('Memory Stick directory depth exceeded')
                pending.append((relative/entry.name,depth+1))
        items=[]
        for name,directory in sorted(paths.items()):
            original=from_profile.resolve().parent/name
            if original.is_dir()!=directory or not original.exists():raise ValueError('Recorded input path missing')
            items.append({'relative':name,'directory':directory,'times':times(original)})
        record={'schema':'psprecomp.xmb-input-metadata.v1','recorded_from':pin(from_profile),'items':items,
            'meaning':'observed private fixture creation/access/write timestamps; external inputs, not PSP reset seeds'}
    else:
        record=json.loads(input_path.read_bytes())
        if record.get('schema')!='psprecomp.xmb-input-metadata.v1':raise ValueError('Invalid filesystem input metadata')
        src=record['recorded_from'];checked(Path(src['path']),src['sha256'])
        extra=[i for i in record['items'] if Path(i['relative']).parts[0]=='memstick']
        if len(extra)>128:raise ValueError('Memory Stick directory bound exceeded')
        for item in extra:
            rel=Path(item['relative'])
            if not item['directory'] or rel.is_absolute() or '..' in rel.parts or len(rel.parts)>5:
                raise ValueError('Invalid empty Memory Stick directory input')
            paths[str(rel)]=True
        if {i['relative']:i['directory'] for i in record['items']}!=paths or len(record['items'])!=len(paths):
            raise ValueError('Incomplete or duplicated filesystem input metadata')
    for item in sorted(record['items'],key=lambda i:(i['directory'],-len(Path(i['relative']).parts))):
        if item['directory']:
            target=(out/item['relative']).resolve()
            if out not in target.parents:raise ValueError('Directory input outside fresh fixture')
            target.mkdir(parents=True,exist_ok=True)
        path=(out/item['relative']).resolve(strict=True)
        if out not in path.parents:raise ValueError('Metadata target outside owned fresh fixture')
        times(path,item['times'])
    path=out/'input-metadata.json';write(path,record);return pin(path)
