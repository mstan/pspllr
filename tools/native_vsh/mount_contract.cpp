// SPDX-License-Identifier: MIT
// Host mount routing through the actual native Kernel I/O dispatcher.
// This checks host storage selection, not original PSP IoFileMgr equivalence.
#include "kernel.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
constexpr std::uint32_t kEntry = 0x08800200, kPath = 0x08801000, kBuffer = 0x08801200;
std::filesystem::path root;
bool configured;
unsigned checks;

std::string json(const std::string &value) {
    std::ostringstream output;
    output << '"';
    for (unsigned char ch : value) {
        if (ch == '"' || ch == '\\') output << '\\' << ch;
        else if (ch < 32) output << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(ch);
        else output << ch;
    }
    output << '"';
    return output.str();
}

void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
    ++checks;
}
std::uint32_t call(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx,
                   std::uint32_t nid, std::uint32_t a0, std::uint32_t a1 = 0, std::uint32_t a2 = 0) {
    ctx.gpr[4] = a0;
    ctx.gpr[5] = a1;
    ctx.gpr[6] = a2;
    runtime.invoke_import("IoFileMgrForUser", nid, ctx);
    return ctx.gpr[2];
}
void path(psprecomp::Runtime &runtime, const std::string &text) {
    for (std::size_t i = 0; i <= text.size(); ++i)
        runtime.memory().store8(kPath + static_cast<std::uint32_t>(i), i == text.size() ? 0 : text[i]);
}
void run(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (!configured) {
        path(runtime, "flash1:/registry/mount.bin");
        bool rejected = false;
        try { call(runtime, ctx, 0x109F50BC, kPath, 1); }
        catch (const std::runtime_error &error) {
            rejected = std::string(error.what()) == "native flash1 root is not configured";
        }
        require(rejected, "unconfigured flash1 silently aliased another device");
    } else {
        const char *devices[] = {"disc0", "ms0", "flash0", "flash1"};
        for (unsigned index = 0; index < 4; ++index) {
            path(runtime, std::string(devices[index]) + ":/registry/mount.bin");
            const auto fd = call(runtime, ctx, 0x109F50BC, kPath, 1);
            require(fd > 2 && fd < 64, "mount open failed");
            for (unsigned i = 0; i < 8; ++i) runtime.memory().store8(kBuffer + i, 0xA5);
            require(call(runtime, ctx, 0x6A638D83, fd, kBuffer, 8) == 4, "mount read size differs");
            for (unsigned i = 0; i < 4; ++i)
                require(runtime.memory().load8(kBuffer + i) == 0x10 * (index + 1) + i,
                        "mount read data came from another device");
            for (unsigned i = 4; i < 8; ++i)
                require(runtime.memory().load8(kBuffer + i) == 0xA5, "read touched bytes beyond EOF");
            require(call(runtime, ctx, 0x810C4BC3, fd) == 0, "mount close failed");
        }
    }
    // Return through the Kernel's real thread-return trampoline.
    ctx.pc = ctx.gpr[31];
}
}

int main(int argc, char **argv) {
    if (argc != 4) return 64;
    root = argv[1];
    configured = std::string(argv[2]) == "configured";
    if (!configured && std::string(argv[2]) != "unconfigured") return 64;
    psprecomp::Runtime runtime;
    pspweb::Kernel actual(runtime);
    try {
        actual.set_roots(root / "disc", root / "ms0");
        actual.set_flash_root(root / "flash0");
        if (configured) actual.set_flash1_root(root / "flash1");
        actual.install({{"IoFileMgrForUser", 0x109F50BC, 0},
                        {"IoFileMgrForUser", 0x6A638D83, 0},
                        {"IoFileMgrForUser", 0x810C4BC3, 0}});
        runtime.register_function(kEntry, run, "mount-contract");
        actual.boot(kEntry, 0, "mount-contract", 0xC0000000);
        actual.frame(12);
        require(checks == (configured ? 44u : 1u), "fixture caller did not execute all routing checks");
        require(runtime.stop_reason() == "idle" && actual.halt_reason() == "no threads left",
                "fixture did not reach normal thread quiescence");
        std::ofstream output(argv[3], std::ios::binary);
        output << "{\"schema\":\"psprecomp.native-mount-check.v1\",\"mode\":\""
               << (configured ? "configured" : "unconfigured") << "\",\"checks\":" << checks
               << ",\"passed\":true,\"scope\":\"host mount routing; no PSP I/O equivalence claim\"}\n";
        return output.good() ? 0 : 1;
    } catch (const std::exception &error) {
        std::ofstream output(argv[3], std::ios::binary);
        output << "{\"schema\":\"psprecomp.native-mount-check.v1\",\"passed\":false,\"error\":"
               << json(error.what()) << ",\"checks\":" << checks
               << ",\"runtime_stop\":" << json(runtime.stop_reason())
               << ",\"kernel_stop\":" << json(actual.halt_reason()) << "}\n";
        return 2;
    }
}
