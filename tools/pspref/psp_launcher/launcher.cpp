// SPDX-License-Identifier: MIT
// Thin shared recomp-ui provider; Python remains the typed runtime authority.
#include "recomp_launcher.h"
#include "launcher_profile.h"
#include "host.h"
#include "sha256_stream.h"
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <sstream>
#include <vector>
#include <cstring>
#include <set>
#include <SDL.h>
#ifndef __SWITCH__
#include "standalone_bootstrap.h"
#endif
PspLauncherHost* pspllr_launcher_host=nullptr;
struct Choice{std::string value,label;};
struct Option{std::string id,label,value,initial;std::vector<Choice> choices;};
struct Feature{std::string id,title,description;bool enabled=false;std::vector<Option> options;std::string status;bool notice=false;std::vector<std::string> conflicts;};
struct Catalog{std::string target,title,image,plain,identity,error,cover,serial,region,boot;uint64_t image_bytes=0;PspLauncherHost host;RecompLauncherCSettings settings{};std::vector<Feature> features;std::vector<Choice> renderers;};
static Catalog* active=nullptr;
template<size_t N>static void put(char (&out)[N],const std::string& value){if(value.size()>=N)throw std::runtime_error("Launcher field too long");std::memcpy(out,value.c_str(),value.size()+1);}
static std::string unhex(const std::string& value){
    if(value=="-")return {};if(value.size()>8192||value.size()%2)throw std::runtime_error("Invalid launcher field");std::string out;
    auto digit=[](char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};
    for(size_t i=0;i<value.size();i+=2){int a=digit(value[i]),b=digit(value[i+1]);if(a<0||b<0||!(a||b))throw std::runtime_error("Invalid launcher UTF8 field");out+=char(a*16+b);}return out;
}
static std::string hex(const std::string& value){if(value.empty())return "-";std::string out;for(unsigned char c:value){out+="0123456789abcdef"[c>>4];out+="0123456789abcdef"[c&15];}return out;}
static Feature* find(Catalog& c,const char* id){for(auto& f:c.features)if(f.id==id)return &f;return nullptr;}
static Option* find(Feature* f,const char* id){if(f)for(auto& o:f->options)if(o.id==id)return &o;return nullptr;}
static int number(const std::string& value,int maximum){if(value.empty()||value.size()>3||value.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("Invalid numeric launcher field");int n=std::stoi(value);if(n>maximum)throw std::runtime_error("Launcher number outside range");return n;}
static Catalog read_catalog(const std::filesystem::path& path){
    if(std::filesystem::file_size(path)>32*1024*1024)throw std::runtime_error("Oversized launcher catalog");
    std::ifstream input(path);Catalog c;c.settings.enable_audio=1;c.settings.volume=100;c.settings.audio_freq=44100;c.settings.window_scale=2;
    std::string line;bool header=false,end=false;unsigned lines=0;std::set<std::string> seen;
    while(std::getline(input,line)){
        if(++lines>300000||line.size()>16384||end)throw std::runtime_error("Invalid catalog bounds");
        std::istringstream stream(line);std::vector<std::string> t;std::string field;while(stream>>field)t.push_back(field);
        if(!header){if(t!=std::vector<std::string>{"pspllr-launcher","2"})throw std::runtime_error("Invalid catalog schema");header=true;continue;}
        auto x=[&](size_t i){return unhex(t.at(i));};if(t.empty())throw std::runtime_error("Empty catalog row");
        if(t[0]=="target"||t[0]=="image"||t[0]=="paths"||t[0]=="audio"||t[0]=="input"||t[0]=="controller"||t[0]=="cover"||t[0]=="admission")if(!seen.insert(t[0]).second)throw std::runtime_error("Duplicate catalog field");
        if(t[0]=="target"&&t.size()==3){c.target=x(1);c.title=x(2);}
        else if(t[0]=="image"&&t.size()==3){c.image=x(1);c.identity=t[2];}
        else if(t[0]=="admission"&&t.size()==5){
            if(t[1].empty()||t[1].size()>10||t[1].find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("Invalid input size");
            c.image_bytes=std::stoull(t[1]);c.serial=x(2);c.region=x(3);c.boot=x(4);
            if(!c.image_bytes||c.image_bytes>2147483648ull||c.serial.empty()||c.serial.size()>15||c.region.empty()||c.region.size()>15||(c.boot!="image"&&c.boot!="vsh"))throw std::runtime_error("Invalid input admission");
        }
        else if(t[0]=="paths"&&t.size()==4&&(t[3]=="0"||t[3]=="1")){put(c.host.memstick,x(1));put(c.host.nand,x(2));c.host.nand_locked=t[3]=="1";}
        else if(t[0]=="audio"&&t.size()==3){c.settings.enable_audio=number(t[1],1);c.settings.volume=number(t[2],100);}
        else if(t[0]=="input"&&t.size()==3){c.host.input_source=number(t[1],4);c.host.gamepad_index=number(t[2],3);}
        else if(t[0]=="controller"&&t.size()==4){put(c.host.controller_guid,x(1));put(c.host.controller_path,x(2));put(c.host.controller_name,x(3));}
        else if(t[0]=="renderer"&&t.size()==4&&c.renderers.size()<8&&(t[3]=="0"||t[3]=="1")){c.renderers.push_back({x(1),x(2)});if(t[3]=="1"){if(c.settings.renderer_id[0])throw std::runtime_error("Two renderers chosen");put(c.settings.renderer_id,x(1));}}
        else if(t[0]=="cover"&&t.size()==2){c.cover=x(1);if(!c.cover.empty()&&c.cover!="assets/img/boxart.jpg")throw std::runtime_error("Unsupported target cover path");}
        else if(t[0]=="feature"&&t.size()==5&&c.features.size()<1024){if(find(c,x(1).c_str())||(t[4]!="0"&&t[4]!="1"))throw std::runtime_error("Invalid feature");c.features.push_back({x(1),x(2),x(3),t[4]=="1",{}});}
        else if(t[0]=="status"&&t.size()==4){auto* f=find(c,x(1).c_str());if(!f||!f->status.empty()||(t[3]!="0"&&t[3]!="1"))throw std::runtime_error("Invalid mod status");f->status=x(2);f->notice=t[3]=="1";if(f->notice)f->enabled=false;}
        else if(t[0]=="conflict"&&t.size()==3){auto* a=find(c,x(1).c_str());auto* b=find(c,x(2).c_str());if(!a||!b||a==b)throw std::runtime_error("Invalid mod conflict");a->conflicts.push_back(b->id);b->conflicts.push_back(a->id);}
        else if(t[0]=="option"&&t.size()==6){auto* f=find(c,x(1).c_str());if(!f||f->options.size()>=4||find(f,x(2).c_str()))throw std::runtime_error("Invalid option");f->options.push_back({x(2),x(3),x(4),x(5),{}});}
        else if(t[0]=="choice"&&t.size()==5){auto* o=find(find(c,x(1).c_str()),x(2).c_str());if(!o||o->choices.size()>=8)throw std::runtime_error("Invalid choice");o->choices.push_back({x(3),x(4)});}
        else if(t==std::vector<std::string>{"end"})end=true;
        else throw std::runtime_error("Unknown launcher record");
    }
    if(!end||!seen.count("target")||!seen.count("image")||!seen.count("paths")||!seen.count("audio")||!seen.count("input")||c.title.empty()||!seen.count("admission")||c.target.empty()||c.target.size()>64||c.target.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-")!=std::string::npos||c.identity.size()!=64||c.identity.find_first_not_of("0123456789abcdef")!=std::string::npos)throw std::runtime_error("Incomplete launcher catalog");
    c.host.xmb=c.boot=="vsh";if(c.host.xmb!=(c.target=="xmb"))throw std::runtime_error("Invalid target boot contract");
    if(c.host.xmb&&!c.cover.empty())throw std::runtime_error("Title cover is unavailable for XMB");
    for(auto& f:c.features)for(auto& o:f.options)if(std::none_of(o.choices.begin(),o.choices.end(),[&](auto& choice){return choice.value==o.value;}))throw std::runtime_error("Unsupported persisted option");return c;
}
static int count(void* p){return int(((Catalog*)p)->features.size());}
static int package_get(void* p,int i,RecompLauncherCModPackage* out){auto& c=*(Catalog*)p;if(!out||i<0||size_t(i)>=c.features.size())return 0;auto& f=c.features[i];*out={};put(out->id,f.id);put(out->name,f.title);put(out->version,f.notice?"":"1.0.0");put(out->description,f.description);put(out->status,f.status.empty()?"Built in":f.status);out->enabled=f.enabled;out->has_error=f.notice;return 1;}
static int feature_get(void* p,int i,RecompLauncherCModFeature* out){auto& c=*(Catalog*)p;if(!out||i<0||size_t(i)>=c.features.size())return 0;auto& f=c.features[i];*out={};put(out->id,"main");put(out->package_id,f.id);put(out->name,f.title);put(out->package_name,f.title);put(out->package_version,f.notice?"":"1.0.0");put(out->description,f.description);put(out->group,f.notice?"Mod package notices":!f.status.empty()?"Runtime plans":f.options.empty() && f.id.rfind("psp.",0)!=0?"Gameplay":"Presentation");put(out->status,f.status);out->has_error=f.notice;out->enabled=f.enabled;out->option_count=int(f.options.size());if(f.id=="psp.presentation.frame-interpolation")out->channel=RECOMP_MOD_CHANNEL_EXPERIMENTAL;return 1;}
static int option_get(void* p,const char* package,const char*,int i,RecompLauncherCModOption* out){auto* f=find(*(Catalog*)p,package);if(!f||!out||i<0||size_t(i)>=f->options.size())return 0;auto& o=f->options[i];*out={};put(out->id,o.id);put(out->label,o.label);put(out->value,o.value);put(out->default_value,o.initial);out->type=RECOMP_MOD_OPTION_CHOICE;out->choice_count=int(o.choices.size());return 1;}
static int choice_get(void* p,const char* package,const char*,const char* id,int i,RecompLauncherCModChoice* out){auto* o=find(find(*(Catalog*)p,package),id);if(!o||!out||i<0||size_t(i)>=o->choices.size())return 0;*out={};put(out->value,o->choices[i].value);put(out->label,o->choices[i].label);return 1;}
static int enable(void* p,const char* package,const char*,int on){auto& c=*(Catalog*)p;auto* f=find(c,package);if(!f||f->notice||(on!=0&&on!=1))return 0;c.error.clear();if(on)for(const auto& id:f->conflicts){auto* other=find(c,id.c_str());if(other&&other->enabled){c.error=f->title+" conflicts with "+other->title+". Turn one off.";return 0;}}f->enabled=on!=0;return 1;}
static int package_enable(void* p,const char* package,int on){return enable(p,package,"main",on);}
static int option_set(void* p,const char* package,const char*,const char* id,const char* value){auto* o=find(find(*(Catalog*)p,package),id);if(!o||!value||std::none_of(o->choices.begin(),o->choices.end(),[&](auto& c){return c.value==value;}))return 0;o->value=value;return 1;}
#ifdef __SWITCH__
#include "../switch/launcher.inl"
#else
using Report=int(*)(void*,float,const char*);
struct Answer{bool ok=false;std::string text,kind;};
// The Python host that started this menu owns disc images (pspllr_launcher.py run_menu): it checks a chosen file and
// makes the plain ISO of a compressed one. One question at a time, over this program's standard streams.
static Answer ask_host(const char* question,const std::string& image,Report report=nullptr,void* context=nullptr){
    static std::mutex one;std::lock_guard<std::mutex> lock(one);
    std::cout<<"pspllr-ask "<<question<<' '<<hex(image)<<std::endl;
    std::string line;bool cancelled=false;
    while(std::getline(std::cin,line)){
        std::istringstream stream(line);std::vector<std::string> t;std::string field;while(stream>>field)t.push_back(field);
        if(t.size()==3&&t[0]=="progress"){
            if(report&&!cancelled&&!report(context,float(std::atoi(t[1].c_str()))/1000.0f,unhex(t[2]).c_str())){cancelled=true;std::cout<<"pspllr-cancel"<<std::endl;}
        }
        else if(t.size()==3&&t[0]=="ready")return {true,unhex(t[1]),t[2]};
        else if(t.size()==2&&t[0]=="refused")return {false,unhex(t[1]),{}};
        else break;
    }
    return {false,"The game's own files are incomplete: the menu got no answer about the disc image.",{}};
}
// The answer about the picked file, for the two calls the shared launcher makes on one pick.
static const Answer& check_image(const std::string& image,bool again){
    static Answer answer;static std::string asked;
    if(again||asked!=image){answer=ask_host("check",image);asked=image;}
    return answer;
}
static int identify(void*,const char* image,RecompLauncherCRomIdentity* out){
    if(!image||!*image)return 0;
    const auto& answer=check_image(image,true);
    if(!answer.ok){put(out->headline,"This file cannot be used");put(out->detail,answer.text);return 0;}
    if(answer.kind!="iso"){put(out->headline,"Compressed disc image");put(out->detail,"Play uncompresses it once, into UserData/Image, and checks it. Your file stays as it is.");}
    return 1;
}
// The Save row of the Game card. A PSP save is a folder, and the host keeps the title's (pspllr_saves.py).
struct SaveRow{std::string folder,shown,said;};
static SaveRow save_row;
static void read_saves(){
    const auto text=ask_host("saves","").text;const auto line=text.find('\n');
    save_row.shown=text.substr(0,line);save_row.said=line==std::string::npos?"":text.substr(line+1);
}
static int change_saves(const char* question,const char* source,char* message,size_t size){
    const auto answer=ask_host(question,source);std::snprintf(message,size,"%s",answer.text.c_str());read_saves();return answer.ok?0:1;
}
static int import_save(void*,const char* source,char* message,size_t size){return change_saves("import-save",source,message,size);}
static int clear_saves(void*,char* message,size_t size){return change_saves("clear-saves","",message,size);}
static const char* shown_saves(void*){return save_row.shown.c_str();}
static int verify(const char* image,RecompLauncherCDiscVerify* out){
    if(!out||!active)return 0;*out={};out->verdict=3;
    try{if(!image)return 1;
        if(!active->host.xmb){
            // 1: the whole image matches. 2: a compressed one whose size and disc id match; Play uncompresses and checks it.
            const auto& answer=check_image(image,false);
            if(!answer.ok)return 1;
            out->iso_ok=1;out->verdict=answer.kind=="iso"?1:2;put(out->serial,active->serial);put(out->region,active->region);return 1;
        }
        const auto path=std::filesystem::u8path(image);const auto bytes=std::filesystem::file_size(path);const auto digest=psp_file_sha256(path);
        if(bytes!=active->image_bytes||digest!=active->identity)return 1;out->iso_ok=1;out->verdict=1;put(out->serial,active->serial);put(out->region,active->region);}catch(const std::exception&){}return 1;
}
static int commit_with_progress(void* p,const char* image,Report report,void* context){auto& c=*(Catalog*)p;c.error.clear();c.plain.clear();RecompLauncherCDiscVerify checked{};
    for(const auto& f:c.features)if(f.enabled)for(const auto& id:f.conflicts){auto* other=find(c,id.c_str());if(other&&other->enabled){c.error=f.title+" conflicts with "+other->title+". Turn one off.";return 0;}}
    if(c.host.xmb&&(!c.host.memstick[0]||!c.host.nand[0])){c.error="Choose native Memory Stick and NAND profile folders.";return 0;}
    if(c.host.xmb){if(!verify(image,&checked)||checked.verdict!=1){c.error="Choose the matching VSH module.";return 0;}return 1;}
    const auto answer=ask_host("prepare",image?image:"",report,context);
    (answer.ok?c.plain:c.error)=answer.text;return answer.ok;
}
static int commit(void* p,const char* image){return commit_with_progress(p,image,nullptr,nullptr);}
static int get_input(void* p,RecompLauncherCHostInput* out){
    if(!p||!out)return 0;auto& h=*(PspLauncherHost*)p;*out={};out->source=h.input_source;out->gamepad_index=h.gamepad_index;
    put(out->controller_guid,h.controller_guid);put(out->controller_path,h.controller_path);put(out->controller_name,h.controller_name);return 1;
}
static int set_input(void* p,const RecompLauncherCHostInput* in){
    if(!p||!in||in->source<0||in->source>4||in->gamepad_index<0||in->gamepad_index>3)return 0;
    if(!std::memchr(in->controller_guid,0,sizeof(in->controller_guid))||!std::memchr(in->controller_path,0,sizeof(in->controller_path))||!std::memchr(in->controller_name,0,sizeof(in->controller_name)))return 0;
    if(in->source==4&&(std::strlen(in->controller_guid)!=32||std::strspn(in->controller_guid,"0123456789abcdef")!=32||!in->controller_path[0]))return 0;
    auto& h=*(PspLauncherHost*)p;h.input_source=in->source;h.gamepad_index=in->gamepad_index;
    put(h.controller_guid,in->controller_guid);put(h.controller_path,in->controller_path);put(h.controller_name,in->controller_name);return 1;
}
static const char* field_changed(void* p,int i){
    auto& h=*(PspLauncherHost*)p;static std::string path;
    if(i!=1||!h.xmb)return nullptr;
    path=(std::filesystem::u8path(h.nand)/"flash0/vsh/module/vshmain.prx").u8string();return path.c_str();
}
static const char* last_error(void* p){return ((Catalog*)p)->error.c_str();}
static void save(const Catalog& c,const std::filesystem::path& output,int action,const char* image){
    if(std::filesystem::exists(output))throw std::runtime_error("Launcher result already exists");std::ofstream out(output,std::ios::binary);
    out<<"pspllr-launcher-result 1\naction "<<action<<"\nimage "<<hex(image?image:c.image)<<"\npaths "<<hex(c.host.memstick)<<' '<<hex(c.host.nand)
       <<"\naudio "<<c.settings.enable_audio<<' '<<c.settings.volume<<"\ninput "<<c.host.input_source<<' '<<c.host.gamepad_index
       <<"\ncontroller "<<hex(c.host.controller_guid)<<' '<<hex(c.host.controller_path)<<' '<<hex(c.host.controller_name)<<'\n';
    if(!c.renderers.empty())out<<"renderer "<<hex(c.settings.renderer_id)<<'\n';
    for(auto& f:c.features){out<<"feature "<<hex(f.id)<<' '<<f.enabled<<'\n';for(auto& o:f.options)out<<"option "<<hex(f.id)<<' '<<hex(o.id)<<' '<<hex(o.value)<<'\n';}
    out<<"end\n";out.close();if(!out)throw std::runtime_error("Cannot persist launcher result");
}
int main(int argc,char** argv){try{
    if(argc==1 || (argc==2 && !std::strcmp(argv[1],"--unattended"))){
        char *base=SDL_GetBasePath();if(!base)throw std::runtime_error("Cannot resolve launcher package root");
        const auto root=std::filesystem::u8path(base);SDL_free(base);
        auto environment=PspllrStandalone::ReadEnvironment();environment.unattended=argc==2;
        return PspllrStandalone::Run(PspllrStandalone::PackagePlan(root,PspllrStandalone::Executable(root,argv[0]),environment));
    }
    if(argc!=4&&argc!=5)throw std::runtime_error("Usage: pspllr_launcher catalog result assets [--validate]");
    Catalog c=read_catalog(std::filesystem::u8path(argv[1]));active=&c;pspllr_launcher_host=&c.host;
    if(argc==5){if(std::strcmp(argv[4],"--validate"))throw std::runtime_error("Unknown launcher check");save(c,std::filesystem::u8path(argv[2]),1,c.image.c_str());return 0;}
    RecompLauncherCModProvider mods{};mods.ctx=&c;mods.package_count=count;mods.package_get=package_get;mods.set_enabled=package_enable;mods.feature_count=count;mods.feature_get=feature_get;mods.feature_option_get=option_get;mods.feature_choice_get=choice_get;mods.feature_enable=enable;mods.feature_set_option=option_set;mods.commit=commit;mods.commit_worker_safe=1;mods.commit_with_progress=commit_with_progress;mods.last_error=last_error;
    RecompLauncherCGameInfo game{};launcher_profile_apply("psp",&game);game.name=c.title.c_str();game.region="PSP-1000";game.mods=&mods;game.disc_verify=verify;game.num_players=1;game.lock_device=0;game.hide_rebind=1;game.host_persists_paths=1;
    // Only the system menu, which is firmware itself, starts from a module and a NAND folder (its [input] and boot target
    // say so). A game needs its disc and nothing else, so nothing here may name firmware for one,
    // and its saves are in one place, behind the Save row.
    static const char* const files[]={"*.iso","*.cso","*.zso","*.chd","*.zip"};
    if(!c.host.xmb){game.rom_noun="Game";game.rom_patterns=files;game.num_rom_patterns=5;game.rom_filter_desc="PSP disc image (ISO, CSO, ZSO, CHD, ZIP)";}
    game.boxart_path=c.cover.empty()?nullptr:c.cover.c_str();
    std::vector<const char*> renderer_ids,renderer_labels;
    for(const auto& r:c.renderers){renderer_ids.push_back(r.value.c_str());renderer_labels.push_back(r.label.c_str());}
    if(!renderer_ids.empty()){game.has_renderer=1;game.renderer_ids=renderer_ids.data();game.renderer_labels=renderer_labels.data();game.num_renderers=int(renderer_ids.size());game.renderer_note="Applies the next time the game starts.";}
    RecompLauncherCHostField fields[]={
        {"Memory Stick","Native saves remain in this folder. Existing saves are retained.",c.host.memstick,sizeof(c.host.memstick),0},
        {"Initial NAND source","NAND is copied into the private profile on first play. An initialized profile is retained.",c.host.nand,sizeof(c.host.nand),c.host.nand_locked?1:0}};
    RecompLauncherCNativeSaveHost saves{};saves.import_file=import_save;saves.clear=clear_saves;saves.shown=shown_saves;
    if(!c.host.xmb){
        read_saves();saves.said=save_row.said.empty()?nullptr:save_row.said.c_str();
        save_row.folder=(std::filesystem::u8path(c.host.memstick)/"PSP"/"SAVEDATA").u8string();game.sram_path=save_row.folder.c_str();game.native_save_host=&saves;
        game.rom_identify=identify;
    }
    RecompLauncherCHostControls controls{};controls.ctx=&c.host;controls.system_title="PSP storage and controls";
    controls.fields=fields;controls.field_count=c.host.xmb?2:0;controls.field_changed=field_changed;controls.get_input=get_input;controls.set_input=set_input;
    controls.input_help="Keyboard: arrows, Cross X, Circle A, Square Z, Triangle S, L/R Q/W, Start Enter, Select right Shift. Focus controls gameplay input.";
    controls.show_audio_enable=1;controls.hide_skip_launcher=1;
    recomp_launcher_set_host_controls(&controls);
    char image[4096]{};int result=recomp_launcher_run_window(c.title.c_str(),&c.settings,&game,argv[3],c.image.c_str(),image,sizeof(image));
    recomp_launcher_set_host_controls(nullptr);
    if(result==0&&!c.plain.empty())put(image,c.plain);
    save(c,std::filesystem::u8path(argv[2]),result,image[0]?image:c.image.c_str());return result==RECOMP_LAUNCHER_RESULT_UNAVAILABLE?2:0;
}catch(const std::exception& e){std::fprintf(stderr,"[PSPLLR launcher] %s\n",e.what());if(argc==1)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"PSPLLR launcher",e.what(),nullptr);return 2;}}

#endif
