# SPDX-License-Identifier: GPL-3.0-or-later
"""Typed persistence and category lifetime in the adopted Registry domain.

The original-format adapter derives from the separately qualified Registry
reader and retains pending writes in the adopted serialized overlay.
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
                merged[path];
                for(const auto &key:directory.second){
                    if(merged[path].count(key.first))continue;
                    OverlayValue value;value.type=(ValueType)key.second.type;
                    value.isDir=value.type==ValueType::DIR;
                    if(value.type==ValueType::INT)value.intValue=(int)key.second.integer_value;
                    else {
                        value.str.assign(key.second.payload.begin(),key.second.payload.end());
                        value.intValue=(int)value.str.size();
                    }
                    value.ownedCapacity=(u32)key.second.capacity;
                    value.ownedOrder=key.second.ordinal;
                    merged[path][key.first]=value;
                }
            }
            g_overlay.swap(merged);
        } catch(const std::exception &) {return false;}
    }
    g_ownedValuesInitialized=true;InvalidateMergedCache();return true;
}
static native_registry::RegistryImage::Key OwnedImageValue(const OverlayValue &value) {
    native_registry::RegistryImage::Key key;key.type=(u8)value.type;
    key.integer_value=(u32)value.intValue;key.capacity=value.ownedCapacity;
    if(key.type==3 || key.type==4)key.payload.assign(value.str.begin(),value.str.end());
    return key;
}
static bool PrepareOwnedCreated(const native_registry::RegistryImage &image,std::vector<u8> &data,const std::string *selected) {
    struct Pending {std::string path,name;OverlayValue *value;};std::vector<Pending> pending;
    for(auto &directory:g_overlay){
        if(selected && directory.first!=*selected)continue;
        for(auto &key:directory.second)if(key.second.ownedCreated)pending.push_back({directory.first,key.first,&key.second});
    }
    std::sort(pending.begin(),pending.end(),[](const Pending &a,const Pending &b){
        return a.path!=b.path ? a.path<b.path : a.value->ownedOrder<b.value->ownedOrder;
    });
    for(const auto &key:pending){
        auto id=image.find_directory("/"+key.path);if(!id)return false;
        auto value=OwnedImageValue(*key.value);auto prior=image.find_key(*id,key.name,data);
        if(prior){ // Retry after an incomplete host write must not allocate twice.
            if(prior->ordinal!=key.value->ownedOrder || prior->type!=value.type || prior->capacity!=value.capacity ||
               !image.write_value(*id,key.name,value,data))return false;
        }else{
            native_registry::RegistryImage::Key allocated;
            if(!image.allocate_value(*id,key.name,value,data,&allocated) || allocated.ordinal!=key.value->ownedOrder)return false;
        }
    }
    return true;
}
static bool ReserveOwnedKey(const std::string &path,const std::string &name,OverlayValue &value) {
    std::vector<u8> index,data;if(ReadOwnedRegistry(index,data)!=1)return false;
    try{
        native_registry::RegistryImage image(index,data);
        if(!PrepareOwnedCreated(image,data,nullptr))return false;
        auto id=image.find_directory("/"+path);if(!id)return false;
        native_registry::RegistryImage::Key allocated;
        if(!image.allocate_value(*id,name,OwnedImageValue(value),data,&allocated))return false;
        value.ownedOrder=allocated.ordinal;value.ownedCapacity=(u32)allocated.capacity;return true;
    }catch(const std::exception &){return false;}
}
static bool WriteOwnedRegistryBlocks(const std::vector<u8> &data,const std::set<std::uint16_t> &blocks) {
    if(blocks.empty())return true;
    int fd=pspFileSystem.OpenFile("flash1:/registry/system.dreg",FILEACCESS_WRITE);if(fd<=0)return false;
    bool ok=true;
    for(auto block:blocks){u32 offset=(u32)block*512;
        if(offset>data.size() || 512>data.size()-offset || pspFileSystem.SeekFile(fd,offset,FILEMOVE_BEGIN)!=offset ||
           pspFileSystem.WriteFile(fd,data.data()+offset,512)!=512){ok=false;break;}}
    pspFileSystem.CloseFile(fd);return ok;
}
static bool WriteOwnedRegistryIndex(const std::vector<u8> &index) {
    int fd=pspFileSystem.OpenFile("flash1:/registry/system.ireg",FILEACCESS_WRITE);if(fd<=0)return false;
    bool ok=pspFileSystem.WriteFile(fd,index.data(),index.size())==index.size();
    pspFileSystem.CloseFile(fd);return ok;
}
static std::string OwnedChildPath(const std::string &parent,const std::string &name) {
    return parent.empty()?name:parent+"/"+name;
}
static bool CreateOwnedCategory(const std::string &path) {
    const auto slash=path.rfind('/');if(slash==std::string::npos)return false;
    const auto parent=path.substr(0,slash),name=path.substr(slash+1);
    std::vector<u8> index,data;if(ReadOwnedRegistry(index,data)!=1)return false;
    try {
        native_registry::RegistryImage image(index,data);
        // Materialize only this parent's reserved descriptors before appending
        // a DIR, retaining their order/dirty ownership for the later flush.
        if(!PrepareOwnedCreated(image,data,&parent) || !image.create_directory("/"+path,index,data))return false;
        auto id=image.find_directory("/"+parent);if(!id)return false;
        auto key=image.find_key(*id,name,data);if(!key || key->type!=1)return false;
        std::set<std::uint16_t> blocks(image.blocks(*id).begin(),image.blocks(*id).end());
        auto child=image.find_directory("/"+path);if(!child)return false;
        for(auto block:image.blocks(*child))blocks.insert(block); // Publish clean, still-uninitialized storage.
        if(!WriteOwnedRegistryBlocks(data,blocks) || !WriteOwnedRegistryIndex(index))return false;
        OverlayValue value;value.type=ValueType::DIR;value.isDir=true;value.ownedCapacity=0;
        value.ownedOrder=key->ordinal;value.ownedDirectoryPending=true;value.ownedDirty=true;
        g_overlay[parent][name]=value;g_overlay[path];InvalidateMergedCache();return true;
    } catch(const std::exception &) {return false;}
}
static bool FlushOwnedRegistry(const std::string *selected) {
    std::string selectedPath=selected ? *selected : std::string();
    if(!selectedPath.empty() && selectedPath.front()=='/')selectedPath.erase(0,1);
    bool dirty=false;
    for(const auto &directory:g_overlay)for(const auto &key:directory.second){
        if(key.second.type==ValueType::DIR){
            if(!selected)dirty|=key.second.ownedDirectoryPending;
            else if(selectedPath==OwnedChildPath(directory.first,key.first))dirty|=key.second.ownedDirty;
        }else if(!selected || selectedPath==directory.first)dirty|=key.second.ownedDirty;
    }
    if(!dirty)return true;
    std::vector<u8> index,data;int loaded=ReadOwnedRegistry(index,data);
    if(loaded<0)return false;
    if(!loaded){
        for(const auto &directory:g_overlay)if(!selected || selectedPath==directory.first)
            for(const auto &key:directory.second)if(key.second.ownedDirty && key.second.ownedCapacity!=0xffffffffu)return false;
        return true; // Legacy never-owned no-NAND mode; never allocated-key success.
    }
    std::set<std::uint16_t> blocks;std::vector<OverlayValue *> committed,structural;
    bool index_changed=false;
    try {
        native_registry::RegistryImage image(index,data);
        if(!PrepareOwnedCreated(image,data,selected ? &selectedPath : nullptr))return false;
        for(auto &directory:g_overlay)for(auto &key:directory.second){
            if(!key.second.ownedDirectoryPending)continue;
            const auto path=OwnedChildPath(directory.first,key.first);
            if(selected && selectedPath!=path)continue;
            auto id=image.find_directory("/"+path);if(!id || !image.initialize_directory(*id,data))return false;
            for(auto block:image.blocks(*id))blocks.insert(block);
            if(!selected){if(!image.update_directory_count(*id,index,data))return false;index_changed=true;}
            structural.push_back(&key.second);
        }
        for(auto &directory:g_overlay){
            if(selected && selectedPath!=directory.first)continue;
            for(auto &key:directory.second){
                if(!key.second.ownedDirty || key.second.type==ValueType::DIR)continue;
                auto id=image.find_directory("/"+directory.first);
                auto value=OwnedImageValue(key.second);
                if(!id || !image.write_value(*id,key.first,value,data))return false;
                for(auto block:image.blocks(*id))blocks.insert(block);
                committed.push_back(&key.second);
            }
        }
    } catch(const std::exception &) {return false;}
    bool ok=WriteOwnedRegistryBlocks(data,blocks) && (!index_changed || WriteOwnedRegistryIndex(index));
    if(ok)for(auto *value:committed){value->ownedDirty=false;value->ownedCreated=false;}
    if(ok)for(auto *value:structural){value->ownedDirty=false;if(!selected)value->ownedDirectoryPending=false;}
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


def allocated_keys(text):
    """Measured existing-category INT/STR/BIN allocation, no new UID domain."""
    text=replace_once(text,'\tbool ownedDirty = false;',
        '\tbool ownedDirty = false;\n\tbool ownedCreated = false;\n\tu32 ownedOrder = 0;')
    text=replace_once(text,'\t\tDo(p, ownedDirty);',
        '\t\tDo(p, ownedDirty);\n\t\tDo(p, ownedCreated);\n\t\tDo(p, ownedOrder);')
    text=replace_once(text,'p.Section("RegOverlayValue", 3, 3)','p.Section("RegOverlayValue", 4, 4)')
    text=replace_once(text,'p.Section("sceReg", 7, 7)','p.Section("sceReg", 8, 8)')
    # Physical descriptor order preserves existing live key indices as new keys
    # are appended. A map's alphabetic order must not reorder earlier handles.
    a=text.index('static const MergedCategory &GetMergedCategory(');b=text.index('static const KeyValue *LookupCategory(',a)
    block=text[a:b]
    block=replace_once(block,'\t\tfor (const auto &entry : overlayIter->second) {',r'''
        std::vector<const std::pair<const std::string,OverlayValue> *> ordered;
        for (const auto &entry : overlayIter->second) ordered.push_back(&entry);
        std::stable_sort(ordered.begin(),ordered.end(),[](const auto *a,const auto *b){
            if (!a->second.ownedOrder || !b->second.ownedOrder)
                return bool(a->second.ownedOrder)>bool(b->second.ownedOrder);
            return a->second.ownedOrder<b->second.ownedOrder;
        });
        for (const auto *entryPointer : ordered) {
            const auto &entry=*entryPointer;''')
    text=text[:a]+block+text[b:]
    # Keep creation ownership/order when Set replaces the value object.
    a=text.index('int sceRegSetKeyValue(');b=text.index('\nint sceRegCreateKey(',a)
    block=text[a:b]
    block=replace_once(block,'\tu32 ownedCapacity = 0xffffffffu;',
        '\tu32 ownedCapacity = 0xffffffffu, ownedOrder = 0;\n\tbool ownedCreated = false;')
    block=replace_once(block,'if (ownedKey != ownedDirectory->second.end()) ownedCapacity = ownedKey->second.ownedCapacity;',
        'if (ownedKey != ownedDirectory->second.end()) {\n'
        '\t\t\townedCapacity = ownedKey->second.ownedCapacity;ownedOrder = ownedKey->second.ownedOrder;ownedCreated = ownedKey->second.ownedCreated;\n\t\t}')
    block=replace_once(block,'\tvalue.ownedCapacity = ownedCapacity;',
        '\tvalue.ownedCapacity = ownedCapacity;value.ownedOrder = ownedOrder;value.ownedCreated = ownedCreated;')
    text=text[:a]+block+text[b:]
    a=text.index('int sceRegCreateKey(');b=text.index('// Speculated signature',a)
    block=text[a:b]
    block=replace_once(block,
        '''\tcase REG_TYPE_DIR:
\t\tvalue.isDir = true;
\t\tvalue.type = ValueType::DIR;
\t\tbreak;''',
        '''\tcase REG_TYPE_DIR:
\t\treturn hleLogError(Log::sceReg, (int)0x8008271c, "bad type %d", type);''')
    block=replace_once(block,'return hleLogError(Log::sceReg, -1, "bad type %d", type);',
        'return hleLogError(Log::sceReg, (int)0x8008271c, "bad type %d", type);')
    block=replace_once(block,'\tg_overlay[path][name] = value;',r'''
    if (value.type != ValueType::DIR) {
        std::size_t length=0;while(length<28 && name[length])++length;
        if (!length || length>27 || size>5*512)
            return hleLogError(Log::sceReg, -1, "Unsupported Registry key bounds");
        if (value.type==ValueType::INT) value.ownedCapacity=4;
        else {
            value.str.assign(size,'\0');value.intValue=(int)size;
            value.ownedCapacity=(size+31u)/32u*32u;
        }
        value.ownedCreated=true;value.ownedDirty=true;
        // Validate and reserve against all pending creations before publishing
        // a successful persistent key. No-NAND cannot fabricate disk allocation.
        if (!ReserveOwnedKey(path,std::string(name,length),value))
            return hleLogError(Log::sceReg, -1, "Registry key allocation unavailable");
    }
    g_overlay[path][name] = value;''')
    text=text[:a]+block+text[b:]
    a=text.index('void __RegDoState(');b=text.index('// Registry level',a)
    block=text[a:b]
    marker='        InvalidateMergedCache();'
    block=replace_once(block,marker,r'''
        for (const auto &directory : g_overlay) {
            std::set<u32> orders;
            for (const auto &entry : directory.second) {
                const auto &value=entry.second;
                const bool typed=value.type==ValueType::INT || value.type==ValueType::STR || value.type==ValueType::BIN;
                if ((value.ownedOrder && (!typed || !orders.insert(value.ownedOrder).second || value.ownedOrder>=80)) ||
                    (value.ownedCreated && (!value.ownedDirty || !value.ownedOrder || !typed)) ||
                    ((value.type==ValueType::STR || value.type==ValueType::BIN) && value.ownedCapacity!=0xffffffffu &&
                     (value.ownedCapacity>5*512 || value.ownedCapacity%32 || value.str.size()>value.ownedCapacity))) {
                    p.SetError(p.ERROR_FAILURE);return;
                }
            }
        }
        InvalidateMergedCache();''')
    return text[:a]+block+text[b:]


def root_lifetime(text):
    """Measured shared root references in the same adopted Registry state."""
    a=text.index('int sceRegOpenRegistry(');b=text.index('\nint sceRegCloseRegistry(',a)
    block=text[a:b]
    anchor='\tif (!EnsureOwnedRegistryValues()) return hleLogError(Log::sceReg, -1, "Invalid owned Registry input");'
    block=replace_once(block,anchor,anchor+r'''
    // The original entry tests modes1 and2 before publishing its root handle.
    // Preserve adopted owned-image admission order; combined image/mode errors
    // and other RegParam names/types are outside the retained caller floor.
    if (mode != 1 && mode != 2)
        return hleLogError(Log::sceReg, (int)0x80084e27, "Invalid Registry open mode");
    if (g_openRegistryCount < 0 || g_openRegistryCount == 0x7fffffff)
        return hleLogError(Log::sceReg, -1, "Registry root reference overflow");''')
    text=text[:a]+block+text[b:]
    a=text.index('int sceRegCloseRegistry(');b=text.index('\nint sceRegFlushRegistry(',a)
    block=text[a:b]
    block=replace_once(block,'\tif (regHandle != 0) {',
        '\tif (regHandle != 0 || g_openRegistryCount <= 0) {')
    block=replace_once(block,'\tif (g_openRegistryCount > 0) {\n\t\tg_openRegistryCount--;\n\t}',
        '\t--g_openRegistryCount;')
    text=text[:a]+block+text[b:]
    a=text.index('void __RegDoState(');b=text.index('// Registry level',a)
    block=text[a:b]
    anchor='        std::set<std::string> paths;'
    block=replace_once(block,anchor,r'''
        // No layout change or migration. Initial mode0 has no live references;
        // successful opens use mode1/2 and a nonnegative existing counter.
        if (g_openRegistryCount < 0 || g_openRegistryMode < 0 || g_openRegistryMode > 2 ||
            (g_openRegistryCount > 0 && g_openRegistryMode == 0)) {
            p.SetError(p.ERROR_FAILURE);return;
        }
'''+anchor)
    return text[:a]+block+text[b:]


def created_categories(text):
    """Mode-1 creation uses the same image, overlay, handle map and serializer."""
    text=replace_once(text,'\tbool ownedCreated = false;\n\tu32 ownedOrder = 0;',
        '\tbool ownedCreated = false;\n\tbool ownedDirectoryPending = false;\n\tu32 ownedOrder = 0;')
    text=replace_once(text,'\t\tDo(p, ownedCreated);',
        '\t\tDo(p, ownedCreated);\n\t\tDo(p, ownedDirectoryPending);')
    text=replace_once(text,'p.Section("RegOverlayValue", 4, 4)','p.Section("RegOverlayValue", 5, 5)')
    text=replace_once(text,'p.Section("sceReg", 8, 8)','p.Section("sceReg", 9, 9)')
    # An empty category is a real successful lookup with zero keys. Do not add
    # a fabricated key merely to make vector::data non-null.
    text=replace_once(text,'\treturn cur->keyvals.data();',
        '\tstatic const KeyValue emptyCategory{};\n\treturn cur->keyvals.empty() ? &emptyCategory : cur->keyvals.data();')
    a=text.index('int sceRegOpenCategory(');b=text.index('\nint sceRegCloseCategory(',a)
    block=text[a:b]
    anchor='\tconst KeyValue *keyvals = LookupCategory(name, &count);\n\tif (!keyvals) {'
    block=replace_once(block,anchor,r'''
    const KeyValue *keyvals = LookupCategory(name, &count);
    if (!keyvals && mode == 1) {
        std::string createdPath(name);
        if (!createdPath.empty() && createdPath.front()=='/') createdPath.erase(0,1);
        if (!createdPath.empty() && createdPath.back()=='/') createdPath.pop_back();
        // Do not persist a category if this call cannot publish a live handle.
        if (g_handleGen <= 0 || g_handleGen == 0x7fffffff)
            return hleLogError(Log::sceReg, -1, "Registry category handle overflow");
        if (CreateOwnedCategory(createdPath)) keyvals=LookupCategory(name,&count);
    }
    if (!keyvals) {''')
    text=text[:a]+block+text[b:]
    text=replace_once(text,
        '(value.ownedOrder && (!typed || !orders.insert(value.ownedOrder).second || value.ownedOrder>=80)) ||',
        '(value.ownedOrder && ((!typed && value.type!=ValueType::DIR) || !orders.insert(value.ownedOrder).second || value.ownedOrder>=80)) ||\n'
        '                    (value.ownedDirectoryPending && (value.type!=ValueType::DIR || !value.isDir || !value.ownedOrder || value.ownedCreated || value.ownedCapacity!=0)) ||\n'
        '                    (value.type==ValueType::DIR && value.ownedDirty && !value.ownedDirectoryPending) ||')
    # Pending structural flags live on the parent DIR descriptor and must name
    # a real category in the same serialized overlay, not a second namespace.
    anchor='        InvalidateMergedCache();'
    a=text.index('void __RegDoState(');b=text.index('// Registry level',a)
    block=text[a:b]
    block=replace_once(block,anchor,r'''
        for (const auto &directory : g_overlay) for (const auto &key : directory.second)
            if (key.second.ownedDirectoryPending && !g_overlay.count(OwnedChildPath(directory.first,key.first))) {
                p.SetError(p.ERROR_FAILURE);return;
            }
        InvalidateMergedCache();''')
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
    text=allocated_keys(text)
    text=root_lifetime(text)
    text=created_categories(text)
    header=header if header is not None else (Path(__file__).with_name('registry')/'registry_integer_image.h').read_bytes()
    return {TRACKED:text.encode(),HEADER:header}
