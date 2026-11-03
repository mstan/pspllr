// SPDX-License-Identifier: GPL-3.0-or-later
// PSP Registry typed directory/key adapter. Format adapted from the GPL-3.0-or-
// later RegistryHeader/RegistryDirectoryHeader/RegistryKeyEntry in the recorded external reference at
// cd20cf312b358b4260f26f6754f9c62926c70ba6. No HLE defaults or Registry API
// semantics are imported. See the final integration's provenance notice.
#pragma once
#include "Common/Crypto/sha1.h"
#include <array>
#include <limits>
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace native_registry {

#define PSP_REGISTRY_KEY_FAMILY
class ByteView {
    const std::uint8_t *p_; std::size_t n_;
public:
    ByteView(const std::vector<std::uint8_t> &v):p_(v.data()),n_(v.size()) {}
    std::size_t size() const {return n_;}
    const std::uint8_t *data() const {return p_;}
    const std::uint8_t *begin() const {return p_;}
    const std::uint8_t *end() const {return p_+n_;}
    std::uint8_t operator[](std::size_t i) const {return p_[i];}
};
struct RegistryDigest {std::array<std::uint8_t,20> bytes;};
class RegistrySha1 {
    sha1_context context_;
public:
    RegistrySha1(){sha1_starts(&context_);}
    void update(const std::uint8_t *p,std::size_t n){
        if(n>std::size_t(std::numeric_limits<int>::max()))throw std::runtime_error("Registry hash bound");
        sha1_update(&context_,const_cast<unsigned char *>(p),int(n));
    }
    RegistryDigest finish(){RegistryDigest d;sha1_finish(&context_,d.bytes.data());return d;}
};
inline RegistryDigest RegistryHash(const std::vector<std::uint8_t> &v){RegistrySha1 h;h.update(v.data(),v.size());return h.finish();}

class RegistryImage {
#ifdef PSP_REGISTRY_KEY_FAMILY
public:
    struct Key {
        std::uint8_t type = 0;
        std::uint32_t integer_value = 0;
        std::vector<std::uint8_t> payload;
        std::size_t capacity = 0;
        std::uint32_t ordinal = 0;  // Stable descriptor position inside this category.
    };
#endif
private:
    struct Directory {
        std::uint16_t parent;
        std::string name;
#ifdef PSP_REGISTRY_KEY_FAMILY
        std::uint16_t child_count;
        std::vector<std::uint16_t> blocks;
#endif
    };
    std::map<std::uint16_t, Directory> directories_;
    static std::uint32_t read(ByteView bytes, std::size_t offset, unsigned width) {
        if (offset > bytes.size() || width > bytes.size() - offset)
            throw std::runtime_error("truncated Registry image field");
        std::uint32_t result = 0;
        for (unsigned i = 0; i < width; ++i) result |= std::uint32_t(bytes[offset + i]) << (8 * i);
        return result;
    }
    static void put(std::vector<std::uint8_t> &bytes,std::size_t offset,std::uint32_t value,unsigned width) {
        if(offset>bytes.size() || width>bytes.size()-offset)throw std::runtime_error("Registry write bound");
        for(unsigned i=0;i<width;++i)bytes[offset+i]=std::uint8_t(value>>(8*i));
    }
    static void index_checksum(std::vector<std::uint8_t> &index) {
        std::fill(index.begin()+8,index.begin()+28,std::uint8_t{});
        const auto digest=RegistryHash(index);std::copy(digest.bytes.begin(),digest.bytes.end(),index.begin()+8);
    }
    static void block_checksum(std::vector<std::uint8_t> &bytes) {
        std::fill(bytes.begin()+14,bytes.begin()+18,std::uint8_t{});
        const auto digest=RegistryHash(bytes);std::uint32_t folded=0;
        for(unsigned i=0;i<20;++i)folded^=std::uint32_t(digest.bytes[i])<<((i/5)*8);
        put(bytes,14,folded,4);
    }
public:
    RegistryImage(ByteView index, ByteView data) {
        constexpr std::size_t header_size = 92, entry_size = 58, block_size = 512;
        if (index.size() < header_size || read(index, 0, 4) != 0x46524900u ||
            read(index, 4, 4) != 0x10003u || read(index, 56, 4) != header_size)
            throw std::runtime_error("unsupported Registry index header");
        // This profile is PSP-1000/6.61, whose root parent sentinel is 0xFFFF.
        // Header SHA-1 is over the complete IREG with its 20-byte digest zeroed.
        RegistrySha1 hash;
        const std::uint8_t zero_digest[20]{};
        hash.update(index.data(), 8);
        hash.update(zero_digest, sizeof(zero_digest));
        hash.update(index.data() + 28, index.size() - 28);
        const auto digest = hash.finish();
        if (!std::equal(digest.bytes.begin(), digest.bytes.end(), index.begin() + 8))
            throw std::runtime_error("Registry index checksum mismatch");
        const auto count = read(index, 36, 4);
        if (!count || count > 65535 || index.size() - header_size != std::size_t(count) * entry_size ||
            read(index, 52, 4) != std::size_t(count) * entry_size || data.size() % block_size)
            throw std::runtime_error("invalid Registry directory table bounds");
        for (std::uint32_t slot = 0; slot < count; ++slot) {
            const auto offset = header_size + slot * entry_size;
            const auto block_count = read(index, offset + 12, 2);
            if (!block_count) continue;
            if (block_count > 5) throw std::runtime_error("unsupported Registry directory block count");
#ifdef PSP_REGISTRY_KEY_FAMILY
            std::vector<std::uint16_t> blocks;
            blocks.reserve(block_count);
#endif
            for (unsigned i = 0; i < block_count; ++i) {
                const auto block = read(index, offset + 44 + 2 * i, 2);
                if ((std::size_t(block) + 1) * block_size > data.size())
                    throw std::runtime_error("Registry directory block outside backing data");
#ifdef PSP_REGISTRY_KEY_FAMILY
                blocks.push_back(static_cast<std::uint16_t>(block));
#endif
            }
            std::string name;
            for (unsigned i = 0; i < 28 && index[offset + 14 + i]; ++i)
                name.push_back(static_cast<char>(index[offset + 14 + i]));
            if (name.empty() || name.find('/') != std::string::npos)
                throw std::runtime_error("invalid Registry directory name");
#ifdef PSP_REGISTRY_KEY_FAMILY
            directories_.emplace(static_cast<std::uint16_t>(slot),
                Directory{static_cast<std::uint16_t>(read(index, offset + 4, 2)), std::move(name),
                          static_cast<std::uint16_t>(read(index, offset + 10, 2)), std::move(blocks)});
#else
            directories_.emplace(static_cast<std::uint16_t>(slot),
                Directory{static_cast<std::uint16_t>(read(index, offset + 4, 2)), std::move(name)});
#endif
        }
        for (const auto &[slot, entry] : directories_) {
            auto parent = entry.parent;
            for (std::size_t depth = 0; parent != 0xFFFF; ++depth) {
                const auto found = directories_.find(parent);
                if (depth >= directories_.size() || found == directories_.end())
                    throw std::runtime_error("invalid or cyclic Registry directory parent");
                parent = found->second.parent;
            }
        }
    }
    [[nodiscard]] std::optional<std::uint16_t> find_directory(std::string_view path) const {
        if (path.empty() || path.size() > 255 || path.front() != '/') return std::nullopt;
        std::uint16_t parent = 0xFFFF;
        for (std::size_t start = 1; start < path.size();) {
            auto end = path.find('/', start);
            if (end == std::string_view::npos) end = path.size();
            if (end == start) return std::nullopt;
            std::optional<std::uint16_t> selected;
            for (const auto &[slot, entry] : directories_)
                if (entry.parent == parent && entry.name == path.substr(start, end - start)) {
                    if (selected) throw std::runtime_error("ambiguous Registry directory path");
                    selected = slot;
                }
            if (!selected) return std::nullopt;
            parent = *selected;
            start = end + 1;
            if (end != path.size() && start == path.size()) return std::nullopt;
        }
        return parent == 0xFFFF ? std::nullopt : std::optional<std::uint16_t>(parent);
    }
    [[nodiscard]] std::size_t directory_count() const noexcept { return directories_.size(); }

#ifdef PSP_REGISTRY_KEY_FAMILY
    // Read a key record only from the addressed directory's owned data blocks.
    // The caller supplies the backing DREG bytes whose lifetime it controls.
    [[nodiscard]] std::optional<Key> find_key(std::uint16_t directory_id, std::string_view name,
                                              ByteView data) const {
        if (name.empty() || name.size() > 27)
            throw std::runtime_error("Registry key name length outside compared inputs");
        const auto found = directories_.find(directory_id);
        if (found == directories_.end()) throw std::runtime_error("Registry category index outside parsed table");
        constexpr std::size_t block_size = 512, key_entry_size = 32;
        if (found->second.blocks.empty() || found->second.blocks.size() > 5)
            throw std::runtime_error("unsupported Registry key block table");
        std::vector<std::uint8_t> blocks;
        blocks.reserve(found->second.blocks.size() * block_size);
        for (const auto block : found->second.blocks) {
            const auto offset = std::size_t(block) * block_size;
            if (offset > data.size() || block_size > data.size() - offset)
                throw std::runtime_error("Registry key block outside backing data");
            blocks.insert(blocks.end(), data.begin() + offset, data.begin() + offset + block_size);
        }
        if (blocks.size() < key_entry_size || blocks.size() % key_entry_size != 0)
            throw std::runtime_error("invalid Registry key block size");
        // An allocated empty category is published in IREG before its first
        // FlushCategory initializes its DREG block (observed original API).
        if (!found->second.child_count && std::all_of(blocks.begin(),blocks.end(),[](std::uint8_t b){return b==0;})) {
            if(found->second.blocks.size()!=1)throw std::runtime_error("unsupported uninitialized Registry category");
            return std::nullopt;
        }
        const auto header_key_entries = read(blocks, 8, 2);
        const auto block_entry_capacity = blocks.size() / key_entry_size;
        if (!header_key_entries || header_key_entries > block_entry_capacity ||
            found->second.child_count >= block_entry_capacity)
            throw std::runtime_error("invalid Registry key entry count");
        // The pinned format reader uses max(numberChildren, numberKeyEntries - 1)
        // for data rows because the independently stored counters can differ.
        const auto occupied_rows = std::max<std::uint32_t>(found->second.child_count,
                                                           header_key_entries - 1);
        if (occupied_rows + 1 > block_entry_capacity)
            throw std::runtime_error("Registry occupied key rows exceed backing blocks");

        // RegistryHeaderKeyEntry stores a folded SHA-1 over concatenated blocks,
        // with its four-byte checksum field at byte 14 zeroed.
        const auto recorded_checksum = read(blocks, 14, 4);
        std::fill(blocks.begin() + 14, blocks.begin() + 18, std::uint8_t{});
        const auto digest = RegistryHash(blocks);
        std::uint32_t computed_checksum = 0;
        unsigned digest_index = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            for (unsigned i = 0; i < 5; ++i, ++digest_index)
                computed_checksum ^= std::uint32_t(digest.bytes[digest_index]) << shift;
        if (computed_checksum != recorded_checksum)
            throw std::runtime_error("Registry key block checksum mismatch");

        std::optional<Key> result;
        std::set<std::string> key_names;
        std::vector<std::pair<std::size_t, std::size_t>> value_spans;
        for (std::uint32_t entry = 1; entry <= occupied_rows; ++entry) {
            const auto offset = std::size_t(entry) * key_entry_size;
            const auto type = static_cast<std::uint8_t>(read(blocks, offset, 1));
            if (type < 1 || type > 4) throw std::runtime_error("unsupported Registry key entry type");
            std::string key_name;
            for (unsigned byte = 0; byte < 27 && blocks[offset + 1 + byte]; ++byte)
                key_name.push_back(static_cast<char>(blocks[offset + 1 + byte]));
            if (key_name.empty()) throw std::runtime_error("empty Registry key name");
            if (!key_names.emplace(key_name).second)
                throw std::runtime_error("duplicate Registry key name");
            Key key;
            key.type = type;
            key.ordinal = entry;
            if (type == 2) {
                key.integer_value = read(blocks, offset + 28, 4);
                key.capacity = 4;
            } else if (type == 3 || type == 4) {
                const auto size = read(blocks, offset + 28, 2);
                key.capacity = std::size_t(blocks[offset + 30]) * key_entry_size;
                const auto start = std::size_t(blocks[offset + 31]) * key_entry_size;
                if (size > key.capacity || start > blocks.size() || key.capacity > blocks.size() - start ||
                    (key.capacity && start < (occupied_rows + 1) * key_entry_size))
                    throw std::runtime_error("Registry value outside owned allocation");
                if (key.capacity) {
                    const auto end = start + key.capacity;
                    for (const auto &span : value_spans)
                        if (start < span.second && span.first < end)
                            throw std::runtime_error("overlapping Registry value allocations");
                    value_spans.emplace_back(start, end);
                }
                key.payload.assign(blocks.begin() + start, blocks.begin() + start + size);
            }
            if (key_name == name) result = std::move(key);
        }
        return result;
    }
    std::map<std::string,std::map<std::string,Key>> values(const std::vector<std::uint8_t> &data) const {
        std::map<std::string,std::map<std::string,Key>> result;
        for(const auto &entry:directories_){
            // Validate this complete table/checksum before inspecting any rows.
            (void)find_key(entry.first,"__validate__",data);
            std::string path;auto id=entry.first;
            while(id!=0xffff){const auto &d=directories_.at(id);path="/"+d.name+path;id=d.parent;}
            result[path];  // Retain empty directory existence.
            std::vector<std::uint8_t> bytes;
            for(auto b:entry.second.blocks)bytes.insert(bytes.end(),data.begin()+std::size_t(b)*512,data.begin()+(std::size_t(b)+1)*512);
            if(!read(bytes,8,2))continue; // Validated allocated-but-unflushed empty category.
            auto count=std::max<std::uint32_t>(entry.second.child_count,read(bytes,8,2)-1);
            for(std::size_t i=1;i<=count;++i){
                auto offset=i*32;if(bytes[offset]<1 || bytes[offset]>4)continue;std::string name;
                for(unsigned j=0;j<27 && bytes[offset+1+j];++j)name.push_back(char(bytes[offset+1+j]));
                result[path][name]=*find_key(entry.first,name,data);
            }
        }
        return result;
    }
    std::map<std::string,std::map<std::string,std::uint32_t>> integers(const std::vector<std::uint8_t> &data) const {
        std::map<std::string,std::map<std::string,std::uint32_t>> result;
        for (const auto &directory : values(data))
            for (const auto &key : directory.second)
                if (key.second.type == 2) result[directory.first][key.first] = key.second.integer_value;
        return result;
    }
    const std::vector<std::uint16_t> &blocks(std::uint16_t id) const {return directories_.at(id).blocks;}

    bool initialize_directory(std::uint16_t id,std::vector<std::uint8_t> &data) const {
        const auto &directory=directories_.at(id);
        std::vector<std::uint8_t> bytes;
        for(auto b:directory.blocks)bytes.insert(bytes.end(),data.begin()+std::size_t(b)*512,data.begin()+(std::size_t(b)+1)*512);
        if(!std::all_of(bytes.begin(),bytes.end(),[](std::uint8_t b){return b==0;})){
            (void)find_key(id,"__validate__",data);return true;
        }
        if(directory.child_count || directory.blocks.size()!=1)return false;
        put(bytes,0,15,2);put(bytes,2,1,2);put(bytes,4,32,2);put(bytes,6,15,2);
        put(bytes,8,1,2);put(bytes,10,15,2);bytes[18]=0x80;block_checksum(bytes);
        std::copy(bytes.begin(),bytes.end(),data.begin()+std::size_t(directory.blocks[0])*512);return true;
    }

    // Hash/probing and wire layout follow the licensed Registry format reader.
    // Unknown persisted runtime words are preserved for existing records and
    // zero for new records, never copied from another process's guest pointers.
    bool create_directory(std::string_view path,std::vector<std::uint8_t> &index,std::vector<std::uint8_t> &data) {
        if(path.empty() || path.size()>255 || path.front()!='/' || path.back()=='/' || path.find('\0')!=std::string_view::npos || find_directory(path))return false;
        const auto slash=path.rfind('/');if(slash==0 || path.size()-slash-1>27)return false;
        const auto parent=find_directory(path.substr(0,slash));if(!parent)return false;
        const auto name=path.substr(slash+1);
        const auto count=read(index,36,4),bitmap_size=read(index,44,4),bitmap=read(index,48,4);
        const std::size_t block_count=data.size()/512;
        if(read(index,28,4)!=data.size() || read(index,32,4)!=512 || bitmap!=60 || bitmap_size!=32 || block_count>bitmap_size*8)return false;
        std::set<std::uint16_t> owned;
        for(const auto &directory:directories_)for(auto b:directory.second.blocks)
            if(!owned.insert(b).second || !(index[bitmap+b/8]&(1u<<(b%8))))return false;
        std::size_t free_count=0;std::optional<std::uint16_t> block;
        for(std::size_t b=0;b<block_count;++b)if(!(index[bitmap+b/8]&(1u<<(b%8)))){
            ++free_count;if(!block)block=std::uint16_t(b);
        }
        if(!block || free_count!=read(index,40,4))return false;
        std::int32_t hash=0;const auto start=std::int32_t(static_cast<std::int8_t>(path[0]))*100;
        // Include the terminating NUL, as the admitted reference hash does.
        for(std::size_t i=1;i<=path.size();i+=2)hash=(hash+start+(i<path.size()?std::int32_t(static_cast<std::int8_t>(path[i])):0))%19937;
        if(hash<0)return false;
        const auto bucket=std::uint32_t(hash)%count;
        std::optional<std::uint16_t> slot;
        for(std::uint32_t i=0;i<count;++i){const auto n=(bucket+i)%count;if(!directories_.count(std::uint16_t(n))){slot=std::uint16_t(n);break;}}
        if(!slot)return false;
        auto next_index=index,next_data=data;
        if(!initialize_directory(*parent,next_data))return false;
        Key child;child.type=1;
        if(!allocate_value(*parent,name,child,next_data,nullptr,true))return false;
        const auto offset=92+std::size_t(*slot)*58;
        std::fill_n(next_index.begin()+offset,58,std::uint8_t{});
        put(next_index,offset+4,*parent,2);put(next_index,offset+6,bucket,2);put(next_index,offset+8,std::uint32_t(hash),2);
        put(next_index,offset+12,1,2);std::copy(name.begin(),name.end(),next_index.begin()+offset+14);
        for(unsigned i=0;i<5;++i)put(next_index,offset+44+2*i,i?0xffff:*block,2);
        const auto &parent_blocks=directories_.at(*parent).blocks;
        put(next_index,92+std::size_t(*parent)*58+10,read(next_data,std::size_t(parent_blocks[0])*512+8,2)-1,2);
        next_index[bitmap+*block/8]|=std::uint8_t(1u<<(*block%8));put(next_index,40,std::uint32_t(free_count-1),4);
        // New storage must be clean before publication, but stays uninitialized.
        std::fill_n(next_data.begin()+std::size_t(*block)*512,512,std::uint8_t{});
        index_checksum(next_index);
        RegistryImage checked(next_index,next_data);
        (void)checked.find_key(*parent,name,next_data);
        index.swap(next_index);data.swap(next_data);directories_.swap(checked.directories_);return true;
    }
    bool update_directory_count(std::uint16_t id,std::vector<std::uint8_t> &index,const std::vector<std::uint8_t> &data) const {
        (void)find_key(id,"__validate__",data);
        const auto count=read(data,std::size_t(directories_.at(id).blocks[0])*512+8,2);
        if(!count)return false;
        put(index,92+std::size_t(id)*58+10,count-1,2);index_checksum(index);return true;
    }

    // Mutate only an existing key's value/size and checksum. Allocation, type,
    // directory layout, slack bytes and unrelated keys remain unchanged.
    bool write_value(std::uint16_t directory_id,std::string_view name,const Key &value,
                       std::vector<std::uint8_t> &data) const {
        const auto key=find_key(directory_id,name,data);
        if(!key || key->type!=value.type || value.type<2 || value.type>4)return false;
        if(value.type!=2 && value.payload.size()>key->capacity)return false;
        const auto &directory=directories_.at(directory_id);
        std::vector<std::uint8_t> bytes;
        for(auto block:directory.blocks)bytes.insert(bytes.end(),data.begin()+std::size_t(block)*512,data.begin()+(std::size_t(block)+1)*512);
        const auto count=std::max<std::uint32_t>(directory.child_count,read(bytes,8,2)-1);
        bool found=false;
        for(std::size_t i=1;i<=count;++i){
            const auto offset=i*32;std::string actual;
            for(unsigned j=0;j<27 && bytes[offset+1+j];++j)actual.push_back(char(bytes[offset+1+j]));
            if(actual==name){
                if(value.type==2){
                    for(unsigned j=0;j<4;++j)bytes[offset+28+j]=std::uint8_t(value.integer_value>>(j*8));
                }else{
                    const auto start=std::size_t(bytes[offset+31])*32;
                    std::copy(value.payload.begin(),value.payload.end(),bytes.begin()+start);
                    for(unsigned j=0;j<2;++j)bytes[offset+28+j]=std::uint8_t(value.payload.size()>>(j*8));
                }
                found=true;break;
            }
        }
        if(!found)throw std::runtime_error("Validated Registry key disappeared");
        std::fill(bytes.begin()+14,bytes.begin()+18,std::uint8_t{});
        auto digest=RegistryHash(bytes);std::uint32_t folded=0;
        for(unsigned i=0;i<20;++i)folded^=std::uint32_t(digest.bytes[i])<<((i/5)*8);
        for(unsigned j=0;j<4;++j)bytes[14+j]=std::uint8_t(folded>>(j*8));
        for(std::size_t i=0;i<directory.blocks.size();++i)
            std::copy_n(bytes.begin()+i*512,512,data.begin()+std::size_t(directory.blocks[i])*512);
        return true;
    }
    // Append within the existing directory's owned blocks. The actual original
    // PRX allocation case changes DREG metadata only; IREG remains byte-identical.
    // No new category, data-block growth, deletion/reuse or format conversion.
    bool allocate_value(std::uint16_t directory_id,std::string_view name,const Key &value,
                        std::vector<std::uint8_t> &data,Key *allocated=nullptr,bool internal_directory=false) const {
        if(name.empty() || name.size()>27 || name.find('\0')!=std::string_view::npos ||
           value.type<(internal_directory?1:2) || value.type>4 || find_key(directory_id,name,data))return false;
        auto seeded=data;
        if(!initialize_directory(directory_id,seeded))return false;
        const auto &directory=directories_.at(directory_id);
        std::vector<std::uint8_t> bytes;
        for(auto block:directory.blocks)bytes.insert(bytes.end(),seeded.begin()+std::size_t(block)*512,seeded.begin()+(std::size_t(block)+1)*512);
        const std::size_t slots=bytes.size()/32;
        const auto count=read(bytes,8,2),free_count=read(bytes,6,2),free_data=read(bytes,10,2),last=read(bytes,12,2);
        if(!count || count>=slots || read(bytes,0,2)!=slots-1 || read(bytes,2,2)!=directory.blocks.size() ||
           read(bytes,4,2)!=32 || last!=count-1 || directory.child_count>last || free_data>=slots)return false;
        const std::size_t capacity=value.type==1?0:value.type==2?4:value.capacity;
        if(value.type!=2 && (capacity%32 || capacity>bytes.size() || value.payload.size()>capacity || value.payload.size()>65535))return false;
        const std::size_t value_slots=value.type==2?0:capacity/32;
        if(value_slots>255 || free_count<value_slots+1 || value_slots>free_data+1)return false;
        const std::size_t start=value_slots?free_data+1-value_slots:0;
        const std::size_t row=count;
        if(value_slots && start<=row)return false;
        auto used=[&](std::size_t n){return (bytes[18+n/8]&(0x80u>>(n%8)))!=0;};
        // Validate the allocation bitmap against all existing descriptors/value
        // spans, so stale or inconsistent free metadata cannot overwrite a key.
        std::vector<bool> occupied(slots,false);
        for(std::size_t n=0;n<count;++n)occupied[n]=true;
        for(std::size_t n=1;n<count;++n){
            auto type=bytes[n*32];if(type!=3 && type!=4)continue;
            const std::size_t first=bytes[n*32+31],length=bytes[n*32+30];
            if(first>slots || length>slots-first)return false;
            for(std::size_t j=first;j<first+length;++j){if(occupied[j])return false;occupied[j]=true;}
        }
        std::size_t observed_free=0;
        for(std::size_t n=0;n<slots;++n){if(used(n)!=occupied[n])return false;observed_free+=!occupied[n];}
        if(observed_free!=free_count || used(row))return false;
        for(std::size_t n=start;value_slots && n<start+value_slots;++n)if(used(n))return false;
        auto put=[&](std::size_t offset,std::uint32_t v,unsigned width){for(unsigned j=0;j<width;++j)bytes[offset+j]=std::uint8_t(v>>(j*8));};
        auto mark=[&](std::size_t n){bytes[18+n/8]|=std::uint8_t(0x80u>>(n%8));};
        std::fill_n(bytes.begin()+row*32,32,std::uint8_t{});
        bytes[row*32]=value.type;std::copy(name.begin(),name.end(),bytes.begin()+row*32+1);
        if(value.type==2)put(row*32+28,value.integer_value,4);
        else {
            put(row*32+28,(std::uint32_t)value.payload.size(),2);
            bytes[row*32+30]=(std::uint8_t)value_slots;bytes[row*32+31]=(std::uint8_t)start;
            std::copy(value.payload.begin(),value.payload.end(),bytes.begin()+start*32);
        }
        mark(row);for(std::size_t n=start;value_slots && n<start+value_slots;++n)mark(n);
        put(6,free_count-(std::uint32_t)value_slots-1,2);put(8,count+1,2);
        put(10,free_data-(std::uint32_t)value_slots,2);put(12,(std::uint32_t)row,2);
        std::fill(bytes.begin()+14,bytes.begin()+18,std::uint8_t{});
        const auto digest=RegistryHash(bytes);std::uint32_t folded=0;
        for(unsigned j=0;j<20;++j)folded^=std::uint32_t(digest.bytes[j])<<((j/5)*8);
        put(14,folded,4);
        auto changed=std::move(seeded);
        for(std::size_t n=0;n<directory.blocks.size();++n)
            std::copy_n(bytes.begin()+n*512,512,changed.begin()+std::size_t(directory.blocks[n])*512);
        auto checked=find_key(directory_id,name,changed);
        if(!checked || checked->type!=value.type || checked->capacity!=capacity ||
           (value.type==2?checked->integer_value!=value.integer_value:checked->payload!=value.payload))return false;
        if(allocated)*allocated=std::move(*checked);
        data.swap(changed);return true;
    }
    bool write_integer(std::uint16_t directory_id,std::string_view name,std::uint32_t value,
                       std::vector<std::uint8_t> &data) const {
        Key key;key.type=2;key.integer_value=value;
        return write_value(directory_id,name,key,data);
    }
#endif
};
#undef PSP_REGISTRY_KEY_FAMILY
}
