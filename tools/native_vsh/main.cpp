// SPDX-License-Identifier: MIT
// Genuine staged providers execute in the retained native Kernel domain.
#include "kernel.hpp"
#include "profile.hpp"
#include "psprecomp/interpreter.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
constexpr std::uint32_t kLoaderEntry = 0x08800200;
constexpr std::uint32_t kLoaderReturn = 0x08800204;
struct Module { std::string name; std::uint32_t entry{}, gp{}, begin{0xFFFFFFFF}, end{}; };
struct Range { std::uint32_t begin, end; };
struct Trace { std::uint32_t pc, opcode; };
std::vector<Module> modules;
std::vector<Range> executable;
std::map<std::uint32_t, psprecomp::PspImport> imports;
std::vector<std::string> calls;
std::vector<std::uint32_t> module_results;
std::array<Trace, 128> history{};
std::uint64_t fetched{}, budget{10000000};
std::size_t active_module{};
std::uint32_t loader_return{};
#ifdef PSPRECOMP_REGISTRY_CONTEXT_OBSERVER
pspweb::Kernel *kernel_observer;
#endif

std::string hex(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}
std::string json(const std::string &value) {
    std::ostringstream out;
    out << '"';
    for (unsigned char ch : value) {
        if (ch == '"' || ch == '\\') out << '\\' << ch;
        else if (ch < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(ch);
        else out << ch;
    }
    out << '"';
    return out.str();
}
bool allowed(std::uint32_t address) {
    if (address & 3) return false;
    address &= 0x1FFFFFFF;
    return std::any_of(executable.begin(), executable.end(), [address](const Range &range) {
        return address >= range.begin && std::uint64_t(address) + 4 <= range.end;
    });
}
void interpret(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (!allowed(ctx.pc)) {
        runtime.stop("execution outside staged executable bytes at " + hex(ctx.pc));
        return;
    }
    psprecomp::interpret(runtime, ctx);
}
void imported(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto found = imports.find(ctx.pc);
    if (found == imports.end()) throw std::runtime_error("unbound native import");
    const auto &binding = found->second;
    std::ostringstream record;
    record << "{\"pc\":" << json(hex(ctx.pc)) << ",\"library\":" << json(binding.library)
           << ",\"nid\":" << json(hex(binding.nid)) << ",\"args\":[";
    for (unsigned index = 4; index <= 8; ++index) {
        if (index != 4) record << ',';
        record << json(hex(ctx.gpr[index]));
    }
    record << "]";
    if (binding.library == "sceReg" || binding.library == "sceVshBridge" ||
        binding.library == "scePower" || binding.library == "sceRtc") {
#ifdef PSPRECOMP_REGISTRY_CONTEXT_OBSERVER
        record << ",\"caller_uid\":" << kernel_observer->current_thread_id()
               << ",\"caller_attr\":" << json(hex(kernel_observer->current_thread_attributes()))
               << ",\"caller_user_level\":" << kernel_observer->current_user_level()
               << ",\"caller_sp_in_owned_stack\":"
               << (kernel_observer->current_thread_stack_contains(ctx.gpr[29]) ? "true" : "false");
#endif
        record << ",\"caller_sp\":" << json(hex(ctx.gpr[29]))
               << ",\"caller_k1\":" << json(hex(ctx.gpr[27]))
               << ",\"caller_gp\":" << json(hex(ctx.gpr[28]))
               << ",\"caller_t9\":" << json(hex(ctx.gpr[25]))
               << ",\"caller_ra\":" << json(hex(ctx.gpr[31]));
    }
    if (binding.library == "sceReg") {
        if (binding.nid == 0x1D8A762E) {
            std::string name;
            bool terminated = false;
            for (unsigned index = 0; index < 256; ++index) {
                const auto address = std::uint64_t(ctx.gpr[5]) + index;
                if (address > 0xFFFFFFFF || !runtime.memory().contains(static_cast<std::uint32_t>(address), 1)) break;
                const auto value = runtime.memory().load8(static_cast<std::uint32_t>(address));
                if (value == 0) { terminated = true; break; }
                name.push_back(static_cast<char>(value));
            }
            record << ",\"category_name\":" << json(name) << ",\"category_name_terminated\":"
                   << (terminated ? "true" : "false");
            if (!(ctx.gpr[7] & 3) && runtime.memory().contains(ctx.gpr[7], 4))
                record << ",\"category_output_before\":" << json(hex(runtime.memory().load32(ctx.gpr[7])));
        }
        if (binding.nid == 0xD4475AA8 || binding.nid == 0xC5768D02 || binding.nid == 0x30BE0259) {
            std::string name;
            bool terminated = false;
            for (unsigned index = 0; index < 256; ++index) {
                const auto address = std::uint64_t(ctx.gpr[5]) + index;
                if (address > 0xFFFFFFFF || !runtime.memory().contains(static_cast<std::uint32_t>(address), 1)) break;
                const auto value = runtime.memory().load8(static_cast<std::uint32_t>(address));
                if (!value) { terminated = true; break; }
                name.push_back(static_cast<char>(value));
            }
            record << ",\"key_name\":" << json(name) << ",\"key_name_terminated\":"
                   << (terminated ? "true" : "false");
            const auto outputs = binding.nid == 0x30BE0259 ? 0u : binding.nid == 0xD4475AA8 ? 3u : 2u;
            for (unsigned index = 0; index < outputs; ++index) {
                const auto address = ctx.gpr[6 + index];
                if (!(address & 3) && runtime.memory().contains(address, 4))
                    record << ",\"key_output" << index << "_before\":" << json(hex(runtime.memory().load32(address)));
            }
        }
        record << ",\"memory_before\":[";
        bool first = true;
        for (unsigned reg : {4u, 6u, 29u}) {
            const auto address = ctx.gpr[reg];
            const unsigned size = reg == 4 ? 272 : reg == 6 ? 4 : 128;
            if ((address & 3) || !runtime.memory().contains(address, size)) continue;
            if (!first) record << ',';
            first = false;
            record << "{\"register\":" << reg << ",\"address\":" << json(hex(address)) << ",\"words\":[";
            for (unsigned index = 0; index < size / 4; ++index) {
                if (index) record << ',';
                record << json(hex(runtime.memory().load32(address + index * 4)));
            }
            record << "]}";
        }
        record << ']';
    }
    const auto saved = ctx;
    if (calls.size() == 512) calls.erase(calls.begin());
    calls.push_back(record.str() + ",\"outcome\":\"entered\"}");
    runtime.invoke_import(binding.library, binding.nid, ctx);
    bool preserved = ctx.gpr[27] == saved.gpr[27] && ctx.gpr[29] == saved.gpr[29] &&
                     ctx.gpr[28] == saved.gpr[28] && ctx.gpr[30] == saved.gpr[30];
    for (unsigned index = 16; index <= 23; ++index) preserved &= ctx.gpr[index] == saved.gpr[index];
    record << ",\"result\":" << json(hex(ctx.gpr[2])) << ",\"continuation\":" << json(hex(ctx.pc))
           << ",\"expected_continuation\":" << json(hex(saved.gpr[31]))
           << ",\"returned_to_caller\":" << (ctx.pc == saved.gpr[31] ? "true" : "false")
           << ",\"callee_saved_preserved\":" << (preserved ? "true" : "false") << '}';
    calls.back() = record.str();
}
void start_provider(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
    loader_return = ctx.gpr[31];
    ctx.gpr[4] = 0;
    ctx.gpr[5] = 0;
    ctx.gpr[28] = modules[active_module].gp;
    ctx.gpr[31] = kLoaderReturn;
    ctx.pc = modules[active_module].entry;
}
void provider_returned(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    module_results.push_back(ctx.gpr[2]);
    if (ctx.gpr[2] != 0) {
        runtime.stop("provider returned " + hex(ctx.gpr[2]) + ": " + modules[active_module].name);
        return;
    }
    if (++active_module == modules.size()) {
        ctx.gpr[31] = loader_return;
        ctx.pc = loader_return;
    } else {
        ctx.gpr[4] = ctx.gpr[5] = 0;
        ctx.gpr[28] = modules[active_module].gp;
        ctx.gpr[31] = kLoaderReturn;
        ctx.pc = modules[active_module].entry;
    }
}
}

namespace psprecomp {
// Called by the separately compiled interpreter observer, including delay slots.
bool native_vsh_instruction(Runtime &runtime, std::uint32_t pc, std::uint32_t opcode) {
    if (!allowed(pc)) { runtime.stop("instruction outside staged executable bytes at " + hex(pc)); return false; }
    history[fetched % history.size()] = Trace{pc, opcode};
    if (++fetched > budget) { runtime.stop("VSH interpreter instruction budget"); return false; }
    return true;
}
}

int main(int argc, char **argv) {
    if (argc != 4 && argc != 5) return 64;
    const std::filesystem::path capsule(argv[1]), output(argv[2]);
    budget = std::stoull(argv[3]);
    if (budget == 0 || std::filesystem::exists(output)) return 64;
    std::filesystem::create_directories(output);
    std::filesystem::create_directories(output / "disc");
    std::filesystem::create_directories(output / "ms0");
    psprecomp::Runtime runtime;
    pspweb::Kernel kernel(runtime);
#ifdef PSPRECOMP_REGISTRY_CONTEXT_OBSERVER
    kernel_observer = &kernel;
#endif
    kernel.set_roots(output / "disc", output / "ms0");
    if (argc == 5) kernel.set_flash1_root(argv[4]);
    std::string failure;
    std::uint32_t frames{};
    try {
        std::ifstream manifest(capsule / "capsule.txt");
        std::string operation;
        unsigned version{};
        manifest >> operation >> version;
        if (operation != "psprecomp-native-capsule" || version != 1) throw std::runtime_error("invalid capsule schema");
        while (manifest >> operation) {
            if (operation == "module") {
                std::size_t index;
                std::string entry, gp, name;
                manifest >> index >> entry >> gp >> std::quoted(name);
                if (index != modules.size()) throw std::runtime_error("invalid module order");
                modules.push_back(Module{name, std::uint32_t(std::stoul(entry, nullptr, 0)), std::uint32_t(std::stoul(gp, nullptr, 0))});
            } else if (operation == "segment") {
                std::size_t index;
                std::uint32_t size, file_size, flags;
                std::string address, filename;
                manifest >> index >> address >> size >> file_size >> flags >> std::quoted(filename);
                const auto begin = std::uint32_t(std::stoul(address, nullptr, 0));
                if (index >= modules.size() || size > 0x1800000 || file_size > size ||
                    begin < 0x08804000 || std::uint64_t(begin) + size > 0x0A000000 ||
                    filename.find_first_of("/\\:") != std::string::npos || filename == "..")
                    throw std::runtime_error("invalid capsule segment");
                if (std::filesystem::file_size(capsule / filename) != size) throw std::runtime_error("capsule segment size changed");
                std::ifstream bytes(capsule / filename, std::ios::binary);
                std::vector<std::uint8_t> data(size);
                bytes.read(reinterpret_cast<char*>(data.data()), size);
                if (bytes.gcount() != size || bytes.peek() != std::char_traits<char>::eof())
                    throw std::runtime_error("capsule segment changed during read");
                std::copy(data.begin(), data.end(), runtime.memory().raw_pointer(begin, size));
                auto &module = modules[index];
                module.begin = std::min(module.begin, begin & ~0xFFu);
                module.end = std::max(module.end, (begin + size + 255u) & ~0xFFu);
                if ((flags & 1) && file_size != 0) executable.push_back(Range{begin, begin + file_size});
            } else if (operation == "import") {
                std::string address, library, nid;
                manifest >> address >> std::quoted(library) >> nid;
                const auto pc = std::uint32_t(std::stoul(address, nullptr, 0));
                if (!imports.emplace(pc, psprecomp::PspImport{library, std::uint32_t(std::stoul(nid, nullptr, 0)), pc}).second)
                    throw std::runtime_error("duplicate import binding");
            } else throw std::runtime_error("unknown capsule record");
            if (manifest.fail()) throw std::runtime_error("truncated capsule record");
        }
        if (modules.empty()) throw std::runtime_error("empty capsule");
        for (const auto &module : modules) {
            if (!allowed(module.entry) || module.end <= module.begin) throw std::runtime_error("invalid module entry/span");
            kernel.reserve(module.begin, module.end - module.begin, module.name);
        }
        std::vector<psprecomp::PspImport> bindings;
        for (const auto &[address, binding] : imports) {
            if (!allowed(address)) throw std::runtime_error("import outside executable image");
            bindings.push_back(binding);
            runtime.register_function(address, imported, binding.library + ":" + hex(binding.nid));
        }
        kernel.install(bindings);
        install_vsh_profile(runtime, kernel);
        psprecomp::set_runtime_missing_code_handler(interpret);
        runtime.register_function(kLoaderEntry, start_provider, "native-provider-loader");
        runtime.register_function(kLoaderReturn, provider_returned, "native-provider-return");
        kernel.boot(kLoaderEntry, 0, "flash0:/vsh/module/vshmain.prx", 0xC0000000);
        for (; frames < 120 && !runtime.stopped(); ++frames) if (!kernel.frame(12)) break;
    } catch (const std::exception &error) {
        failure = error.what();
    }
    std::ofstream report(output / "report.json", std::ios::binary);
    report << "{\"schema\":\"psprecomp.native-kernel-vsh.v1\",\"cpu_backend\":\"interpreter-bridge\","
           << "\"domain\":\"one-native-Kernel-Runtime-GuestMemory\",\"frames\":" << frames
           << ",\"flash1_mounted\":" << (argc == 5 ? "true" : "false")
           << ",\"instruction_fetches\":" << fetched << ",\"active_module\":" << active_module
           << ",\"pc\":" << json(hex(runtime.cpu().pc)) << ",\"runtime_stop\":" << json(runtime.stop_reason())
           << ",\"kernel_stop\":" << json(kernel.halt_reason()) << ",\"error\":" << json(failure)
           << ",\"module_results\":[";
    for (std::size_t index = 0; index < module_results.size(); ++index) {
        if (index) report << ',';
        report << json(hex(module_results[index]));
    }
    report << "],\"recent_imports\":[";
    for (std::size_t index = 0; index < calls.size(); ++index) { if (index) report << ','; report << calls[index]; }
    report << "],\"recent_instructions\":[";
    const auto count = std::min<std::uint64_t>(fetched, history.size());
    for (std::uint64_t index = 0; index < count; ++index) {
        if (index) report << ',';
        const auto &entry = history[(fetched - count + index) % history.size()];
        report << '[' << json(hex(entry.pc)) << ',' << json(hex(entry.opcode)) << ']';
    }
    report << "]}\n";
    return !failure.empty() || runtime.stopped() || !kernel.halt_reason().empty() ? 2 :
           active_module < modules.size() ? 3 : 0;
}
