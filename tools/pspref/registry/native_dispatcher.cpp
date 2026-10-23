// SPDX-License-Identifier: MIT
// Exercise Registry imports inside the same Kernel domain as the native player.
#include "kernel.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
constexpr std::uint32_t kEntry = 0x08804000;
constexpr std::uint32_t kReturn = 0x0BADF00C;
std::ifstream fixture;
std::ofstream output;
bool finished, inject_close, inject_output, injected;

std::string hex(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

unsigned nibble(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    throw std::runtime_error("invalid byte encoding in Registry fixture");
}

std::string bytes(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t size) {
    std::ostringstream out;
    for (std::uint32_t index = 0; index < size; ++index)
        out << std::hex << std::setw(2) << std::setfill('0') << unsigned(memory.load8(address + index));
    return out.str();
}

void run_cases(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto entry_ra = ctx.gpr[31];
    output << "{\"schema\":\"psprecomp.registry.native.v1\",\"dispatch\":\"Runtime.invoke_import\",\"operations\":[";
    std::uint32_t window = 0, size = 0;
    bool first = true;
    std::string line;
    while (std::getline(fixture, line)) {
        std::istringstream row(line);
        std::string operation;
        row >> operation;
        if (operation == "window") {
            std::string values;
            row >> std::hex >> window >> values;
            if (values.empty() || values.size() % 2 != 0 || values.size() > 8192)
                throw std::runtime_error("invalid Registry fixture window length");
            size = static_cast<std::uint32_t>(values.size() / 2);
            if (!runtime.memory().contains(window, size)) throw std::runtime_error("Registry window outside memory");
            for (std::uint32_t index = 0; index < size; ++index)
                runtime.memory().store8(window + index, (nibble(values[index * 2]) << 4) | nibble(values[index * 2 + 1]));
        } else if (operation == "call") {
            std::string name;
            std::uint32_t nid, count;
            row >> name >> std::hex >> nid >> count;
            if (size == 0 || count > 4) throw std::runtime_error("invalid Registry call fixture");
            for (std::uint32_t index = 0; index < count; ++index) row >> std::hex >> ctx.gpr[4 + index];
            if (row.fail()) throw std::runtime_error("malformed Registry call arguments");
            ctx.pc = kEntry;
            ctx.gpr[31] = kReturn;
            const auto before = ctx;
            const auto before_memory = bytes(runtime.memory(), window, size);
            runtime.invoke_import("sceReg", nid, ctx);
            if (!injected && inject_close && nid == 0xFA8A5739) {
                ctx.gpr[2] ^= 1;
                injected = true;
            }
            if (!injected && inject_output && nid == 0x92E41280 && ctx.gpr[2] == 0) {
                const auto address = before.gpr[6];
                runtime.memory().store32(address, runtime.memory().load32(address) ^ 1);
                injected = true;
            }
            bool preserved = ctx.gpr[29] == before.gpr[29] && ctx.gpr[28] == before.gpr[28]
                && ctx.gpr[30] == before.gpr[30];
            for (unsigned reg = 16; reg <= 23; ++reg) preserved &= ctx.gpr[reg] == before.gpr[reg];
            if (!first) output << ',';
            first = false;
            output << "{\"case\":\"" << name << "\",\"library\":\"sceReg\",\"nid\":\"" << hex(nid)
                   << "\",\"args\":[";
            for (std::uint32_t index = 0; index < count; ++index) {
                if (index) output << ',';
                output << '"' << hex(before.gpr[4 + index]) << '"';
            }
            output << "],\"result\":\"" << hex(ctx.gpr[2])
                   << "\",\"guards\":{\"window_address\":\"" << hex(window)
                   << "\",\"window_length\":" << size << ",\"before_hex\":\"" << before_memory
                   << "\",\"after_hex\":\"" << bytes(runtime.memory(), window, size)
                   << "\"},\"witness\":{\"callee_saved_preserved\":" << (preserved ? "true" : "false")
                   << ",\"k1_preserved\":" << (ctx.gpr[27] == before.gpr[27] ? "true" : "false")
                   << ",\"continuation\":\"" << hex(ctx.pc) << "\"}}";
        } else throw std::runtime_error("unknown Registry fixture operation");
        if (row.fail()) throw std::runtime_error("malformed Registry fixture");
    }
    if ((inject_close || inject_output) && !injected) throw std::runtime_error("Registry negative did not reach its injection");
    output << "],\"status\":\"complete\",\"injected\":" << (injected ? "true" : "false") << "}\n";
    output.flush();
    finished = true;
    ctx.gpr[2] = 0;
    ctx.gpr[31] = entry_ra;
    ctx.pc = entry_ra;
}
}

int main(int argc, char **argv) {
    if (argc != 4 && argc != 5) return 64;
    if (argc == 5) {
        inject_close = std::string(argv[4]) == "--inject-close-result";
        inject_output = std::string(argv[4]) == "--inject-open-output";
        if (!inject_close && !inject_output) return 64;
    }
    fixture.open(argv[1]);
    output.open(argv[2]);
    if (!fixture || !output) return 66;
    psprecomp::Runtime runtime;
    pspweb::Kernel kernel(runtime);
    kernel.set_flash1_root(argv[3]);
    kernel.install({});
    runtime.register_function(kEntry, run_cases, "registry-contract-driver");
    kernel.boot(kEntry, 0, "registry-contract-driver", 0xC0000000);
    kernel.frame(1000);
    return finished ? 0 : 2;
}
