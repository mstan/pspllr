// SPDX-License-Identifier: MIT
// Console bootstrap for the bundled developer scripts. No shell or cwd change.
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
static std::wstring quote(const std::wstring &value) {
    std::wstring out=L"\"";size_t slashes=0;
    for(wchar_t c:value) {
        if(c==L'\\'){++slashes;continue;}
        out.append(slashes*(c==L'\"'?2:1),L'\\');slashes=0;
        if(c==L'\"')out+=L'\\';out+=c;
    }
    out.append(slashes*2,L'\\');return out+L'\"';
}
int wmain(int argc,wchar_t **argv) {try {
    std::vector<wchar_t> own(32768);DWORD length=GetModuleFileNameW(nullptr,own.data(),DWORD(own.size()));
    if(!length || length>=own.size())throw std::runtime_error("Cannot resolve toolkit path");
    const auto root=std::filesystem::path(std::wstring(own.data(),length)).parent_path();
    const auto python=root/L"python/python.exe",script=root/L"tools/pspllr.py";
    if(!std::filesystem::is_regular_file(python) || !std::filesystem::is_regular_file(script))
        throw std::runtime_error("Extract the complete toolkit, including python/ and tools/");
    std::wstring command=quote(python.wstring())+L" -I -B "+quote(script.wstring());
    for(int i=1;i<argc;++i)command+=L" "+quote(argv[i]);
    if(command.size()>32767)throw std::runtime_error("Toolkit command is too long");
    STARTUPINFOW startup{};startup.cb=sizeof startup;PROCESS_INFORMATION child{};
    if(!CreateProcessW(python.c_str(),command.data(),nullptr,nullptr,TRUE,0,nullptr,nullptr,&startup,&child))
        throw std::runtime_error("Cannot start bundled Python");
    CloseHandle(child.hThread);const auto waited=WaitForSingleObject(child.hProcess,INFINITE);DWORD code=2;
    const bool read=GetExitCodeProcess(child.hProcess,&code);CloseHandle(child.hProcess);
    if(waited!=WAIT_OBJECT_0 || !read)throw std::runtime_error("Cannot read toolkit exit status");
    return int(code);
}catch(const std::exception &error){std::cerr<<"PSPLLR: "<<error.what()<<'\n';return 2;}}
#else
#include <unistd.h>
int main(int argc,char **argv) {try {
    std::vector<char> own(32768);const auto length=readlink("/proc/self/exe",own.data(),own.size());
    if(length<=0 || size_t(length)==own.size())throw std::runtime_error("Cannot resolve toolkit path");
    const auto root=std::filesystem::path(std::string(own.data(),size_t(length))).parent_path();
    const auto python=root/"python/bin/python3",script=root/"tools/pspllr.py";
    if(!std::filesystem::is_regular_file(python) || !std::filesystem::is_regular_file(script))
        throw std::runtime_error("Extract the complete toolkit, including python/ and tools/");
    std::vector<std::string> values={python.string(),"-I","-B",script.string()};
    for(int i=1;i<argc;++i)values.emplace_back(argv[i]);
    std::vector<char*> args;for(auto &value:values)args.push_back(value.data());args.push_back(nullptr);
    execv(python.c_str(),args.data());throw std::runtime_error("Cannot start bundled Python");
}catch(const std::exception &error){std::cerr<<"PSPLLR: "<<error.what()<<'\n';return 2;}}
#endif
