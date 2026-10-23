// SPDX-License-Identifier: MIT
// Compare captured Registry category calls through one native Kernel domain.
#include "kernel.hpp"
#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr std::uint32_t kEntry = 0x08804000;
constexpr std::uint32_t kReturn = 0x0BADF00C;
constexpr std::uint32_t kParentEntry = 0x08803F00;
constexpr std::uint32_t kOpenRegistry = 0x92E41280;
constexpr std::uint32_t kCloseRegistry = 0xFA8A5739;
constexpr std::uint32_t kOpenCategory = 0x1D8A762E;
constexpr std::uint32_t kCloseCategory = 0x0CAE832B;
constexpr std::uint32_t kWindowSize = 328;
std::ifstream fixture;
std::ofstream output;
bool finished, inject_close, inject_output, injected;
pspweb::Kernel *active_kernel;
std::int32_t parent_uid, worker_uid;

struct CategoryBinding {
    std::uint32_t native_value;
    std::uint32_t live_opens;
};
std::map<std::uint32_t, CategoryBinding> category_bindings;
std::map<std::uint32_t, std::uint32_t> output_slots;
bool all_handle_relations_valid = true;

std::string hex(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

std::uint32_t parse_hex(const std::string &text) {
    std::string digits = text;
    if (digits.size() >= 2 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X'))
        digits.erase(0, 2);
    if (digits.empty()) throw std::runtime_error("empty hexadecimal Registry fixture value");
    std::size_t used = 0;
    const auto value = std::stoull(digits, &used, 16);
    if (used != digits.size() || value > 0xFFFFFFFFULL)
        throw std::runtime_error("invalid hexadecimal Registry fixture value");
    return static_cast<std::uint32_t>(value);
}

unsigned nibble(char value) {
    if (value >= '0' && value <= '9') return static_cast<unsigned>(value - '0');
    if (value >= 'a' && value <= 'f') return static_cast<unsigned>(value - 'a' + 10);
    throw std::runtime_error("invalid byte encoding in Registry category fixture");
}

std::string bytes(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t size) {
    std::ostringstream out;
    for (std::uint32_t index = 0; index < size; ++index)
        out << std::hex << std::setw(2) << std::setfill('0') << unsigned(memory.load8(address + index));
    return out.str();
}

std::vector<std::uint8_t> decode_bytes(const std::string &encoded) {
    if (encoded.empty() || encoded.size() != kWindowSize * 2)
        throw std::runtime_error("Registry category fixture window must be exactly 328 bytes");
    std::vector<std::uint8_t> decoded(kWindowSize);
    for (std::uint32_t index = 0; index < kWindowSize; ++index)
        decoded[index] = static_cast<std::uint8_t>((nibble(encoded[index * 2]) << 4) | nibble(encoded[index * 2 + 1]));
    return decoded;
}

std::uint32_t word_at(const std::vector<std::uint8_t> &data, std::size_t offset) {
    if (offset > data.size() || data.size() - offset < 4)
        throw std::runtime_error("typed Registry handle word outside guard window");
    return std::uint32_t(data[offset]) | (std::uint32_t(data[offset + 1]) << 8) |
        (std::uint32_t(data[offset + 2]) << 16) | (std::uint32_t(data[offset + 3]) << 24);
}

void store_word(std::vector<std::uint8_t> &data, std::size_t offset, std::uint32_t value) {
    if (offset > data.size() || data.size() - offset < 4)
        throw std::runtime_error("typed Registry handle word outside guard window");
    for (unsigned byte = 0; byte < 4; ++byte)
        data[offset + byte] = static_cast<std::uint8_t>(value >> (byte * 8));
}

void start_worker(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto continuation = ctx.gpr[31];
    parent_uid = active_kernel->current_thread_id();
    if (active_kernel->current_user_level() != 4)
        throw std::runtime_error("category fixture requires the actual VSH parent");
    const char name[] = "registry-category-worker";
    for (unsigned index = 0; index < sizeof(name); ++index)
        runtime.memory().store8(0x08803000 + index, static_cast<std::uint8_t>(name[index]));
    ctx.gpr[4] = 0x08803000;
    ctx.gpr[5] = kEntry;
    ctx.gpr[6] = 0x20;
    ctx.gpr[7] = 0x10000;
    ctx.gpr[8] = 0x00104000;
    ctx.gpr[9] = 0;
    runtime.invoke_import("ThreadManForUser", 0x446D8DE6, ctx);
    worker_uid = static_cast<std::int32_t>(ctx.gpr[2]);
    if (worker_uid <= 0) throw std::runtime_error("category worker CreateThread failed");
    ctx.gpr[4] = static_cast<std::uint32_t>(worker_uid);
    ctx.gpr[5] = ctx.gpr[6] = 0;
    runtime.invoke_import("ThreadManForUser", 0xF475845D, ctx);
    if (ctx.gpr[2] != 0) throw std::runtime_error("category worker StartThread failed");
    ctx.gpr[2] = 0;
    ctx.gpr[31] = continuation;
    ctx.pc = continuation;
}

bool known_nid(std::uint32_t nid) {
    return nid == kOpenRegistry || nid == kCloseRegistry || nid == kOpenCategory || nid == kCloseCategory;
}

void rewrite_previous_output_slots(std::vector<std::uint8_t> &data, std::uint32_t window) {
    for (const auto &[address, reference_value] : output_slots) {
        const std::uint64_t slot = address;
        const std::uint64_t begin = window;
        const std::uint64_t end = begin + data.size();
        if (slot < begin || slot + 4 > end) continue;
        const auto offset = static_cast<std::size_t>(slot - begin);
        if (word_at(data, offset) != reference_value) continue;
        const auto mapping = category_bindings.find(reference_value);
        if (mapping != category_bindings.end()) store_word(data, offset, mapping->second.native_value);
    }
}

void run_cases(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto entry_ra = ctx.gpr[31];
    if (active_kernel->current_thread_id() != worker_uid || worker_uid == parent_uid ||
        active_kernel->current_thread_attributes() != 0x00104000 ||
        !active_kernel->current_thread_stack_contains(ctx.gpr[29]))
        throw std::runtime_error("category fixture did not run on its naturally created worker");
    output << "{\"schema\":\"psprecomp.registry.category-native.v1\",\"dispatch\":\"Runtime.invoke_import\","
           << "\"caller_profile\":\"vsh-created-worker\",\"caller\":{\"created_by\":\"Runtime.invoke_import\","
           << "\"parent_uid\":" << parent_uid << ",\"uid\":" << worker_uid
           << ",\"requested_attr\":\"0x00104000\",\"attr\":\"" << hex(active_kernel->current_thread_attributes())
           << "\",\"sp_in_owned_stack\":true,\"user_level\":" << active_kernel->current_user_level()
           << ",\"k1\":\"" << hex(ctx.gpr[27]) << "\",\"sp\":\"" << hex(ctx.gpr[29])
           << "\",\"gp\":\"" << hex(ctx.gpr[28]) << "\"},\"operations\":[";

    std::uint32_t window = 0;
    bool has_window = false;
    bool first = true;
    std::string line;
    while (std::getline(fixture, line)) {
        std::istringstream row(line);
        std::string operation;
        row >> operation;
        if (operation == "window") {
            std::string encoded;
            row >> std::hex >> window >> encoded;
            if (row.fail()) throw std::runtime_error("malformed Registry category window row");
            auto decoded = decode_bytes(encoded);
            if (!runtime.memory().contains(window, static_cast<std::uint32_t>(decoded.size())))
                throw std::runtime_error("Registry category window outside memory");
            rewrite_previous_output_slots(decoded, window);
            for (std::uint32_t index = 0; index < decoded.size(); ++index)
                runtime.memory().store8(window + index, decoded[index]);
            has_window = true;
        } else if (operation == "call") {
            std::string name, expected_result_text, reference_output_text;
            std::uint32_t nid = 0, count = 0;
            row >> name >> std::hex >> nid >> count;
            if (!has_window || count != 4 || !known_nid(nid))
                throw std::runtime_error("unsupported Registry category fixture call");
            for (unsigned index = 0; index < count; ++index) row >> std::hex >> ctx.gpr[4 + index];
            row >> expected_result_text >> reference_output_text;
            if (row.fail()) throw std::runtime_error("malformed Registry category call row");
            const auto expected_result = parse_hex(expected_result_text);
            const bool open_category = nid == kOpenCategory;
            const bool close_category = nid == kCloseCategory;
            const bool has_reference_output = reference_output_text != "-";
            if ((has_reference_output && (!open_category || expected_result != 0)) ||
                (open_category && ((expected_result == 0) != has_reference_output)))
                throw std::runtime_error("typed category output metadata disagrees with reference result");
            const auto reference_output = has_reference_output ? parse_hex(reference_output_text) : 0;
            bool relation_valid = true;
            const auto reference_category_arg = ctx.gpr[4];

            if (open_category) {
                const auto output_address = ctx.gpr[7];
                const std::uint64_t window_end = std::uint64_t(window) + kWindowSize;
                if ((output_address & 3) != 0 || output_address < window ||
                    std::uint64_t(output_address) + 4 > window_end || !runtime.memory().contains(output_address, 4))
                    throw std::runtime_error("category output word is not wholly inside its guarded window");
            }

            if (close_category) {
                const auto binding = category_bindings.find(reference_category_arg);
                if (binding != category_bindings.end()) ctx.gpr[4] = binding->second.native_value;
                else {
                    for (const auto &[reference_value, existing] : category_bindings) {
                        (void)reference_value;
                        if (existing.live_opens != 0 && existing.native_value == ctx.gpr[4]) relation_valid = false;
                    }
                }
            }
            ctx.pc = kEntry;
            ctx.gpr[31] = kReturn;
            const auto before = ctx;
            const auto before_memory = bytes(runtime.memory(), window, kWindowSize);
            runtime.invoke_import("sceReg", nid, ctx);
            const auto dispatch_result = ctx.gpr[2];
            std::uint32_t output_address = 0;
            std::uint32_t native_output = 0;
            if (open_category) {
                output_address = before.gpr[7];
                native_output = runtime.memory().load32(output_address);
                if (expected_result == 0 && dispatch_result == 0) {
                    auto existing = category_bindings.find(reference_output);
                    if (existing != category_bindings.end()) {
                        if (existing->second.live_opens == 0 || existing->second.native_value != native_output)
                            relation_valid = false;
                    } else {
                        for (const auto &[other_reference, other] : category_bindings)
                            if (other_reference != reference_output && other.live_opens != 0 && other.native_value == native_output)
                                relation_valid = false;
                        if (relation_valid) category_bindings.emplace(reference_output, CategoryBinding{native_output, 0});
                    }
                    const auto mapped = category_bindings.find(reference_output);
                    if (relation_valid && mapped != category_bindings.end() && mapped->second.native_value == native_output) {
                        ++mapped->second.live_opens;
                        output_slots[output_address] = reference_output;
                    } else relation_valid = false;
                }
            }
            if (close_category && expected_result == 0 && dispatch_result == 0) {
                const auto mapped = category_bindings.find(reference_category_arg);
                if (mapped == category_bindings.end() || mapped->second.live_opens == 0) relation_valid = false;
                else --mapped->second.live_opens;
            }
            const auto actual_result = dispatch_result;
            std::uint32_t injected_guard_offset = 0xFFFFFFFFu;
            if (!injected && inject_close && close_category) {
                ctx.gpr[2] ^= 1;
                injected = true;
            }
            if (!injected && inject_output && open_category && expected_result == 0 && dispatch_result == 0) {
                bool found = false;
                for (std::uint32_t offset = kWindowSize; offset > 0; --offset) {
                    const auto candidate = offset - 1;
                    const auto address = window + candidate;
                    bool typed = false;
                    for (const auto &[slot, reference_value] : output_slots) {
                        (void)reference_value;
                        if (address >= slot && address < std::uint64_t(slot) + 4) typed = true;
                    }
                    if (address >= output_address && address < std::uint64_t(output_address) + 4) typed = true;
                    if (typed) continue;
                    runtime.memory().store8(address, runtime.memory().load8(address) ^ 1);
                    injected_guard_offset = candidate;
                    injected = true;
                    found = true;
                    break;
                }
                if (!found) throw std::runtime_error("no non-handle guard byte available for injection");
            }
            all_handle_relations_valid = all_handle_relations_valid && relation_valid;
            bool preserved = ctx.gpr[29] == before.gpr[29] && ctx.gpr[28] == before.gpr[28]
                && ctx.gpr[30] == before.gpr[30];
            for (unsigned reg = 16; reg <= 23; ++reg) preserved &= ctx.gpr[reg] == before.gpr[reg];
            if (!first) output << ',';
            first = false;
            output << "{\"case\":\"" << name << "\",\"library\":\"sceReg\",\"nid\":\"" << hex(nid)
                   << "\",\"args\":[";
            for (std::uint32_t index = 0; index < count; ++index) {
                if (index) output << ',';
                output << '\"' << hex(before.gpr[4 + index]) << '\"';
            }
            output << "],\"dispatch_result\":\"" << hex(actual_result) << "\",\"result\":\"" << hex(ctx.gpr[2])
                   << "\",\"handle_relation_valid\":" << (relation_valid ? "true" : "false")
                   << ",\"injected_guard_offset\":" << injected_guard_offset
                   << ",\"guards\":{\"window_address\":\"" << hex(window)
                   << "\",\"window_length\":" << kWindowSize << ",\"before_hex\":\"" << before_memory
                   << "\",\"after_hex\":\"" << bytes(runtime.memory(), window, kWindowSize)
                   << "\"},\"witness\":{\"callee_saved_preserved\":" << (preserved ? "true" : "false")
                   << ",\"k1_preserved\":" << (ctx.gpr[27] == before.gpr[27] ? "true" : "false")
                   << ",\"continuation\":\"" << hex(ctx.pc) << "\"}}";
            if (row.fail()) throw std::runtime_error("malformed Registry category fixture");
            has_window = false;
        } else throw std::runtime_error("unknown Registry category fixture operation");
    }
    if (has_window) throw std::runtime_error("Registry category fixture ended without its call");
    if ((inject_close || inject_output) && !injected)
        throw std::runtime_error("Registry category negative did not reach its injection");
    output << "],\"status\":\"complete\",\"injected\":" << (injected ? "true" : "false")
           << ",\"handle_relations_valid\":" << (all_handle_relations_valid ? "true" : "false") << "}\n";
    output.flush();
    finished = true;
    ctx.gpr[2] = 0;
    ctx.gpr[31] = entry_ra;
    ctx.pc = entry_ra;
}
}

int main(int argc, char **argv) try {
    if (argc != 4 && argc != 5) return 64;
    if (argc == 5) {
        inject_close = std::string(argv[4]) == "--inject-close-result";
        inject_output = std::string(argv[4]) == "--inject-output-guard";
        if (!inject_close && !inject_output) return 64;
    }
    fixture.open(argv[1]);
    output.open(argv[2]);
    if (!fixture || !output) return 66;
    psprecomp::Runtime runtime;
    pspweb::Kernel kernel(runtime);
    active_kernel = &kernel;
    std::map<std::uint32_t, std::uint32_t> windows;
    std::ifstream reservation_source(argv[1]);
    std::string line;
    while (std::getline(reservation_source, line)) {
        std::istringstream row(line);
        std::string operation;
        row >> operation;
        if (operation != "window") continue;
        std::string encoded;
        std::uint32_t address = 0;
        row >> std::hex >> address >> encoded;
        const auto decoded = decode_bytes(encoded);
        if (row.fail() || !runtime.memory().contains(address, static_cast<std::uint32_t>(decoded.size())))
            throw std::runtime_error("invalid owned Registry category window");
        const auto [where, inserted] = windows.emplace(address, static_cast<std::uint32_t>(decoded.size()));
        if (!inserted && where->second != decoded.size())
            throw std::runtime_error("inconsistent Registry category window");
    }
    for (const auto &[address, size] : windows) kernel.reserve(address, size, "registry-category-window");
    kernel.set_flash1_root(argv[3]);
    kernel.install({});
    runtime.register_function(kEntry, run_cases, "registry-category-contract-driver");
    runtime.register_function(kParentEntry, start_worker, "registry-category-parent");
    kernel.boot(kParentEntry, 0, "registry-category-contract-driver", 0xC0000000);
    for (unsigned frame = 0; frame < 8 && !finished; ++frame)
        if (!kernel.frame(1000)) break;
    return finished ? 0 : 2;
} catch (const std::exception &error) {
    std::cerr << "Registry category fixture rejected: " << error.what() << '\n';
    return 2;
}
