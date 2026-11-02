// SPDX-License-Identifier: GPL-3.0-or-later
// Compare the codec with actual original-firmware file effects, not a model.
#include "registry_integer_image.h"
#include <fstream>
#include <iostream>
#include <iterator>
static std::vector<std::uint8_t> file(const char *p){
    std::ifstream f(p,std::ios::binary);
    if(!f)throw std::runtime_error("Cannot read fixture");
    return {std::istreambuf_iterator<char>(f),{}};
}
static void require(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
// Independent wire-level write mask: only payload bytes, its size and the
// directory checksum may differ. In particular, shortened-value slack is saved.
static void require_preserved(const std::vector<std::uint8_t> &index,const std::vector<std::uint8_t> &before,
    const std::vector<std::uint8_t> &after,std::uint16_t id,const std::string &name,std::size_t size){
    auto u16=[](const auto &b,std::size_t o){return unsigned(b[o])|(unsigned(b[o+1])<<8);};
    const auto dir=92+std::size_t(id)*58;
    const auto blocks=u16(index,dir+12);
    auto physical=[&](std::size_t o){return std::size_t(u16(index,dir+44+(o/512)*2))*512+o%512;};
    auto byte=[&](std::size_t o){return before[physical(o)];};
    const auto count=std::max(u16(index,dir+10),unsigned(byte(8))+(unsigned(byte(9))<<8)-1);
    std::vector<bool> allowed(before.size());
    for(unsigned i=14;i<18;++i)allowed[physical(i)]=true;
    bool found=false;
    for(unsigned i=1;i<=count;++i){
        const auto row=std::size_t(i)*32;std::string actual;
        for(unsigned j=0;j<27 && byte(row+1+j);++j)actual.push_back(char(byte(row+1+j)));
        if(actual!=name)continue;
        allowed[physical(row+28)]=allowed[physical(row+29)]=true;
        const auto start=std::size_t(byte(row+31))*32;
        require(start+size<=blocks*512,"Write-mask range outside directory");
        for(std::size_t j=0;j<size;++j)allowed[physical(start+j)]=true;
        found=true;break;
    }
    require(found && before.size()==after.size(),"Write-mask key or size mismatch");
    for(std::size_t i=0;i<before.size();++i)
        if(!allowed[i])require(before[i]==after[i],"Unknown/slack/unrelated byte changed");
}
int main(int argc,char **argv){
    try{
        if(argc!=4 && argc!=5)throw std::runtime_error("Use index, before-data, original integer after-data and optional original allocation after-data");
        auto index=file(argv[1]),before=file(argv[2]),expected=file(argv[3]);
        native_registry::RegistryImage image(index,before);
        auto values=image.integers(before);auto id=image.find_directory("/CONFIG/PHOTO");
        require(id.has_value(),"Missing owned Photo directory");
        require(values.at("/CONFIG/PHOTO").at("slideshow_speed")==1,"Wrong original caller start");
        auto actual=before;
        require(image.write_integer(*id,"slideshow_speed",0,actual),"Existing integer update rejected");
        require(actual==expected,"Data/checksum differs from actual original firmware");
        auto unchanged=actual;require(!image.write_integer(*id,"__missing__",0,actual) && actual==unchanged,"Missing key changed bytes");
        unsigned rejected=0;
        auto bad=index;bad[8]^=1;
        try{native_registry::RegistryImage invalid(bad,before);}catch(const std::exception &){++rejected;}
        bad=before;bad[1596]^=1;
        try{native_registry::RegistryImage invalid(index,bad);(void)invalid.integers(bad);}catch(const std::exception &){++rejected;}
        require(rejected==2,"Malformed checksum accepted");
        unsigned strings=0,binaries=0;
        const auto initial=image.values(before);
        for(const auto &directory:initial){
            const auto category=image.find_directory(directory.first);
            require(category.has_value(),"Typed category missing");
            for(const auto &entry:directory.second){
                const auto &key=entry.second;
                if(key.type!=3 && key.type!=4)continue;
                if(key.type==3)++strings;else ++binaries;
                auto changed=key;
                // Full capacity is fixed by the existing record, not a new allocation.
                changed.payload.assign(key.capacity,0xa5);
                auto bytes=before;
                require(image.write_value(*category,entry.first,changed,bytes),"Typed capacity-sized write rejected");
                require_preserved(index,before,bytes,*category,entry.first,changed.payload.size());
                native_registry::RegistryImage reload(index,bytes);
                auto got=reload.find_key(*category,entry.first,bytes);
                require(got && got->type==key.type && got->capacity==key.capacity && got->payload==changed.payload,"Typed reload differs");
                const auto all=reload.values(bytes);
                for(const auto &otherDirectory:initial)for(const auto &other:otherDirectory.second){
                    if(otherDirectory.first==directory.first && other.first==entry.first)continue;
                    const auto &same=all.at(otherDirectory.first).at(other.first);
                    require(same.type==other.second.type && same.integer_value==other.second.integer_value &&
                        same.payload==other.second.payload && same.capacity==other.second.capacity,"Unrelated typed value changed");
                }
                auto untouched=bytes;
                changed.payload.push_back(0);
                require(!image.write_value(*category,entry.first,changed,bytes) && bytes==untouched,"Over-capacity write changed image");
                changed=key;changed.type=key.type==3?4:3;
                require(!image.write_value(*category,entry.first,changed,bytes) && bytes==untouched,"Wrong type changed image");
                if(key.type==3 && key.capacity>=3){
                    changed=key;changed.payload.assign(std::min<std::size_t>(key.capacity,32),0xa5);
                    changed.payload[0]='e';changed.payload[1]='n';changed.payload[2]=0;
                    auto padded=before;
                    require(image.write_value(*category,entry.first,changed,padded),"Padded string rejected");
                    require(image.find_key(*category,entry.first,padded)->payload==changed.payload,"String padding/declared length normalized");
                    require_preserved(index,before,padded,*category,entry.first,changed.payload.size());
                }
                changed=key;changed.payload=key.type==3 && key.capacity?std::vector<std::uint8_t>{0}:std::vector<std::uint8_t>{};
                require(image.write_value(*category,entry.first,changed,bytes),"Typed shrink rejected");
                require_preserved(index,untouched,bytes,*category,entry.first,changed.payload.size());
                require(image.find_key(*category,entry.first,bytes)->payload==changed.payload,"Typed shrink reload differs");
                // Only this directory's owned blocks may be published by a flush.
                std::set<std::uint16_t> owned(image.blocks(*category).begin(),image.blocks(*category).end());
                for(std::size_t pos=0;pos<before.size();++pos)
                    if(!owned.count(static_cast<std::uint16_t>(pos/512)))require(bytes[pos]==before[pos],"Unowned block changed");
            }
        }
        require(strings && binaries,"Typed fixture requires both string and binary keys");
        // The actual original Source39 caller accepted these exact byte counts.
        const auto strId=image.find_directory("/CONFIG/INFOBOARD"),binId=image.find_directory("/CONFIG/VIDEO");
        require(strId && binId,"Original typed caller categories missing");
        auto raw=before;auto str=*image.find_key(*strId,"locale_lang",raw);
        require(str.type==3 && str.capacity==32,"Original STR allocation differs");
        for(unsigned shape=0;shape<3;++shape){
            str.payload.assign(32,shape==0?0xa5:shape==1?'Q':'R');
            if(shape==0){str.payload[0]='e';str.payload[1]='n';str.payload[2]=0;}
            if(shape==2)str.payload[31]=0;
            auto prior=raw;
            require(image.write_value(*strId,"locale_lang",str,raw),"Original accepted STR shape rejected");
            native_registry::RegistryImage fresh(index,raw);
            require(fresh.find_key(*strId,"locale_lang",raw)->payload==str.payload,"Original STR shape normalized");
            require_preserved(index,prior,raw,*strId,"locale_lang",str.payload.size());
        }
        auto bin=*image.find_key(*binId,"menu_language",raw);
        require(bin.type==4 && bin.capacity==32,"Original BIN allocation differs");
        for(const auto &payload:{std::vector<std::uint8_t>{0x5a,0,0xe1},std::vector<std::uint8_t>{0x5a,0}}){
            bin.payload=payload;auto prior=raw;
            require(image.write_value(*binId,"menu_language",bin,raw),"Original accepted BIN size rejected");
            native_registry::RegistryImage fresh(index,raw);
            require(fresh.find_key(*binId,"menu_language",raw)->payload==payload,"Original BIN byte count differs");
            require_preserved(index,prior,raw,*binId,"menu_language",payload.size());
        }
        if(argc==5){
            // The Source42 original caller created these in this order. Compare
            // the complete DREG, including allocation metadata and slack bytes.
            auto bytes=before;
            const char *names[]={"__pspllr_i42","__pspllr_s42","__pspllr_b42"};
            const std::vector<std::uint8_t> payloads[]={
                {},{0x65,0x6e,0,0xa5,0xa5,0xa5,0xa5,0xa5},{0x5a,0,0xe1}};
            for(unsigned i=0;i<3;++i){
                native_registry::RegistryImage::Key value;
                value.type=std::uint8_t(i+2);value.capacity=i?32:4;
                if(i)value.payload.assign(i==1?8:3,0);
                require(image.allocate_value(*id,names[i],value,bytes),"Original new-key allocation rejected");
                const auto initial=image.find_key(*id,names[i],bytes);
                require(initial && initial->type==value.type && initial->integer_value==0 &&
                    initial->capacity==value.capacity && initial->payload==value.payload,"New key not zero initialized");
                if(i)value.payload=payloads[i];else value.integer_value=0x13572468;
                require(image.write_value(*id,names[i],value,bytes),"New-key value write rejected");
            }
            require(bytes==file(argv[4]),"Allocated complete image differs from original module");
            native_registry::RegistryImage reload(index,bytes);
            const auto all=reload.values(bytes);
            for(const auto &directory:initial)for(const auto &entry:directory.second){
                const auto &same=all.at(directory.first).at(entry.first);
                require(same.type==entry.second.type && same.integer_value==entry.second.integer_value &&
                    same.capacity==entry.second.capacity && same.payload==entry.second.payload,"Allocation changed existing key");
            }
            auto unchanged=bytes;
            native_registry::RegistryImage::Key bad;bad.type=2;bad.capacity=4;
            require(!image.allocate_value(*id,names[0],bad,bytes) && bytes==unchanged,"Duplicate allocation changed bytes");
            bad.type=3;bad.capacity=1024;bad.payload.assign(8,0);
            require(!image.allocate_value(*id,"__oversize__",bad,bytes) && bytes==unchanged,"Unsupported allocation changed bytes");
            std::cout<<"Original complete allocated INT/STR/BIN image matched; fresh parse, existing values and atomic rejection passed\n";
        }
        std::cout<<"Original integer file effect matched; "<<strings<<" string and "<<binaries
            <<" binary keys: full-capacity/raw STR, shrink, fresh image read, preserved unrelated values/blocks; type/size/checksum errors rejected; original STR3/BIN2 accepted shapes exact\n";
        return 0;
    }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
