# SPDX-License-Identifier: GPL-3.0-only
"""Specialize the reached main-RAM code guard, retaining live word checks.

The predicate comes from PPSSPP Core/MemMap.h (GPL-2.0-or-later). Other
addresses and Media Engine spaces retain the original general validator.
"""
from pathlib import Path

from xmb_native_leaf import replace_once

POLICY = 'main-ram-code-guard-v1'
HEADER = 'Core/MemMap.h'
AOT = 'Core/MIPS/NativeXmbAot.inl'
MAIN_DELEGATE = '''inline bool AddressSpace::IsValid4AlignedAddress(u32 address) const {
	return edramSize ? IsValidMENAlignedAddress<4>(address, edramSize) : Memory::IsValid4AlignedAddress(address);
}'''
RAM_PREDICATE = '''inline bool IsValid4AlignedAddress(const u32 address) {
	if ((address & 0x3E000003) == 0x08000000) {
		return true;'''
OLD = '    if (!mips->space->IsValid4AlignedAddress(pc) || mips->space->ReadUnchecked_U32(pc) != word) { ++codeMisses; return false; }'
NEW = '''    // This is the original main-space validator's first RAM predicate.
    // Every other address/space keeps that validator; code is still read live.
    const bool mainRam4 = !mips->space->IsMediaEngine() && (pc & 0x3E000003u) == 0x08000000u;
    if ((!mainRam4 && !mips->space->IsValid4AlignedAddress(pc)) || mips->space->ReadUnchecked_U32(pc) != word) { ++codeMisses; return false; }'''


def apply(files, root):
    files = dict(files)
    header = files[HEADER].decode() if HEADER in files else (Path(root) / HEADER).read_text(encoding='utf-8')
    if header.count(MAIN_DELEGATE) != 1 or header.count(RAM_PREDICATE) != 1:
        raise ValueError('Code guard requires the original main-space and RAM validation predicates')
    files[AOT] = replace_once(files[AOT].decode(), OLD, NEW).encode()
    # Freeze the unchanged source of the predicate along with the generated CPU.
    files[HEADER] = header.encode()
    return files
