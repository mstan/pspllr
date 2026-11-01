#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Freeze persistent files from a terminal agent-created XMB test profile.

This copies files into a fresh fixture, never a save state or running kernel.
Source profiles are read-only. Owner profiles and live sessions are rejected.
"""
import ctypes
import json
from pathlib import Path

from xmb_foundation import pin

ROOTS=('nand/flash1','memstick','appdata','localappdata','home')
MAX_FILES=4096
MAX_BYTES=128*1024*1024


def process_live(pid):
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.OpenProcess.argtypes=[ctypes.c_ulong,ctypes.c_int,ctypes.c_ulong]
    kernel.OpenProcess.restype=ctypes.c_void_p
    kernel.WaitForSingleObject.argtypes=[ctypes.c_void_p,ctypes.c_ulong]
    kernel.CloseHandle.argtypes=[ctypes.c_void_p]
    handle=kernel.OpenProcess(0x00100000,False,pid)
    if not handle:
        error=ctypes.get_last_error()
        if error==87:return False  # PID does not exist.
        raise ctypes.WinError(error)
    try:
        state=kernel.WaitForSingleObject(handle,0)
        if state==258:return True
        if state==0:return False
        raise ValueError('Cannot verify seed process termination')
    finally:kernel.CloseHandle(handle)


def freeze_seed(receipt,build,foundation):
    receipt=Path(receipt).resolve(strict=True)
    data=json.loads(receipt.read_bytes());root=receipt.parent
    if (data.get('schema')!='psprecomp.xmb-debug-session.v1' or data.get('status')!='captured' or
        data.get('muted') is not True or not (data.get('headless') is True or
            (data.get('headless') is False and data.get('unattended_window') is True)) or
        data.get('games_hardware_or_owner_profile_used') is not False or
        data.get('native_terminated_by_harness') is not True or
        type(data.get('native_exit_code')) is not int or data.get('server_exit_code')!=0):
        raise ValueError('Seed must be a terminal isolated agent-created XMB session')
    if data.get('build')!=build or data.get('foundation')!=foundation:
        raise ValueError('Seed build/foundation differs; preserve this comparison identity')
    pid=data.get('native_pid')
    if type(pid) is not int or not 1<=pid<=0xffffffff or process_live(pid):
        raise ValueError('Seed native process is live or has invalid identity')
    directories=[];files=[];total=0
    def checked_path(path):
        if path.lstat().st_file_attributes&0x400 or path.name=='.git':
            raise ValueError('Seed contains a reparse point or nested repository')
    checked_path(root)
    for relative in ROOTS:
        path=root/relative
        if not path.exists():continue
        # Check every component before descending, including nand itself.
        current=root
        for component in Path(relative).parts:
            current=current/component;checked_path(current)
        if not path.is_dir():raise ValueError('Persistent seed root is not a directory')
        stack=[(path,0)]
        while stack:
            directory,depth=stack.pop()
            if depth>12 or len(directories)>=4096:
                raise ValueError('Persistent seed directory tree exceeds fixture bound')
            directories.append(str(directory.relative_to(root)))
            for child in sorted(directory.iterdir()):
                checked_path(child)
                if child.is_dir():stack.append((child,depth+1));continue
                if not child.is_file():raise ValueError('Unexpected persistent seed object')
                total+=child.stat().st_size
                if total>MAX_BYTES or len(files)>=MAX_FILES:
                    raise ValueError('Persistent seed exceeds bounded fixture storage')
                files.append({'relative':str(child.relative_to(root)),'source':pin(child)})
    return {'receipt':pin(receipt),'root':str(root),'directories':directories,'files':files,
            'bytes':total,'roots':list(ROOTS),'save_state_or_guest_memory_used':False,
            'scope':'Same-build fresh process with prior private persistent files; temporary files and capture/debug outputs excluded'}
