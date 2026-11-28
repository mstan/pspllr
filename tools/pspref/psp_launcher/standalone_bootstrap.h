// SPDX-License-Identifier: MIT
// Standalone package entry only. The typed Python host still owns all settings.
#pragma once
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace PspllrStandalone {
namespace fs = std::filesystem;
struct Environment { fs::path profile, xdgData, home; bool unattended=false; };
struct Plan {
    fs::path root, self, python, bridge, runtime, assets, profile, log;
    std::string target;
    std::vector<std::string> arguments;
};

inline fs::path EnvironmentPath(const char *name) {
#ifdef _WIN32
    std::wstring wide;for(const char *p=name;*p;++p)wide+=wchar_t(*p);
    DWORD size=GetEnvironmentVariableW(wide.c_str(),nullptr,0);
    if(!size)return {};
    if(size>32768)throw std::runtime_error("Oversized launcher environment path");
    std::wstring value(size,L'\0');
    DWORD copied=GetEnvironmentVariableW(wide.c_str(),value.data(),size);
    if(!copied || copied>=size)throw std::runtime_error("Cannot read launcher environment path");
    value.resize(copied);return fs::path(value);
#else
    const char *value=std::getenv(name);return value?fs::u8path(value):fs::path{};
#endif
}
inline Environment ReadEnvironment() {
    return {EnvironmentPath("PSPLLR_PROFILE"),EnvironmentPath("XDG_DATA_HOME"),EnvironmentPath("HOME")};
}
inline fs::path Executable(const fs::path &root,const char *argv0) {
#ifdef _WIN32
    std::vector<wchar_t> value(32768);
    DWORD size=GetModuleFileNameW(nullptr,value.data(),DWORD(value.size()));
    if(!size || size>=value.size())throw std::runtime_error("Cannot resolve launcher executable");
    return fs::path(std::wstring(value.data(),size));
#elif defined(__linux__)
    std::vector<char> value(32768);
    const auto size=readlink("/proc/self/exe",value.data(),value.size());
    if(size<=0 || size==ssize_t(value.size()))throw std::runtime_error("Cannot resolve launcher executable");
    return fs::u8path(value.data(),value.data()+size);
#else
    if(!argv0 || !*argv0)throw std::runtime_error("Cannot resolve launcher executable");
    return root/fs::u8path(argv0).filename();
#endif
}

inline Plan PackagePlan(const fs::path &packageRoot,const fs::path &self,const Environment &env,
#ifdef _WIN32
        bool windows=true
#else
        bool windows=false
#endif
        ) {
    Plan p;p.root=fs::absolute(packageRoot).lexically_normal();p.self=fs::absolute(self).lexically_normal();
    // SDL_GetBasePath includes a final separator. Normalize that empty filename
    // before comparing the executable's parent directory.
    if(p.root!=p.root.root_path() && p.root.filename().empty())p.root=p.root.parent_path();
    if(p.self.parent_path()!=p.root || !fs::is_regular_file(p.self))
        throw std::runtime_error("Place the launcher in the package root");
    const auto targetFile=p.root/"launcher-target.txt";
    if(!fs::is_regular_file(targetFile) || fs::file_size(targetFile)>64)
        throw std::runtime_error("Missing or invalid launcher-target.txt; extract the complete package");
    std::ifstream input(targetFile,std::ios::binary);
    p.target.assign(std::istreambuf_iterator<char>(input),{});
    while(!p.target.empty() && (p.target.back()=='\r' || p.target.back()=='\n'))p.target.pop_back();
    if(!input.eof() && input.fail())throw std::runtime_error("Cannot read launcher-target.txt");
    if(p.target.empty() || p.target.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-")!=std::string::npos)
        throw std::runtime_error("Unsupported launcher target");
    p.python=p.root/(windows?"python/pythonw.exe":"python/bin/python3");
    p.bridge=p.root/"tools/pspref/pspllr_launcher.py";
    p.runtime=p.root/(windows?"native/PSPLLR.exe":"native/PSPLLR");
    p.assets=p.root/"assets";
    for(const auto &file:{p.python,p.bridge,p.runtime})if(!fs::is_regular_file(file))
        throw std::runtime_error("Incomplete package: "+file.u8string());
    if(!fs::is_directory(p.assets))throw std::runtime_error("Missing launcher assets; extract the complete package");
    if(!env.profile.empty())p.profile=fs::absolute(env.profile).lexically_normal();
    else if(windows)p.profile=p.root/"UserData";
    else {
        fs::path base=env.xdgData;
        if(base.empty()) {
            if(env.home.empty() || !env.home.is_absolute())throw std::runtime_error("Set HOME or PSPLLR_PROFILE for launcher data");
            base=env.home/".local/share";
        }
        if(!base.is_absolute())throw std::runtime_error("XDG_DATA_HOME must be an absolute path");
        // System home/data roots may be aliases (for example SteamOS /home).
        // Resolve that chosen base before appending our private namespace.
        // Explicit PSPLLR_PROFILE spellings retain the strict alias audit.
        base=fs::weakly_canonical(base);
        p.profile=(base/"pspllr"/p.target/"UserData").lexically_normal();
    }
    p.log=p.profile/"logs/launcher-bootstrap.log";
    p.arguments={p.python.u8string(),"-I","-B",p.bridge.u8string(),"run","--launcher",p.self.u8string(),
        "--runtime",p.runtime.u8string(),"--profile",p.profile.u8string(),"--target",p.target};
    if(p.target!="xmb") {
        const auto descriptor=p.root/"title.json";
        if(!fs::is_regular_file(descriptor)||fs::file_size(descriptor)>262144)throw std::runtime_error("Missing game-owned title.json");
        p.arguments.push_back("--descriptor");p.arguments.push_back(descriptor.u8string());
    }
    if(env.unattended)p.arguments.push_back("--unattended");
    return p;
}

// CreateProcessW does not accept an argv array. Quote each argument using the
// Microsoft CRT backslash/quote rules; no shell interprets metacharacters.
inline std::wstring WindowsArgument(const std::wstring &value) {
    std::wstring out=L"\"";size_t slashes=0;
    for(wchar_t c:value) {
        if(c==L'\\'){++slashes;continue;}
        out.append(slashes*(c==L'\"'?2:1),L'\\');slashes=0;
        if(c==L'\"')out+=L'\\';out+=c;
    }
    out.append(slashes*2,L'\\');out+=L'\"';return out;
}
inline int Run(const Plan &p) {
    // This is the sole bootstrap write. Do not follow profile/log aliases before
    // the typed host performs its full private-profile admission.
    for(auto path=p.log;!path.empty();) {
        std::error_code error;const auto status=fs::symlink_status(path,error);
        if(fs::is_symlink(status))throw std::runtime_error("Linked launcher log/profile path");
#ifdef _WIN32
        const DWORD attributes=GetFileAttributesW(path.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("Linked launcher log/profile path");
#endif
        if(fs::is_regular_file(status) && fs::hard_link_count(path)>1)
            throw std::runtime_error("Linked launcher log/profile path");
        const auto parent=path.parent_path();if(parent==path)break;path=parent;
    }
    fs::create_directories(p.log.parent_path());
#ifdef _WIN32
    std::wstring command;
    for(const auto &argument:p.arguments) {
        if(!command.empty())command+=L' ';
        command+=WindowsArgument(fs::u8path(argument).wstring());
    }
    HANDLE log=CreateFileW(p.log.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
        OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(log==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot open launcher log: "+p.log.u8string());
    HANDLE nullInput=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    if(nullInput==INVALID_HANDLE_VALUE){CloseHandle(log);throw std::runtime_error("Cannot open launcher standard input");}
    SetHandleInformation(log,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT);
    SetHandleInformation(nullInput,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT);
    STARTUPINFOW startup{};startup.cb=sizeof startup;startup.dwFlags=STARTF_USESTDHANDLES;
    startup.hStdInput=nullInput;startup.hStdOutput=log;startup.hStdError=log;
    PROCESS_INFORMATION child{};
    const BOOL launched=CreateProcessW(p.python.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,
        nullptr,p.root.c_str(),&startup,&child);
    const DWORD error=GetLastError();CloseHandle(nullInput);CloseHandle(log);
    if(!launched)throw std::runtime_error("Cannot start bundled Python (Windows error "+std::to_string(error)+")");
    CloseHandle(child.hThread);
    const DWORD waited=WaitForSingleObject(child.hProcess,INFINITE);DWORD code=2;
    const BOOL read=GetExitCodeProcess(child.hProcess,&code);CloseHandle(child.hProcess);
    if(waited!=WAIT_OBJECT_0 || !read || code!=0)
        throw std::runtime_error("Launcher host failed. See "+p.log.u8string());
    return 0;
#else
    int log=open(p.log.c_str(),O_WRONLY|O_CREAT|O_APPEND,0600);
    if(log<0)throw std::runtime_error("Cannot open launcher log: "+p.log.u8string());
    if(dup2(log,STDOUT_FILENO)<0 || dup2(log,STDERR_FILENO)<0){close(log);throw std::runtime_error("Cannot redirect launcher log");}
    if(log!=STDOUT_FILENO && log!=STDERR_FILENO)close(log);
    if(chdir(p.root.c_str())!=0)throw std::runtime_error("Cannot enter launcher package");
    std::vector<char*> argv;for(const auto &argument:p.arguments)argv.push_back(const_cast<char*>(argument.c_str()));argv.push_back(nullptr);
    execv(p.python.c_str(),argv.data());
    throw std::runtime_error("Cannot start bundled Python: "+std::error_code(errno,std::generic_category()).message());
#endif
}
} // namespace PspllrStandalone
