// SPDX-License-Identifier: MIT
// Package/path admission and actual shell-free argv transport; no UI/game starts.
#include "standalone_bootstrap.h"
#include <cassert>
#include <chrono>
#include <iostream>
#ifdef _WIN32
#include <shellapi.h>
#else
#include <sys/wait.h>
#endif
using namespace PspllrStandalone;
static void file(const fs::path &p,const std::string &contents="fixture") {
    fs::create_directories(p.parent_path());std::ofstream out(p,std::ios::binary);out<<contents;assert(out.good());
}
template<class Fn> static void rejects(Fn fn) {bool rejected=false;try{fn();}catch(const std::exception&){rejected=true;}assert(rejected);}
int main(int argc,char **argv) {
    if(argc>1 && std::string(argv[1])=="-I") {
#ifdef _WIN32
        int count=0;wchar_t **values=CommandLineToArgvW(GetCommandLineW(),&count);assert(values);
        for(int i=0;i<count;++i)std::cout<<fs::path(values[i]).u8string()<<'\n';LocalFree(values);
#else
        for(int i=0;i<argc;++i)std::cout<<argv[i]<<'\n';
#endif
        return 0;
    }
    const auto scratch=fs::temp_directory_path()/fs::u8path("PSPLLR bootstrap Ω & $ test "+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto root=scratch/"package",menu=root/"PSPLLR Menu.exe";file(menu);file(root/"launcher-target.txt","mhx-ulus10068-v1.01\r\n");
    file(root/"tools/pspref/pspllr_launcher.py");file(root/"native/PSPLLR.exe");file(root/"native/PSPLLR");
    file(root/"python/pythonw.exe");file(root/"python/bin/python3");fs::create_directories(root/"assets");
    Environment env;env.home=scratch/"home";
    auto windows=PackagePlan(root,menu,env,true);assert(windows.profile==root/"UserData");assert(windows.arguments[0]==(root/"python/pythonw.exe").u8string());
    assert(windows.arguments.back()=="mhx-ulus10068-v1.01");
    env.unattended=true;assert(PackagePlan(root,menu,env,true).arguments.back()=="--unattended");env.unattended=false;
    assert(PackagePlan(fs::u8path(root.u8string()+"/"),menu,env,true).root==root);
    auto linuxPlan=PackagePlan(root,menu,env,false);assert(linuxPlan.profile==env.home/".local/share/pspllr/mhx-ulus10068-v1.01/UserData");
    env.xdgData=scratch/"xdg data";assert(PackagePlan(root,menu,env,false).profile==env.xdgData/"pspllr/mhx-ulus10068-v1.01/UserData");
#ifndef _WIN32
    fs::create_directory(scratch/"system-data");fs::create_directory_symlink(scratch/"system-data",scratch/"data-alias");
    env.xdgData=scratch/"data-alias";
    assert(PackagePlan(root,menu,env,false).profile==scratch/"system-data/pspllr/mhx-ulus10068-v1.01/UserData");
#endif
    env.profile=scratch/"existing profile";file(env.profile/"settings.ini","preserve saved choices");auto explicitProfile=PackagePlan(root,menu,env,false);assert(explicitProfile.profile==env.profile);
    env.profile.clear();env.xdgData="relative";rejects([&]{PackagePlan(root,menu,env,false);});env.xdgData.clear();env.home.clear();rejects([&]{PackagePlan(root,menu,env,false);});
    file(root/"launcher-target.txt","xmb\n");env.home=scratch/"home";assert(PackagePlan(root,menu,env,false).target=="xmb");
    file(root/"launcher-target.txt","xmb\n--runtime injected");rejects([&]{PackagePlan(root,menu,env,false);});
    file(root/"launcher-target.txt",std::string(65,'x'));rejects([&]{PackagePlan(root,menu,env,false);});file(root/"launcher-target.txt","xmb\n");
    fs::remove(root/"python/pythonw.exe");rejects([&]{PackagePlan(root,menu,env,true);});file(root/"python/pythonw.exe");
    fs::remove_all(root/"assets");rejects([&]{PackagePlan(root,menu,env,false);});fs::create_directory(root/"assets");
    assert(WindowsArgument(L"")==L"\"\"");assert(WindowsArgument(L"plain")==L"\"plain\"");
    assert(WindowsArgument(L"C:\\space path\\")==L"\"C:\\space path\\\\\"");
    assert(WindowsArgument(L"say \"hi\"")==L"\"say \\\"hi\\\"\"");
    assert(WindowsArgument(L"a\\\\\"b")==L"\"a\\\\\\\\\\\"b\"");
    env.profile=scratch/"transport profile";auto plan=PackagePlan(root,menu,env);
    const auto own=Executable(fs::absolute(argv[0]).parent_path(),argv[0]);fs::copy_file(own,plan.python,fs::copy_options::overwrite_existing);
    plan.arguments[0]=plan.python.u8string();
#ifdef _WIN32
    assert(Run(plan)==0);
#else
    fs::permissions(plan.python,fs::perms::owner_exec|fs::perms::owner_read|fs::perms::owner_write);
    const auto child=fork();assert(child>=0);if(!child)return Run(plan);int status;assert(waitpid(child,&status,0)==child);assert(WIFEXITED(status)&&WEXITSTATUS(status)==0);
#endif
    std::ifstream log(plan.log);std::vector<std::string> received;std::string line;while(std::getline(log,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();received.push_back(line);}assert(received==plan.arguments);
    std::ifstream saved(scratch/"existing profile/settings.ini");std::getline(saved,line);assert(line=="preserve saved choices");
    log.close();saved.close();assert(fs::weakly_canonical(scratch.parent_path())==fs::weakly_canonical(fs::temp_directory_path()));
    const auto sentinel=scratch/"sentinel";file(sentinel,"retain external log sentinel");
    fs::remove(plan.log);fs::create_hard_link(sentinel,plan.log);rejects([&]{Run(plan);});
    std::ifstream check(sentinel);std::getline(check,line);assert(line=="retain external log sentinel");check.close();
    fs::remove_all(scratch);std::cout<<"PASS standalone package admission, profiles, Unicode/metacharacter argv transport and Windows quoting\n";
}
