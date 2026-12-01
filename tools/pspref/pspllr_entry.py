# SPDX-License-Identifier: GPL-3.0-only
"""PSPLLR's native session entry over the explicitly adopted headless host.

The donor host owns platform/core lifecycle inside the same executable. This
entry owns admission/configuration and exposes none of the donor application
or its general CLI. It does not create a second CPU, kernel or memory domain.
The adopted native-HLE group has no runnable whole-game LLE opt-out yet.
"""
import json
from xmb_native_leaf import replace_once

ENTRY = 'pspllr-session-v1'
DOMAIN = 'adopted-single-domain-v1'

CPP = r'''
// PSPLLR session entry. GPL-3.0-only; adopted host retains its original notices.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#endif
#include "ext/gason/gason.h"
#include "Core/PspllrMods.h"

#if !PPSSPP_PLATFORM(IOS)
namespace PspllrEntry {
struct Session {
    std::string image, config, memstick, nand, cpuReport, entryReport, modConfig;
    std::string graphics, press, screenshots, dumpAudio, bootTarget = "image";
    int port = 0;
    double wall = 0, guest = 0;
};
static bool Text(const JsonValue &root, const char *key, std::string &out, bool required = true,
                 size_t maximum = 8192) {
    for (auto node : root) {
        if (std::strcmp(node->key, key)) continue;
        if (node->value.getTag() != JSON_STRING) return false;
        out = node->value.toString();
        return out.size() <= maximum && (!required || !out.empty());
    }
    return !required;
}
static bool Number(const JsonValue &root, const char *key, double &out) {
    for (auto node : root) {
        if (std::strcmp(node->key, key)) continue;
        if (node->value.getTag() != JSON_NUMBER) return false;
        out = node->value.toNumber();
        return std::isfinite(out);
    }
    return false;
}
static bool Parse(std::string input, Session &s) {
    if (input.empty() || input.size() > 65536 || input.find('\0') != std::string::npos) return false;
    // gason stores strings as NUL-terminated pointers without their decoded
    // lengths. Reject encoded NULs in keys/values before that representation
    // can truncate a requested policy. Skip escaped backslashes as a pair.
    for (size_t i = 0; i + 1 < input.size(); ++i) {
        if (input[i] != '\\') continue;
        if (input.compare(i, 6, "\\u0000") == 0) return false;
        ++i;
    }
    JsonValue root;
    JsonAllocator allocator;
    char *end = nullptr;
    if (jsonParse(&input[0], &end, &root, allocator) != JSON_OK || root.getTag() != JSON_OBJECT) return false;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end) return false;
    const std::set<std::string> allowed = {"schema", "cpu_policy", "services", "image", "config",
        "memstick", "nand", "cpu_report", "entry_report", "graphics", "debugger_port", "mod_config",
        "wall_seconds", "guest_seconds", "press", "screenshots", "dump_audio", "boot_target"};
    std::set<std::string> seen;
    for (auto node : root) {
        if (!allowed.count(node->key) || !seen.insert(node->key).second) return false;
    }
    std::string schema, policy, services = "native-adopted";
    if (!Text(root, "schema", schema) || schema != "pspllr.session.v1" ||
        !Text(root, "cpu_policy", policy) || policy != PspllrCpuPolicy::name ||
        !Text(root, "services", services, false) || services != "native-adopted") return false;
    // 'lle' is unavailable, rather than a request to silently keep HLE enabled.
    if (!Text(root, "image", s.image) || !Text(root, "config", s.config) ||
        !Text(root, "memstick", s.memstick) || !Text(root, "nand", s.nand) ||
        !Text(root, "cpu_report", s.cpuReport) || !Text(root, "entry_report", s.entryReport) ||
        !Text(root, "graphics", s.graphics) ||
        !Text(root, "press", s.press, false, 65536) || !Text(root, "screenshots", s.screenshots, false) ||
        !Text(root, "dump_audio", s.dumpAudio, false) ||
        !Text(root, "mod_config", s.modConfig, false) ||
        !Text(root, "boot_target", s.bootTarget, false)) return false;
    if (seen.count("mod_config") && s.modConfig.empty()) return false;
    if (s.bootTarget != "image" && s.bootTarget != "vsh") return false;
    double port = 0;
    if (!Number(root, "debugger_port", port) || port < 0 || port > 65535 || std::floor(port) != port ||
        !Number(root, "wall_seconds", s.wall) || s.wall < 0 ||
        !Number(root, "guest_seconds", s.guest) || s.guest < 0) return false;
    s.port = (int)port;
    if (s.graphics != "d3d11" && s.graphics != "software") return false;
    // Positional content must never be interpreted as a donor CLI option.
    if (s.image[0] == '-' || s.cpuReport == s.entryReport) return false;
    return true;
}
struct ResolvedPath {
    std::filesystem::path name;
    bool exists = false;
};
static bool Resolve(const std::string &name, ResolvedPath &out) {
    if (name.empty()) return false;
    std::error_code error;
    const auto raw = std::filesystem::absolute(std::filesystem::u8path(name), error);
    if (error) return false;
    out.name = std::filesystem::weakly_canonical(raw, error);
    if (error) return false;
    out.exists = std::filesystem::exists(raw, error);
    if (error) return false;
    // A dangling final link has no stable file identity to compare yet.
    const auto status = std::filesystem::symlink_status(raw, error);
    if (error && error != std::errc::no_such_file_or_directory) return false;
    if (!out.exists && std::filesystem::is_symlink(status)) return false;
    return true;
}
static bool SameName(const std::filesystem::path &a, const std::filesystem::path &b) {
#if defined(_WIN32)
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
    return a == b;
#endif
}
static bool Disjoint(const ResolvedPath &a, const ResolvedPath &b) {
    if (SameName(a.name, b.name)) return false;
    if (!a.exists || !b.exists) return true;
    std::error_code error;
    const bool same = std::filesystem::equivalent(a.name, b.name, error);
    return !error && !same;
}
static bool OutputsPreserveInputs(const Session &s, const char *sessionFile) {
    std::vector<ResolvedPath> inputs;
    for (const auto &name : {s.image, s.config, std::string(sessionFile)}) {
        ResolvedPath path;
        if (!Resolve(name, path)) return false;
        inputs.push_back(path);
    }
    if (!s.modConfig.empty()) {
        ResolvedPath path;
        if (!Resolve(s.modConfig, path)) return false;
        inputs.push_back(path);
    }
    if (s.bootTarget == "vsh") {
        // VSH loads a firmware set, not just its first executable. Include
        // every existing NAND file so external hard-link aliases are checked
        // by file identity too. Do not traverse unbounded directory links.
        std::error_code error;
        std::filesystem::recursive_directory_iterator it(std::filesystem::u8path(s.nand), error), end;
        if (error) return false;
        for (; it != end; it.increment(error)) {
            if (error) return false;
            const bool directory = it->is_directory(error);
            if (error) return false;
#if defined(_WIN32)
            // Junctions are directory reparse points but are not reported as
            // symlinks by the Windows standard library. Reject before increment
            // can descend into their target. Other hosts keep the check below.
            const DWORD attributes = GetFileAttributesW(it->path().c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES ||
                (directory && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))) return false;
#endif
            const bool link = it->is_symlink(error);
            if (error || (directory && link)) return false;
            if (!it->is_regular_file(error)) {
                if (error) return false;
                continue;
            }
            ResolvedPath path;
            if (!Resolve(it->path().u8string(), path)) return false;
            inputs.push_back(path);
        }
        if (error) return false;
    }
    std::vector<std::string> names = {s.entryReport, s.cpuReport};
    if (!s.dumpAudio.empty()) names.push_back(s.dumpAudio);
    // Match the adopted host's comma/first-colon screenshot grammar, including
    // the drive colon in Windows destinations. Items without a colon are ignored
    // by that host and create no output.
    size_t start = 0;
    while (start < s.screenshots.size()) {
        const size_t end = s.screenshots.find(',', start);
        const auto item = s.screenshots.substr(start, end == std::string::npos ? end : end - start);
        const size_t colon = item.find(':');
        if (colon != std::string::npos) names.push_back(item.substr(colon + 1));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    std::vector<ResolvedPath> outputs;
    for (const auto &name : names) {
        ResolvedPath output;
        if (!Resolve(name, output)) return false;
        for (const auto &input : inputs) if (!Disjoint(output, input)) return false;
        for (const auto &prior : outputs) if (!Disjoint(output, prior)) return false;
        outputs.push_back(output);
    }
    return true;
}
static bool Report(const Session &s, const char *status, int code) {
    std::ofstream out(std::filesystem::u8path(s.entryReport), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << "{\"schema\":\"pspllr.entry-report.v1\",\"owner\":\"PSPLLR\","
        "\"entry\":\"pspllr-session-v1\",\"domain\":\"adopted-single-domain-v1\","
        "\"services\":\"native-adopted\",\"hleOptOutAvailable\":false,"
        "\"presentation\":\"headless-no-application-navigation\",\"bootTarget\":\"" << s.bootTarget
        << "\",\"status\":\"" << status
        << "\",\"exitCode\":" << code << "}\n";
    out.close();
    return !out.fail();
}
static int Main(int argc, const char *argv[]) {
    if (argc == 2 && !std::strcmp(argv[1], "--describe")) {
        std::printf("{\"owner\":\"PSPLLR\",\"entry\":\"pspllr-session-v1\","
            "\"domain\":\"adopted-single-domain-v1\",\"cpuPolicy\":\"%s\","
            "\"services\":\"native-adopted\",\"hleOptOutAvailable\":false,"
            "\"presentation\":\"headless-no-application-navigation\"}\n", PspllrCpuPolicy::name);
        return 0;
    }
    if (argc != 3 || std::strcmp(argv[1], "--session")) {
        std::fprintf(stderr, "PSPLLR: use --session <session.json> or --describe\n");
        return 2;
    }
    std::ifstream file(std::filesystem::u8path(argv[2]), std::ios::binary | std::ios::ate);
    if (!file || file.tellg() <= 0 || file.tellg() > 65536) return 2;
    std::string input((size_t)file.tellg(), '\0');
    file.seekg(0);
    if (!file.read(&input[0], input.size())) return 2;
    Session s;
    if (!Parse(input, s)) {
        std::fprintf(stderr, "PSPLLR: invalid session or unavailable CPU/service selection; only native-adopted HLE is available\n");
        return 2;
    }
    std::error_code imageError;
    const auto image = std::filesystem::u8path(s.image);
    if (!image.is_absolute() || !std::filesystem::is_regular_file(image, imageError) || imageError) {
        std::fprintf(stderr, "PSPLLR: session image must be one absolute regular file\n");
        return 2;
    }
    // Internal VSH boot loads this exact firmware image from NAND. Reject an
    // unrelated claimed input before any report write or lifecycle entry.
    if (s.bootTarget == "vsh") {
        const auto vsh = std::filesystem::u8path(s.nand) / "flash0/vsh/module/vshmain.prx";
        if (!std::filesystem::equivalent(image, vsh, imageError) || imageError) {
            std::fprintf(stderr, "PSPLLR: VSH image must identify the selected NAND vshmain.prx\n");
            return 2;
        }
    }
    if (!OutputsPreserveInputs(s, argv[2])) {
        std::fprintf(stderr, "PSPLLR: output aliases an input/another output, or its identity cannot be resolved\n");
        return 2;
    }
    if (!PspllrMods::Load(s.modConfig, s.bootTarget == "vsh")) {
        std::fprintf(stderr, "PSPLLR: invalid or unavailable mod/input selection\n");
        return 2;
    }
    if (s.graphics != "d3d11" && (
        PspllrMods::Get().internalResolution != 1 || PspllrMods::Get().supersampling != 1 ||
        PspllrMods::Get().widescreen)) {
        std::fprintf(stderr, "PSPLLR: presentation mods require the supported D3D11 window\n");
        return 2;
    }
#if defined(_WIN32)
    if (_putenv_s("PSPLLR_CPU_REPORT", s.cpuReport.c_str())) return 2;
#else
    if (setenv("PSPLLR_CPU_REPORT", s.cpuReport.c_str(), 1)) return 2;
#endif
    std::vector<std::string> args = {"PSPLLR", s.bootTarget == "vsh" ? "--vsh" : s.image,
        "--frame-stats", "--cpu=interpreter", "--graphics=" + s.graphics,
        "--appendconfig=" + s.config, "--memstick=" + s.memstick, "--nand=" + s.nand,
        "--debugger=" + std::to_string(s.port)};
    if (s.wall) args.push_back("--timeout-wall=" + std::to_string(s.wall));
    if (s.guest) args.push_back("--timeout-emulated=" + std::to_string(s.guest));
    if (!s.press.empty()) args.push_back("--press=" + s.press);
    if (!s.screenshots.empty()) args.push_back("--screenshot-at=" + s.screenshots);
    if (!s.dumpAudio.empty()) args.push_back("--dump-audio=" + s.dumpAudio);
    std::vector<const char *> pointers;
    for (const auto &arg : args) pointers.push_back(arg.c_str());
    if (!PspllrWriteCpuReport("startup") || !Report(s, "started", 0)) return 2;
    // One adopted lifecycle initializes the existing CPU/memory/kernel/UID/
    // scheduler/render/audio domain, executes it and tears it down exactly once.
    const int result = PspllrAdoptedHostMain((int)pointers.size(), pointers.data());
    if (!Report(s, "completed", result)) return 1;
    return result;
}
}  // namespace PspllrEntry
int main(int argc, const char *argv[]) {
    try { return PspllrEntry::Main(argc, argv); }
    catch (const std::exception &error) {
        std::fprintf(stderr, "PSPLLR: session setup failed: %s\n", error.what());
        return 2;
    }
}
#endif
'''


def apply(files):
    files = dict(files)
    name = 'headless/Headless.cpp'
    text = '#include "Core/PspllrMods.h"\n' + files[name].decode()
    text = replace_once(text, 'int main(int argc, const char* argv[]) {',
                        'static int PspllrAdoptedHostMain(int argc, const char* argv[]) {')
    text = replace_once(text, '\tcmdLineOptions.ApplyToConfig();',
        '\tcmdLineOptions.ApplyToConfig();\n'
        '\t// PSPLLR fixes execution admission after loading caller presentation settings.\n'
        '\tg_Config.bFuncReplacements = false;\n'
        '\tg_Config.bVertexDecoderJit = false;\n'
        '\tg_Config.iDisableHLE = 0;\n'
        '\tg_Config.iForceEnableHLE = 0;\n'
        '\tif (!PspllrMods::GetConfigPath().empty())\n'
        '\t\tg_Config.iInternalResolution = PspllrMods::Get().internalResolution;\n'
        '\tg_Config.iCpuCore = (int)CPUCore::INTERPRETER;\n')
    text = replace_once(text,
        'coreParameter.bUseVertexDecoderJit = cmdLineOptions.vertexJit.value_or(System_GetPropertyBool(SYSPROP_CAN_JIT));',
        'coreParameter.bUseVertexDecoderJit = false; // Fixed PSPLLR host decoding policy.')
    files[name] = (text + CPP).encode()
    return files


def session_command(executable, output, **fields):
    """Write a fresh owned session for headless validation, without launching."""
    session = dict(schema='pspllr.session.v1', cpu_policy='aot-with-residual',
                   services='native-adopted', cpu_report=str(output/'cpu-terminal.json'),
                   entry_report=str(output/'entry-report.json'))
    session.update(fields)
    path = output/'session.json'
    with path.open('x', encoding='utf-8', newline='\n') as stream:
        stream.write(json.dumps(session, indent=2)+'\n')
    return [str(executable), '--session', str(path)]


def validate_report(report, exit_code):
    expected = dict(schema='pspllr.entry-report.v1', owner='PSPLLR', entry=ENTRY,
        domain=DOMAIN, services='native-adopted', hleOptOutAvailable=False,
        presentation='headless-no-application-navigation', status='completed', exitCode=exit_code)
    # Retained image-only reports predate the explicit boot-target field.
    if 'bootTarget' in report:
        if report['bootTarget'] not in ('image', 'vsh'):
            raise ValueError('Unknown PSPLLR boot target')
        expected['bootTarget'] = report['bootTarget']
    if report != expected:
        raise ValueError('PSPLLR entry/domain report differs or did not complete')
    return report
