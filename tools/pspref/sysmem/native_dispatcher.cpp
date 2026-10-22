// SPDX-License-Identifier: MIT
// Invoke the same registered SysMem handlers as the native GoW player.
#include "kernel.hpp"
#include "psprecomp/runtime.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

static std::string hex(std::uint32_t value) {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return stream.str();
}

int main(int argc, char **argv) {
    if (argc != 3 && argc != 4) return 64;
    const bool inject = argc == 4 && std::string(argv[3]) == "--inject-invalid-head";
    if (argc == 4 && !inject) return 64;
    try {
        std::ifstream fixture(argv[1]);
        std::ofstream output(argv[2]);
        if (!fixture || !output) throw std::runtime_error("cannot open fixture/output");
        psprecomp::Runtime runtime;
        pspweb::Kernel kernel(runtime);
        kernel.install({});
        std::unordered_map<std::uint32_t, std::uint32_t> handles;
        output << "{\"schema\":\"psprecomp.sysmem.native.v1\",\"dispatch\":\"Runtime.invoke_import\",\"calls\":[";
        std::string line;
        bool first = true;
        std::ostringstream memory;
        bool first_memory = true;
        while (std::getline(fixture, line)) {
            std::istringstream row(line);
            std::string operation;
            row >> operation;
            if (operation == "reserve") {
                std::uint32_t address, size;
                row >> std::hex >> address >> size;
                kernel.reserve(address, size, "reference-fixture-reservation");
            } else if (operation == "name") {
                std::uint32_t address;
                row >> std::hex >> address;
                const std::string name = "PSPRecomp-contract";
                for (std::size_t index = 0; index <= name.size(); ++index)
                    runtime.memory().store8(address + index, index == name.size() ? 0 : name[index]);
            } else if (operation == "call") {
                std::string name;
                std::uint32_t nid, reference_result, count;
                row >> name >> std::hex >> nid >> reference_result >> count;
                if (count > 5) throw std::runtime_error("too many fixture arguments");
                psprecomp::AllegrexContext ctx{};
                ctx.gpr[29] = 0x09FFFC00;
                ctx.gpr[31] = 0x0BADF00C;
                ctx.gpr[28] = 0x13579BDF;
                ctx.gpr[30] = 0x2468ACE0;
                for (unsigned reg = 16; reg <= 23; ++reg) ctx.gpr[reg] = 0x12340000 + reg;
                for (unsigned index = 0; index < count; ++index) {
                    std::uint32_t argument;
                    row >> std::hex >> argument;
                    if (index == 0 && (nid == 0x9D9A5BA1 || nid == 0xB6D61D02) && handles.contains(argument))
                        argument = handles.at(argument);
                    ctx.gpr[4 + index] = argument;
                }
                auto before = ctx;
                runtime.invoke_import("SysMemUserForUser", nid, ctx);
                if (inject && name == "invalid.head") ctx.gpr[2] = 0x800200CB;
                bool preserved = ctx.gpr[29] == before.gpr[29] && ctx.gpr[28] == before.gpr[28] &&
                                 ctx.gpr[30] == before.gpr[30];
                for (unsigned reg = 16; reg <= 23; ++reg) preserved &= ctx.gpr[reg] == before.gpr[reg];
                if (nid == 0x237DBD4F && static_cast<std::int32_t>(reference_result) > 0 &&
                    static_cast<std::int32_t>(ctx.gpr[2]) > 0) handles[reference_result] = ctx.gpr[2];
                if (!first) output << ',';
                first = false;
                output << "{\"case\":\"" << name << "\",\"nid\":\"" << hex(nid)
                       << "\",\"result\":\"" << hex(ctx.gpr[2]) << "\",\"callee_saved_preserved\":"
                       << (preserved ? "true" : "false") << ",\"continuation\":\"" << hex(ctx.pc) << "\"}";
            } else if (operation == "memory") {
                std::uint32_t after_call, address, expected;
                unsigned write;
                row >> std::dec >> after_call >> std::hex >> address >> expected >> write;
                if (write) runtime.memory().store32(address, expected);
                auto observed = runtime.memory().load32(address);
                if (!first_memory) memory << ',';
                first_memory = false;
                memory << "{\"after_call\":" << after_call << ",\"address\":\"" << hex(address)
                       << "\",\"write\":" << (write ? "true" : "false") << ",\"expected\":\"" << hex(expected)
                       << "\",\"observed\":\"" << hex(observed) << "\"}";
            } else throw std::runtime_error("unknown fixture operation");
            if (row.fail()) throw std::runtime_error("malformed fixture");
        }
        output << "],\"memory_checks\":[" << memory.str() << "]}\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
