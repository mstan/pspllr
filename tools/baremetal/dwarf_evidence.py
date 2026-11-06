#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read explicitly relocated debug evidence without changing original ELF bytes."""
import hashlib
from io import BytesIO
import struct

from elftools.elf.elffile import ELFFile
from elftools.dwarf.descriptions import describe_form_class


def member_offset(attribute):
    if isinstance(attribute.value,int):return attribute.value
    encoded=attribute.value
    # Both constant offsets emitted by the sampled SDK and plus-uconst member
    # offsets are supported. Other expressions remain unqualified.
    if not encoded or encoded[0] not in (0x10,0x23):return None
    value=shift=0
    for index,byte in enumerate(encoded[1:],1):
        value|=(byte&127)<<shift
        if not byte&128:return value if index==len(encoded)-1 and value<=0xffffffff else None
        shift+=7
        if shift>=35:return None
    return None


def inspect_dwarf(data,symbol_values):
    original=ELFFile(BytesIO(data))
    if original.elfclass!=32 or not original.little_endian or original['e_machine']!='EM_MIPS':
        raise ValueError('Require little-endian ELF32 MIPS debug input')
    if symbol_values not in ('virtual','section-relative'):raise ValueError('Explicit symbol address mode required')
    normalized=bytearray(data);table=original.get_section_by_name('.symtab');changed=0
    if symbol_values=='section-relative':
        if table is None:raise ValueError('Debug relocation normalization requires the original symbol table')
        for index,symbol in enumerate(table.iter_symbols()):
            section_index=symbol['st_shndx']
            if isinstance(section_index,int) and section_index>0:
                value=symbol['st_value']+original.get_section(section_index)['sh_addr']
                if value>0xffffffff:raise ValueError('Normalized debug symbol wraps')
                struct.pack_into('<I',normalized,table['sh_offset']+index*table['sh_entsize']+4,value)
                changed+=value!=symbol['st_value']
    elf=ELFFile(BytesIO(bytes(normalized)))
    if not elf.has_dwarf_info():raise ValueError('No DWARF information')
    dwarf=elf.get_dwarf_info();functions=[];structures=[];units=0
    for cu in dwarf.iter_CUs():
        units+=1
        for die in cu.iter_DIEs():
            attrs=die.attributes
            name=attrs['DW_AT_name'].value.decode('utf-8',errors='replace') if 'DW_AT_name' in attrs else None
            if die.tag=='DW_TAG_subprogram' and 'DW_AT_low_pc' in attrs and 'DW_AT_high_pc' in attrs:
                lo=attrs['DW_AT_low_pc'].value;high=attrs['DW_AT_high_pc']
                hi=high.value+(lo if describe_form_class(high.form)=='constant' else 0)
                if hi<lo:raise ValueError('DWARF function range reverses')
                functions.append(dict(name=name,low=lo,high=hi,die_offset=die.offset))
            if die.tag=='DW_TAG_structure_type' and name and 'DW_AT_byte_size' in attrs:
                members=[]
                for child in die.iter_children():
                    if child.tag!='DW_TAG_member':continue
                    a=child.attributes
                    member=dict(name=a['DW_AT_name'].value.decode('utf-8',errors='replace') if 'DW_AT_name' in a else None,
                                offset=member_offset(a['DW_AT_data_member_location']) if 'DW_AT_data_member_location' in a else None)
                    if 'DW_AT_bit_size' in a:member['bit_size']=a['DW_AT_bit_size'].value
                    members.append(member)
                structures.append(dict(name=name,bytes=attrs['DW_AT_byte_size'].value,members=members,die_offset=die.offset))
    return dict(schema='pspllr.dwarf-evidence.v1',input_sha256=hashlib.sha256(data).hexdigest(),
                symbol_values=symbol_values,normalized_symbol_values=changed,compilation_units=units,
                functions=functions,structures=structures,
                authority='Explicit debug relocation interpretation; qualify selected ranges and ABI fields against consumer evidence')
