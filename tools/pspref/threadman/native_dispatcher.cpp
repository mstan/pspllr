// SPDX-License-Identifier: MIT
// Exercise native imports inside a real thread scheduled by the GoW Kernel.
#include "kernel.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
constexpr std::uint32_t kEntry = 0x08804000;
std::ifstream fixture;
std::ofstream output;
bool finished;
bool inject;

std::string hex(std::uint32_t value) {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return stream.str();
}

void run_cases(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto saved_ra = ctx.gpr[31];
    output << "{\"schema\":\"psprecomp.lwmutex.native.v1\",\"dispatch\":\"Runtime.invoke_import\",\"calls\":[";
    std::ostringstream areas;
    bool first_call = true, first_area = true;
    std::uint32_t area = 0, calls = 0;
    std::string line;
    while (std::getline(fixture, line)) {
        std::istringstream row(line);
        std::string operation;
        row >> operation;
        if (operation == "setup") {
            std::uint32_t name;
            row >> std::hex >> area >> name;
            for (unsigned index = 0; index < 8; ++index) runtime.memory().store32(area + index * 4, 0xA5A5A5A5);
            const std::string text = "PSPRecomp-lwmutex";
            for (std::size_t index = 0; index <= text.size(); ++index)
                runtime.memory().store8(name + index, index == text.size() ? 0 : text[index]);
        } else if (operation == "call") {
            std::string name, library;
            std::uint32_t nid, count;
            row >> name >> library >> std::hex >> nid >> count;
            if (count > 5) throw std::runtime_error("too many fixture arguments");
            ctx.gpr[31] = 0x0BADF00C;
            ctx.pc = kEntry;
            for (unsigned index = 0; index < count; ++index) row >> std::hex >> ctx.gpr[4 + index];
            auto saved = ctx;
            runtime.invoke_import(library, nid, ctx);
            if (inject && name == "plain.unlock") ctx.gpr[2] = 0x800201CC;
            bool preserved = ctx.gpr[29] == saved.gpr[29] && ctx.gpr[28] == saved.gpr[28] && ctx.gpr[30] == saved.gpr[30];
            for (unsigned reg = 16; reg <= 23; ++reg) preserved &= ctx.gpr[reg] == saved.gpr[reg];
            if (!first_call) output << ',';
            first_call = false;
            output << "{\"case\":\"" << name << "\",\"nid\":\"" << hex(nid)
                   << "\",\"result\":\"" << hex(ctx.gpr[2]) << "\",\"continuation\":\"" << hex(ctx.pc)
                   << "\",\"callee_saved_preserved\":" << (preserved ? "true" : "false") << '}';
            ++calls;
            if (name != "caller.thread_id") {
                if (!first_area) areas << ',';
                first_area = false;
                areas << "{\"case\":\"" << name << "\",\"after_call\":" << calls << ",\"words\":[";
                for (unsigned index = 0; index < 8; ++index) {
                    if (index) areas << ',';
                    areas << '"' << hex(runtime.memory().load32(area + index * 4)) << '"';
                }
                areas << "]}";
            }
        } else throw std::runtime_error("unknown fixture operation");
        if (row.fail()) throw std::runtime_error("malformed fixture");
    }
    output << "],\"workareas\":[" << areas.str() << "],\"status\":\"complete\"}\n";
    output.flush();
    finished = true;
    ctx.gpr[2] = 0;
    ctx.gpr[31] = saved_ra;
    ctx.pc = saved_ra;
}
}

int main(int argc, char **argv) {
    if (argc != 3 && argc != 4) return 64;
    inject = argc == 4 && std::string(argv[3]) == "--inject-unlock-result";
    if (argc == 4 && !inject) return 64;
    fixture.open(argv[1]);
    output.open(argv[2]);
    if (!fixture || !output) return 66;
    psprecomp::Runtime runtime;
    pspweb::Kernel kernel(runtime);
    kernel.install({});
    runtime.register_function(kEntry, run_cases, "contract-driver");
    kernel.boot(kEntry, 0, "contract-driver");
    kernel.frame(1000);
    return finished ? 0 : 2;
}
