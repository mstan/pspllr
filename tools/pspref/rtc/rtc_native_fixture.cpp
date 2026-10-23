// SPDX-License-Identifier: MIT
// Exercise the selected native RTC registration handlers through one Kernel.
#include "kernel.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr std::uint32_t kParentEntry = 0x08803F00u;
constexpr std::uint32_t kWorkerEntry = 0x08804000u;
constexpr std::uint32_t kReturnPc = 0x0BADF00Cu;
constexpr std::uint32_t kCreateThread = 0x446D8DE6u;
constexpr std::uint32_t kStartThread = 0xF475845Du;
constexpr std::uint32_t kCreateCallback = 0xE81CAF8Fu;
constexpr std::uint32_t kRegisterCallback = 0xFB3B18CDu;
constexpr std::uint32_t kUnregisterCallback = 0x6A676D2Du;
constexpr std::uint32_t kCallbackNameFirst = 0x08803000u;
constexpr std::uint32_t kCallbackNameSecond = 0x08803020u;
constexpr std::uint32_t kParentName = 0x08802F00u;
constexpr std::uint32_t kNoRegistration = 0xFFFFFFFFu;
constexpr std::uint32_t kRequestedWorkerAttr = 0x00104000u;

struct InputCall {
    std::string label;
    std::uint32_t nid{};
    std::array<std::string, 4> arguments;
};

struct CallbackState {
    bool exists{};
    pspweb::KernelCallbackRecord record{};
};

struct State {
    std::uint32_t registration_uid{kNoRegistration};
    CallbackState first;
    CallbackState second;
};

struct Witness {
    std::uint32_t pc_before{}, pc_after{}, ra_before{}, ra_after{};
    std::uint32_t gp_before{}, gp_after{}, sp_before{}, sp_after{};
    std::uint32_t k1_before{}, k1_after{};
    bool callee_saved_preserved{};
    bool same_context_object{};
    bool same_thread_uid{};
    std::int32_t thread_before{}, thread_after{};
};

struct Operation {
    std::string label;
    std::uint32_t nid{};
    std::array<std::uint32_t, 4> arguments{};
    std::uint32_t result{};
    State before, after;
    Witness witness;
};

struct CallbackInput {
    std::uint32_t uid{};
    pspweb::KernelCallbackRecord record{};
    Witness witness;
};

std::ifstream input;
std::ofstream report;
pspweb::Kernel *active_kernel{};
std::int32_t parent_uid{};
std::int32_t worker_uid{};
unsigned parent_user_level{};
bool finished{};
std::uint32_t callback_entry{};
std::uint32_t callback_common_arg{};

std::string hex(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

void json_string(std::ostream &out, const std::string &value) {
    out << '"';
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << static_cast<char>(c);
        else if (c < 0x20) {
            out << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                << static_cast<unsigned>(c) << std::dec;
        } else out << static_cast<char>(c);
    }
    out << '"';
}

std::uint32_t parse_u32(const std::string &text) {
    if (text.empty()) throw std::runtime_error("empty native RTC fixture word");
    std::size_t used = 0;
    const auto value = std::stoull(text, &used, 0);
    if (used != text.size() || value > 0xFFFFFFFFULL)
        throw std::runtime_error("invalid native RTC fixture word");
    return static_cast<std::uint32_t>(value);
}

bool known_nid(std::uint32_t nid) {
    return nid == kRegisterCallback || nid == kUnregisterCallback;
}

std::vector<InputCall> read_input() {
    std::vector<InputCall> calls;
    std::string line;
    bool saw_callback = false;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::string operation;
        row >> operation;
        if (operation.empty()) continue;
        if (operation == "callback") {
            std::string entry, common;
            row >> entry >> common;
            std::string extra;
            if (row.fail() || (row >> extra)) throw std::runtime_error("malformed callback fixture row");
            callback_entry = parse_u32(entry);
            callback_common_arg = parse_u32(common);
            if ((callback_entry & 3u) != 0 || callback_entry < 0x08000000u || callback_entry >= 0x0A000000u)
                throw std::runtime_error("callback entry is not in bounded PSP RAM");
            saw_callback = true;
        } else if (operation == "call") {
            if (!saw_callback) throw std::runtime_error("RTC calls precede callback input metadata");
            InputCall call;
            std::string nid;
            row >> call.label >> nid >> call.arguments[0] >> call.arguments[1] >> call.arguments[2] >> call.arguments[3];
            std::string extra;
            if (row.fail() || (row >> extra)) throw std::runtime_error("malformed native RTC call row");
            call.nid = parse_u32(nid);
            if (!known_nid(call.nid)) throw std::runtime_error("fixture contains an unsupported RTC NID");
            calls.push_back(std::move(call));
        } else {
            throw std::runtime_error("unsupported native RTC fixture directive");
        }
    }
    if (!saw_callback || calls.size() != 8)
        throw std::runtime_error("native RTC fixture must contain callback metadata and eight calls");
    return calls;
}

State snapshot(const pspweb::Kernel &kernel, std::int32_t first_uid, std::int32_t second_uid) {
    State state;
    state.registration_uid = kernel.rtc_callback_registration();
    state.first.exists = kernel.callback_snapshot(first_uid, state.first.record);
    state.second.exists = kernel.callback_snapshot(second_uid, state.second.record);
    return state;
}

void write_callback(std::ostream &out, const CallbackState &state) {
    out << "{\"exists\":" << (state.exists ? "true" : "false");
    if (state.exists) {
        const auto &item = state.record;
        out << ",\"uid\":"; json_string(out, hex(static_cast<std::uint32_t>(item.uid)));
        out << ",\"owner_thread_uid\":"; json_string(out, hex(static_cast<std::uint32_t>(item.owner_thread_uid)));
        out << ",\"entry\":"; json_string(out, hex(item.entry));
        out << ",\"common_arg\":"; json_string(out, hex(item.common_arg));
        out << ",\"creator_gp\":"; json_string(out, hex(item.creator_gp));
        out << ",\"pending\":" << (item.pending ? "true" : "false")
            << ",\"notify_count\":" << item.notify_count << ",\"notify_arg\":";
        json_string(out, hex(item.notify_arg));
    }
    out << '}';
}

void write_state(std::ostream &out, const State &state) {
    out << "{\"registration_uid\":"; json_string(out, hex(state.registration_uid));
    out << ",\"first\":"; write_callback(out, state.first);
    out << ",\"second\":"; write_callback(out, state.second);
    out << '}';
}

void write_witness(std::ostream &out, const Witness &witness) {
    out << "{\"pc_before\":"; json_string(out, hex(witness.pc_before));
    out << ",\"pc_after\":"; json_string(out, hex(witness.pc_after));
    out << ",\"ra_before\":"; json_string(out, hex(witness.ra_before));
    out << ",\"ra_after\":"; json_string(out, hex(witness.ra_after));
    out << ",\"gp_before\":"; json_string(out, hex(witness.gp_before));
    out << ",\"gp_after\":"; json_string(out, hex(witness.gp_after));
    out << ",\"sp_before\":"; json_string(out, hex(witness.sp_before));
    out << ",\"sp_after\":"; json_string(out, hex(witness.sp_after));
    out << ",\"k1_before\":"; json_string(out, hex(witness.k1_before));
    out << ",\"k1_after\":"; json_string(out, hex(witness.k1_after));
    out << ",\"callee_saved_preserved\":" << (witness.callee_saved_preserved ? "true" : "false")
        << ",\"same_context_object\":" << (witness.same_context_object ? "true" : "false")
        << ",\"same_thread_uid\":" << (witness.same_thread_uid ? "true" : "false")
        << ",\"thread_before\":" << witness.thread_before << ",\"thread_after\":" << witness.thread_after << '}';
}

Witness call_witness(const psprecomp::AllegrexContext &before,
                     const psprecomp::AllegrexContext &after,
                     const pspweb::Kernel &kernel, std::int32_t thread_before,
                     const psprecomp::AllegrexContext *same_context) {
    Witness witness;
    witness.pc_before = before.pc;
    witness.pc_after = after.pc;
    witness.ra_before = before.gpr[31];
    witness.ra_after = after.gpr[31];
    witness.gp_before = before.gpr[28];
    witness.gp_after = after.gpr[28];
    witness.sp_before = before.gpr[29];
    witness.sp_after = after.gpr[29];
    witness.k1_before = before.gpr[27];
    witness.k1_after = after.gpr[27];
    witness.callee_saved_preserved = true;
    for (unsigned reg = 16; reg <= 23; ++reg)
        witness.callee_saved_preserved &= before.gpr[reg] == after.gpr[reg];
    witness.callee_saved_preserved &= before.gpr[30] == after.gpr[30];
    witness.same_context_object = same_context == &after;
    witness.thread_before = thread_before;
    witness.thread_after = kernel.current_thread_id();
    witness.same_thread_uid = witness.thread_before == witness.thread_after;
    return witness;
}

void start_worker(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto continuation = ctx.gpr[31];
    parent_uid = active_kernel->current_thread_id();
    parent_user_level = active_kernel->current_user_level();
    if (parent_uid <= 0 || parent_user_level != 4u)
        throw std::runtime_error("RTC fixture did not start in the VSH parent context");
    const char name[] = "rtc-registration-worker";
    for (std::size_t index = 0; index < sizeof(name); ++index)
        runtime.memory().store8(kParentName + static_cast<std::uint32_t>(index),
                                static_cast<std::uint8_t>(name[index]));
    ctx.gpr[4] = kParentName;
    ctx.gpr[5] = kWorkerEntry;
    ctx.gpr[6] = 0x20u;
    ctx.gpr[7] = 0x10000u;
    ctx.gpr[8] = kRequestedWorkerAttr;
    ctx.gpr[9] = 0u;
    runtime.invoke_import("ThreadManForUser", kCreateThread, ctx);
    worker_uid = static_cast<std::int32_t>(ctx.gpr[2]);
    if (worker_uid <= 0) throw std::runtime_error("native RTC worker CreateThread failed");
    ctx.gpr[4] = static_cast<std::uint32_t>(worker_uid);
    ctx.gpr[5] = ctx.gpr[6] = 0u;
    runtime.invoke_import("ThreadManForUser", kStartThread, ctx);
    if (ctx.gpr[2] != 0u) throw std::runtime_error("native RTC worker StartThread failed");
    ctx.gpr[2] = 0u;
    ctx.gpr[31] = continuation;
    ctx.pc = continuation;
}

CallbackInput create_callback(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx,
                              std::uint32_t name_address, const char *name,
                              std::uint32_t entry, std::uint32_t common,
                              pspweb::Kernel &kernel) {
    for (std::size_t index = 0; name[index] != '\0'; ++index)
        runtime.memory().store8(name_address + static_cast<std::uint32_t>(index),
                                static_cast<std::uint8_t>(name[index]));
    runtime.memory().store8(name_address + static_cast<std::uint32_t>(std::char_traits<char>::length(name)), 0u);
    ctx.gpr[4] = name_address;
    ctx.gpr[5] = entry;
    ctx.gpr[6] = common;
    ctx.gpr[7] = 0u;
    ctx.gpr[31] = kReturnPc;
    const auto thread_before = kernel.current_thread_id();
    const auto before = ctx;
    runtime.invoke_import("ThreadManForUser", kCreateCallback, ctx);
    CallbackInput result;
    result.uid = ctx.gpr[2];
    result.witness = call_witness(before, ctx, kernel, thread_before, &ctx);
    if (result.uid == 0u || result.uid > 0x7FFFFFFFu || ctx.pc != kReturnPc || runtime.stopped())
        throw std::runtime_error("native callback input creation failed");
    if (!kernel.callback_snapshot(static_cast<std::int32_t>(result.uid), result.record))
        throw std::runtime_error("ThreadMan import did not create an observable callback record");
    if (result.record.owner_thread_uid != thread_before || result.record.entry != entry ||
        result.record.common_arg != common || result.record.creator_gp != before.gpr[28])
        throw std::runtime_error("native callback record differs from the actual CreateCallback invocation");
    return result;
}

void write_input(std::ostream &out, const CallbackInput &item, const char *role) {
    out << "{\"role\":"; json_string(out, role);
    out << ",\"uid\":"; json_string(out, hex(item.uid));
    out << ",\"owner_thread_uid\":"; json_string(out, hex(static_cast<std::uint32_t>(item.record.owner_thread_uid)));
    out << ",\"entry\":"; json_string(out, hex(item.record.entry));
    out << ",\"common_arg\":"; json_string(out, hex(item.record.common_arg));
    out << ",\"creator_gp\":"; json_string(out, hex(item.record.creator_gp));
    out << ",\"pending\":" << (item.record.pending ? "true" : "false")
        << ",\"notify_count\":" << item.record.notify_count << ",\"notify_arg\":";
    json_string(out, hex(item.record.notify_arg));
    out << ",\"creation_dispatch\":\"Runtime.invoke_import\",\"creation_abi\":";
    write_witness(out, item.witness);
    out << '}';
}

void run_worker(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const auto entry_ra = ctx.gpr[31];
    auto &kernel = *active_kernel;
    const std::int32_t current_uid = kernel.current_thread_id();
    if (current_uid != worker_uid || current_uid == parent_uid ||
        kernel.current_thread_attributes() != kRequestedWorkerAttr ||
        kernel.current_user_level() != 8u || !kernel.current_thread_stack_contains(ctx.gpr[29]))
        throw std::runtime_error("RTC fixture did not execute on the naturally scheduled 0x00104000 child");

    auto calls = read_input();
    const auto first = create_callback(runtime, ctx, kCallbackNameFirst, "rtc-native-first",
                                       callback_entry, callback_common_arg, kernel);
    const auto second = create_callback(runtime, ctx, kCallbackNameSecond, "rtc-native-second",
                                        callback_entry, callback_common_arg, kernel);
    if (first.uid == second.uid) throw std::runtime_error("Kernel callback UIDs are not distinct");

    std::vector<Operation> results;
    results.reserve(calls.size());
    for (const auto &call : calls) {
        Operation observed;
        observed.label = call.label;
        observed.nid = call.nid;
        for (unsigned index = 0; index < 4; ++index) {
            const auto &arg = call.arguments[index];
            if (arg == "worker") observed.arguments[index] = static_cast<std::uint32_t>(worker_uid);
            else if (arg == "first") observed.arguments[index] = first.uid;
            else if (arg == "second") observed.arguments[index] = second.uid;
            else observed.arguments[index] = parse_u32(arg);
        }
        ctx.gpr[4] = observed.arguments[0];
        ctx.gpr[5] = observed.arguments[1];
        ctx.gpr[6] = observed.arguments[2];
        ctx.gpr[7] = observed.arguments[3];
        // Controlled caller-saved test values; thread GP/SP/K1 remain scheduler-owned.
        for (unsigned reg = 16; reg <= 23; ++reg) ctx.gpr[reg] = 0xD00D0000u + reg;
        ctx.gpr[30] = 0xD00D0030u;
        ctx.gpr[31] = kReturnPc;
        const auto before_cpu = ctx;
        const auto thread_before = kernel.current_thread_id();
        observed.before = snapshot(kernel, static_cast<std::int32_t>(first.uid),
                                   static_cast<std::int32_t>(second.uid));
        runtime.invoke_import("sceRtc", call.nid, ctx);
        if (runtime.stopped())
            throw std::runtime_error("native Runtime stopped while dispatching an RTC Register/Unregister import");
        observed.result = ctx.gpr[2];
        observed.after = snapshot(kernel, static_cast<std::int32_t>(first.uid),
                                  static_cast<std::int32_t>(second.uid));
        observed.witness = call_witness(before_cpu, ctx, kernel, thread_before, &ctx);
        results.push_back(std::move(observed));
    }

    report << "{\"schema\":\"psprecomp.rtc.registration-native.v1\",\"status\":\"complete\","
           << "\"dispatch\":\"Runtime.invoke_import\",\"caller_profile\":\"vsh-created-worker\","
           << "\"claim_scope\":\"eight RTC Register/Unregister cases through selected native handlers on a Kernel-scheduled child; callback objects are actual native ThreadMan fixture inputs, not original ThreadMan or delivery qualification\","
           << "\"caller\":{\"created_by\":\"Runtime.invoke_import\",\"parent_uid\":" << parent_uid
           << ",\"uid\":" << worker_uid << ",\"parent_user_level\":" << parent_user_level
           << ",\"requested_attr\":";
    json_string(report, hex(kRequestedWorkerAttr));
    report << ",\"attributes\":"; json_string(report, hex(kernel.current_thread_attributes()));
    report << ",\"user_level\":" << kernel.current_user_level() << ",\"sp_in_owned_stack\":true,\"gp\":";
    json_string(report, hex(ctx.gpr[28]));
    report << ",\"sp\":"; json_string(report, hex(ctx.gpr[29]));
    report << ",\"k1\":"; json_string(report, hex(ctx.gpr[27]));
    report << "},\"callback_inputs\":[";
    write_input(report, first, "first"); report << ',';
    write_input(report, second, "second");
    report << "],\"operations\":[";
    for (std::size_t index = 0; index < results.size(); ++index) {
        if (index != 0) report << ',';
        const auto &item = results[index];
        report << "{\"case\":"; json_string(report, item.label);
        report << ",\"library\":\"sceRtc\",\"nid\":"; json_string(report, hex(item.nid));
        report << ",\"args\":[";
        for (std::size_t arg = 0; arg < item.arguments.size(); ++arg) {
            if (arg != 0) report << ',';
            json_string(report, hex(item.arguments[arg]));
        }
        report << "],\"dispatch_result\":"; json_string(report, hex(item.result));
        report << ",\"result\":"; json_string(report, hex(item.result));
        report << ",\"state_before\":"; write_state(report, item.before);
        report << ",\"state_after\":"; write_state(report, item.after);
        report << ",\"witness\":"; write_witness(report, item.witness);
        report << '}';
    }
    report << "],\"summary\":{\"all_eight_cases_reached\":"
           << (results.size() == 8 ? "true" : "false")
           << ",\"callback_delivery_tested\":false,\"delete_callback_tested\":false,"
           << "\"callback_cleanup\":\"isolated Kernel destruction\"}}\n";
    report.flush();
    finished = true;
    ctx.gpr[2] = 0u;
    ctx.gpr[31] = entry_ra;
    ctx.pc = entry_ra;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 3) return 64;
    input.open(argv[1], std::ios::binary);
    report.open(argv[2], std::ios::binary);
    if (!input || !report) return 66;

    psprecomp::Runtime runtime;
    pspweb::Kernel kernel(runtime);
    active_kernel = &kernel;
    kernel.install({});
    runtime.register_function(kWorkerEntry, run_worker, "rtc-registration-contract-driver");
    runtime.register_function(kParentEntry, start_worker, "rtc-registration-parent");
    kernel.boot(kParentEntry, 0u, "rtc-registration-contract-driver", 0xC0000000u);
    for (unsigned frame = 0; frame < 8u && !finished; ++frame)
        if (!kernel.frame(1000.0)) break;
    return finished ? 0 : 2;
} catch (const std::exception &error) {
    if (report.is_open()) {
        report << "{\"schema\":\"psprecomp.rtc.registration-native.v1\","
               << "\"status\":\"error\",\"error\":";
        json_string(report, error.what());
        report << "}\n";
        report.flush();
    }
    std::cerr << "Native RTC fixture failed: " << error.what() << '\n';
    return 2;
}
