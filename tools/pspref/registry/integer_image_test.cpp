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
int main(int argc,char **argv){
    try{
        if(argc!=4)throw std::runtime_error("Use index, before-data and original after-data");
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
        std::cout<<"Original file effect matched; two malformed checksums and missing-key write rejected\n";
        return 0;
    }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
