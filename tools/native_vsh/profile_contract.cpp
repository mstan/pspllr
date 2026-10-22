// SPDX-License-Identifier: MIT
// The same dispatcher/profile as the genuine-provider consumer, on a real thread.
#include "profile.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
std::ifstream fixture;
std::ofstream output;
bool finished{}, inject{};
constexpr std::uint32_t kEntry = 0x08804000;
std::string hex(std::uint32_t value) {
    std::ostringstream text;
    text << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return text.str();
}
void run_cases(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto returned = ctx.gpr[31];
    output << "{\"schema\":\"psprecomp.vsh-profile.native.v1\",\"dispatch\":\"Runtime.invoke_import\",\"calls\":[";
    bool first = true;
    std::string line;
    while (std::getline(fixture, line)) {
        std::istringstream row(line);
        std::string name, library;
        std::uint32_t nid{}, count{};
        row >> name >> library >> std::hex >> nid >> count;
        if (count > 5) throw std::runtime_error("too many profile fixture arguments");
        for (unsigned index = 0; index < count; ++index) row >> std::hex >> ctx.gpr[4 + index];
        if (row.fail()) throw std::runtime_error("invalid profile fixture");
        ctx.pc = kEntry;
        ctx.gpr[31] = 0x0BADF00C;
        const auto saved = ctx;
        runtime.invoke_import(library, nid, ctx);
        if (inject && name == "vsh.get_model") ctx.gpr[2] = 1;
        bool preserved = ctx.gpr[27] == saved.gpr[27] && ctx.gpr[29] == saved.gpr[29] &&
                         ctx.gpr[28] == saved.gpr[28] && ctx.gpr[30] == saved.gpr[30];
        for (unsigned reg = 16; reg <= 23; ++reg) preserved &= ctx.gpr[reg] == saved.gpr[reg];
        if (!first) output << ',';
        first = false;
        output << "{\"case\":\"" << name << "\",\"nid\":\"" << hex(nid) << "\",\"result\":\"" << hex(ctx.gpr[2])
               << "\",\"continuation\":\"" << hex(ctx.pc) << "\",\"callee_saved_preserved\":"
               << (preserved ? "true" : "false") << '}';
    }
    output << "],\"status\":\"complete\"}\n";
    output.flush();
    finished = true;
    ctx.gpr[2] = 0;
    ctx.gpr[31] = returned;
    ctx.pc = returned;
}
}
int main(int argc, char **argv) {
    if (argc != 3 && argc != 4) return 64;
    inject = argc == 4 && std::string(argv[3]) == "--inject-model-mismatch";
    if (argc == 4 && !inject) return 64;
    fixture.open(argv[1]); output.open(argv[2]);
    if (!fixture || !output) return 66;
    psprecomp::Runtime runtime;
    pspweb::Kernel kernel(runtime);
    kernel.install({});
    install_vsh_profile(runtime, kernel);
    runtime.register_function(kEntry, run_cases, "vsh-profile-contract");
    kernel.boot(kEntry, 0, "vsh-profile-contract", 0xC0000000);
    kernel.frame(1000);
    return finished ? 0 : 2;
}
