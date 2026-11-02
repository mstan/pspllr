# SPDX-License-Identifier: GPL-3.0-or-later
"""Typed persistence and category lifetime in the adopted Registry domain.

The original-format adapter derives from the separately qualified Registry
reader. New key/category allocation remains unqualified.
"""
from pathlib import Path
import subprocess
from xmb_native_leaf import replace_once

HEADER='Core/HLE/NativeRegistryIntegerImage.h'
TRACKED='Core/HLE/sceReg.cpp'
BACKEND=r'''
// All guest-visible Registry values and dirty bits live in the existing
// serialized g_overlay. File images/codecs here are temporary implementation
// objects, using the existing filesystem and its handle allocator.
static bool g_ownedValuesInitialized = false;
static bool ReadOwnedRegistryFile(const char *name, std::vector<u8> &out) {
    auto info=pspFileSystem.GetFileInfo(name);
    if(!info.exists || info.size<=0 || info.size>2*1024*1024)return false;
    int fd=pspFileSystem.OpenFile(name,FILEACCESS_READ);
    if(fd<=0)return false;
    out.resize((size_t)info.size);
    bool ok=pspFileSystem.ReadFile(fd,out.data(),info.size)==out.size();
    pspFileSystem.CloseFile(fd);return ok;
}
static int ReadOwnedRegistry(std::vector<u8> &index,std::vector<u8> &data) {
    auto i=pspFileSystem.GetFileInfo("flash1:/registry/system.ireg");
    auto d=pspFileSystem.GetFileInfo("flash1:/registry/system.dreg");
    if(!i.exists && !d.exists)return 0;
    if(!ReadOwnedRegistryFile("flash1:/registry/system.ireg",index) ||
       !ReadOwnedRegistryFile("flash1:/registry/system.dreg",data))return -1;
    return 1;
}
static bool EnsureOwnedRegistryValues() {
    if(g_ownedValuesInitialized)return true;
    std::vector<u8> index,data;int loaded=ReadOwnedRegistry(index,data);
    if(loaded<0)return false;
    if(loaded){
        try {
            native_registry::RegistryImage image(index,data);
            auto merged=g_overlay;
            for(const auto &directory:image.values(data)){
                auto path=directory.first.substr(1);
                for(const auto &key:directory.second){
                    if(merged[path].count(key.first))continue;
                    OverlayValue value;value.type=(ValueType)key.second.type;
                    if(value.type==ValueType::INT)value.intValue=(int)key.second.integer_value;
                    else {
                        value.str.assign(key.second.payload.begin(),key.second.payload.end());
                        value.intValue=(int)value.str.size();
                    }
                    value.ownedCapacity=(u32)key.second.capacity;
                    merged[path][key.first]=value;
                }
            }
            g_overlay.swap(merged);
        } catch(const std::exception &) {return false;}
    }
    g_ownedValuesInitialized=true;InvalidateMergedCache();return true;
}
static bool FlushOwnedRegistry(const std::string *selected) {
    std::string selectedPath=selected ? *selected : std::string();
    if(!selectedPath.empty() && selectedPath.front()=='/')selectedPath.erase(0,1);
    bool dirty=false;
    for(const auto &directory:g_overlay)
        if(!selected || selectedPath==directory.first)
            for(const auto &key:directory.second)dirty|=key.second.ownedDirty;
    if(!dirty)return true;
    std::vector<u8> index,data;int loaded=ReadOwnedRegistry(index,data);
    if(loaded<0)return false;
    if(!loaded)return true;  // Existing no-NAND adopted mode; not a persistence qualification.
    std::set<std::uint16_t> blocks;std::vector<OverlayValue *> committed;
    try {
        native_registry::RegistryImage image(index,data);
        for(auto &directory:g_overlay){
            if(selected && selectedPath!=directory.first)continue;
            for(auto &key:directory.second){
                if(!key.second.ownedDirty)continue;
                auto id=image.find_directory("/"+directory.first);
                native_registry::RegistryImage::Key value;value.type=(u8)key.second.type;
                value.integer_value=(u32)key.second.intValue;
                if(value.type==3 || value.type==4)value.payload.assign(key.second.str.begin(),key.second.str.end());
                if(!id || !image.write_value(*id,key.first,value,data))return false;
                for(auto block:image.blocks(*id))blocks.insert(block);
                committed.push_back(&key.second);
            }
        }
    } catch(const std::exception &) {return false;}
    int fd=pspFileSystem.OpenFile("flash1:/registry/system.dreg",FILEACCESS_WRITE);
    if(fd<=0)return false;
    bool ok=true;
    for(auto block:blocks){
        u32 offset=(u32)block*512;
        if(pspFileSystem.SeekFile(fd,offset,FILEMOVE_BEGIN)!=offset ||
           pspFileSystem.WriteFile(fd,data.data()+offset,512)!=512){ok=false;break;}
    }
    pspFileSystem.CloseFile(fd);
    if(ok)for(auto *value:committed)value->ownedDirty=false;
    return ok;
}
'''


def category_lifetime(text):
    """Retain the measured original category aliases in the existing handle map."""
    text=replace_once(text,'\tint openMode;','\tint openMode;\n\tu32 references = 1;')
    text=replace_once(text,'\t\tDo(p, openMode);','\t\tDo(p, openMode);\n\t\tDo(p, references);')
    # OpenCategory is nested in this section, so reject old disposable snapshots.
    text=replace_once(text,'p.Section("sceReg", 6, 6)','p.Section("sceReg", 7, 7)')
    a=text.index('int sceRegOpenCategory(');b=text.index('\nint sceRegCloseCategory(',a)
    block=text[a:b]
    block=replace_once(block,'\t\tMemory::WriteUnchecked_U32(-1, regHandleAddr);\n\t\treturn hleLogError(Log::sceReg, SCE_REG_ERROR_CATEGORY_NOT_FOUND);',
        '\t\t// Original failed category lookup preserves the caller output word.\n\t\treturn hleLogError(Log::sceReg, SCE_REG_ERROR_CATEGORY_NOT_FOUND);')
    anchor='\tint handle = g_handleGen++;\n\tOpenCategory cat{ name, mode };'
    block=replace_once(block,anchor,r'''
    // Original sceRegOpenCategory accepts modes 1 and 2; invalid mode leaves
    // output untouched. Preserve the adopted lookup order; the original floor
    // compares invalid mode on an existing path, not combined lookup/mode errors.
    if (mode != 1 && mode != 2)
        return hleLogError(Log::sceReg, (int)0x80082719);
    std::string path(name);
    if (!path.empty() && path.front() == '/') path.erase(0, 1);
    // LookupCategory's SplitString drops one trailing delimiter. Intern the
    // same successfully admitted path, rather than a second live identity.
    if (!path.empty() && path.back() == '/') path.pop_back();
    for (auto &entry : g_openCategories) {
        if (entry.second.path != path) continue;
        if (entry.second.references == 0xffffffffu)
            return hleLogError(Log::sceReg, -1, "Registry category reference overflow");
        ++entry.second.references;
        Memory::WriteUnchecked_U32(entry.first, regHandleAddr);
        return hleLogDebug(Log::sceReg, 0, "open live alias: %d", entry.first);
    }
    // Keep the adopted opaque handle domain; no extra kernel/UID allocator.
    if (g_handleGen <= 0 || g_handleGen == 0x7fffffff)
        return hleLogError(Log::sceReg, -1, "Registry category handle overflow");
    int handle = g_handleGen++;
    OpenCategory cat{ path, mode };''')
    text=text[:a]+block+text[b:]
    a=text.index('int sceRegCloseCategory(');b=text.index('\nint sceRegRemoveCategory(',a)
    block=text[a:b]
    block=replace_once(block,'return hleLogError(Log::sceReg, 0, "Not an open category");',
        'return hleLogError(Log::sceReg, (int)0x8008272e, "Not an open category");')
    block=replace_once(block,'\tg_openCategories.erase(iter);',
        '\tif (--iter->second.references == 0) g_openCategories.erase(iter);')
    text=text[:a]+block+text[b:]
    a=text.index('void __RegDoState(');b=text.index('// Registry level',a)
    block=text[a:b]
    anchor='\tif (p.mode == PointerWrap::MODE_READ) {\n\t\tInvalidateMergedCache();\n\t}'
    block=replace_once(block,anchor,r'''
    if (p.mode == PointerWrap::MODE_READ) {
        std::set<std::string> paths;
        for (const auto &entry : g_openCategories) {
            const auto &category = entry.second;
            if (entry.first <= 0 || entry.first >= g_handleGen || !category.references ||
                category.path.empty() || category.path.size() > 255 || category.path.front() == '/' || category.path.back() == '/' ||
                (category.openMode != 1 && category.openMode != 2) || !paths.insert(category.path).second) {
                p.SetError(p.ERROR_FAILURE);return;
            }
        }
        if (g_handleGen <= 0) {p.SetError(p.ERROR_FAILURE);return;}
        InvalidateMergedCache();
    }''')
    return text[:a]+block+text[b:]


def render(root,header=None):
    from xmb_build import GIT
    text=subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+TRACKED]).decode()
    text=replace_once(text,'#include "Core/System.h"','#include "Core/System.h"\n#include "Core/FileSystems/MetaFileSystem.h"\n#include "Core/HLE/NativeRegistryIntegerImage.h"')
    text=replace_once(text,'\tbool isDir = false;',
        '\tbool isDir = false;\n\tbool ownedDirty = false;\n\tu32 ownedCapacity = 0xffffffffu;')
    text=replace_once(text,'p.Section("RegOverlayValue", 1)','p.Section("RegOverlayValue", 3, 3)')
    text=replace_once(text,'\t\tDo(p, isDir);','\t\tDo(p, isDir);\n\t\tDo(p, ownedDirty);\n\t\tDo(p, ownedCapacity);')
    marker='/DATA/FONT/PROPERTY could just be generated from our fontRegistry in sceFont.cpp.'
    if text.count(marker)!=1:raise ValueError('Registry table boundary differs')
    at=text.index(marker);line_start=text.rfind('\n',0,at)+1;line_end=text.index('\n',at)
    boundary=text[line_start:line_end]
    text=replace_once(text,boundary,BACKEND+'\n'+boundary)
    # Initialization/shutdown both reset this cache identity; all real values
    # and pending writes remain in the same existing overlay state.
    anchor='\tg_overlay.clear();\n\tInvalidateMergedCache();'
    if text.count(anchor)!=2:raise ValueError('Registry init/shutdown source differs')
    text=text.replace(anchor,'\tg_overlay.clear();\n\tg_ownedValuesInitialized=false;\n\tInvalidateMergedCache();')
    text=replace_once(text,'p.Section("sceReg", 0, 4)','p.Section("sceReg", 6, 6)')
    text=replace_once(text,'\t\tDo(p, g_overlay);','\t\tDo(p, g_overlay);\n\t\tDo(p, g_ownedValuesInitialized);')
    text=replace_once(text,'int sceRegOpenRegistry(u32 regParamAddr, int mode, u32 regHandleAddr) {',
        'int sceRegOpenRegistry(u32 regParamAddr, int mode, u32 regHandleAddr) {\n\tif (!EnsureOwnedRegistryValues()) return hleLogError(Log::sceReg, -1, "Invalid owned Registry input");')
    text=replace_once(text,'\t// For us this is a no-op.\n\treturn hleLogDebug(Log::sceReg, 0);',
        '\treturn hleLogDebug(Log::sceReg, FlushOwnedRegistry(nullptr) ? 0 : -1);')
    text=replace_once(text,'int sceRegFlushCategory(int regHandle) {\n\treturn hleLogError(Log::sceReg, 0, "UNIMPL");\n}',
        'int sceRegFlushCategory(int regHandle) {\n\tauto it=g_openCategories.find(regHandle);\n\tif(it==g_openCategories.end())return hleLogError(Log::sceReg, SCE_REG_ERROR_CATEGORY_NOT_FOUND);\n\treturn hleLogDebug(Log::sceReg, FlushOwnedRegistry(&it->second.path) ? 0 : -1);\n}')
    text=replace_once(text,'\tg_overlay[path][name] = value;\n\tInvalidateMergedCache();\n\treturn hleLogDebug(Log::sceReg, 0, "set %s/%s", path.c_str(), name);',
        '\tif (type != ValueType::INT && value.str.size() > ownedCapacity) return hleLogError(Log::sceReg, -1, "Registry value exceeds allocation");\n'
        '\tvalue.ownedCapacity = ownedCapacity;\n'
        '\tvalue.ownedDirty = type == ValueType::INT || type == ValueType::STR || type == ValueType::BIN;\n\tg_overlay[path][name] = value;\n\tInvalidateMergedCache();\n\treturn hleLogDebug(Log::sceReg, 0, "set %s/%s", path.c_str(), name);')
    a=text.index('int sceRegSetKeyValue(');b=text.index('\nint sceRegCreateKey(',a)
    block=text[a:b]
    block=replace_once(block,
        '\t\t// Match the static dump convention: STR lengths include the null terminator.\n'
        '\t\tif (type == ValueType::STR && !value.str.empty() && value.str.back() != \'\\0\') {\n'
        '\t\t\tvalue.str.push_back(\'\\0\');\n\t\t}',
        '\t\t// Original Registry preserves exactly size bytes for STR as well as BIN,\n'
        '\t\t// including early-NUL padding and full unterminated payloads.')
    block=replace_once(block,'\tOverlayValue value;',
        '\t// Capacity comes from the validated image already loaded into this overlay.\n'
        '\t// No per-Set filesystem read or second ownership cache is needed.\n'
        '\tu32 ownedCapacity = 0xffffffffu;\n'
        '\tauto ownedDirectory = g_overlay.find(path);\n'
        '\tif (ownedDirectory != g_overlay.end()) {\n'
        '\t\tauto ownedKey = ownedDirectory->second.find(name);\n'
        '\t\tif (ownedKey != ownedDirectory->second.end()) ownedCapacity = ownedKey->second.ownedCapacity;\n'
        '\t}\n'
        '\tif (type != ValueType::INT && size > ownedCapacity) return hleLogError(Log::sceReg, -1, "Invalid Registry value allocation");\n'
        '\tOverlayValue value;')
    text=text[:a]+block+text[b:]
    # Apply the measured existing-key error behavior at the actual by-name APIs.
    for method,next_method in [('sceRegGetKeyInfoByName','sceRegGetKeyValue'),('sceRegGetKeyValueByName','sceRegSetKeyValue')]:
        a=text.index('int '+method+'(');b=text.index('\nint '+next_method+'(',a)
        block=text[a:b]
        missing='return hleLogWarning(Log::sceReg, -1, "key with name \'%s\' not found", name);'
        before=''
        if method=='sceRegGetKeyInfoByName':before='if (Memory::IsValid4AlignedAddress(typeAddr)) Memory::WriteUnchecked_U32(0,typeAddr);\n\tif (Memory::IsValid4AlignedAddress(sizeAddr)) Memory::WriteUnchecked_U32(0,sizeAddr);\n\t'
        block=replace_once(block,missing,before+'return hleLogWarning(Log::sceReg, (int)0x8008271d, "key with name \'%s\' not found", name);')
        if method=='sceRegGetKeyValueByName':
            block=replace_once(block,'\t\t\tif (size >= sizeof(u32))\n\t\t\t\tMemory::WriteUnchecked_U32(keyval.intValue, bufAddr);',
                '\t\t\tif (size < sizeof(u32)) return hleLogWarning(Log::sceReg, (int)0x80082723);\n\t\t\tMemory::WriteUnchecked_U32(keyval.intValue, bufAddr);')
        text=text[:a]+block+text[b:]
    text=category_lifetime(text)
    header=header if header is not None else (Path(__file__).with_name('registry')/'registry_integer_image.h').read_bytes()
    return {TRACKED:text.encode(),HEADER:header}
