// SPDX-License-Identifier: MIT
// Bounded actual-Kernel scheduler + Runtime.invoke_import fixture for a selected
// reached sceVshBridge family.
#include "profile.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Context = psprecomp::AllegrexContext;

constexpr std::uint32_t kParentEntry = 0x08F00000u;
// An authored fixture module GP, supplied through boot and inherited by CreateThread.
// Nonzero input makes an accidental GP clear observable; it is never dereferenced.
constexpr std::uint32_t kParentGp = 0x08F01000u;
constexpr std::uint32_t kWorkerEntry = 0x08F00100u;
constexpr std::uint32_t kParentContinuation = 0x08F00200u;
constexpr std::uint32_t kImportContinuation = 0x0BADF00Cu;
constexpr std::uint32_t kCallPc = 0x08F00300u;
constexpr std::uint32_t kWorkerAttr = 0x00104000u;
constexpr std::uint32_t kWorkerEntryNid = 0x446D8DE6u;
constexpr std::uint32_t kStartThreadNid = 0xF475845Du;
constexpr std::uint32_t kExitDeleteThreadNid = 0x809CE29Bu;
constexpr std::uint32_t kGetThreadIdNid = 0x293B45B8u;

struct FixtureInput {
    std::string name;
    std::array<std::uint32_t, 5> args{};
    std::size_t argument_count{};
};

struct AbiCall {
    FixtureInput input;
    std::uint32_t result{};
    std::uint32_t caller_uid{};
    std::uint32_t user_level{};
    std::uint32_t continuation{};
    bool context_preserved{};
    bool callee_saved_preserved{};
    std::array<std::uint32_t, 4> table_before{};
    std::array<std::uint32_t, 4> table_after{};
    Context before{};
    Context after{};
};

#if defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
struct PowerAbiCall {
    FixtureInput input;
    std::uint32_t result{};
    std::uint32_t caller_uid{};
    std::uint32_t user_level{};
    std::uint32_t continuation{};
    std::uint32_t stack_arg5_before{};
    std::uint32_t stack_arg5_after{};
    bool context_preserved{};
    bool callee_saved_preserved{};
    Context before{};
    Context after{};
};
#endif

struct FixtureState {
    pspweb::Kernel *kernel{};
#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
    std::shared_ptr<native_vsh_bridge_registration::State> bridge_state =
        std::make_shared<native_vsh_bridge_registration::State>();
    std::shared_ptr<std::vector<native_vsh_bridge_registration::Call>> bridge_calls =
        std::make_shared<std::vector<native_vsh_bridge_registration::Call>>();
#endif
#if defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
    std::shared_ptr<native_vsh_power_wakeup::State> power_state =
        std::make_shared<native_vsh_power_wakeup::State>();
    std::shared_ptr<std::vector<native_vsh_power_wakeup::Call>> power_calls =
        std::make_shared<std::vector<native_vsh_power_wakeup::Call>>();
#endif
    std::vector<FixtureInput> inputs;
#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
    std::vector<AbiCall> calls;
#endif
#if defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
    std::vector<PowerAbiCall> power_abi_calls;
#endif
    std::int32_t parent_uid{-1};
    std::int32_t created_uid{-1};
    std::int32_t worker_get_thread_id{-1};
    std::int32_t parent_resume_get_thread_id{-1};
    std::uint32_t parent_gp{};
    std::uint32_t parent_sp{};
    std::uint32_t parent_attr{};
    std::uint32_t worker_gp{};
    std::uint32_t worker_k1{};
    std::uint32_t worker_sp{};
    std::uint32_t worker_fp{};
    std::uint32_t worker_level{};
    std::uint32_t worker_attr{};
    bool start_thread_preempted{};
    bool worker_exit_resumed_parent{};
    bool parent_gp_restored{};
    bool parent_sp_restored{};
    bool parent_stack_owned{};
    bool worker_stack_owned{};
    bool complete{};
};

FixtureState *g_fixture{};

std::string hex(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

bool same_float_array(const std::array<float, 32> &left, const std::array<float, 32> &right) {
    for (std::size_t i = 0; i < left.size(); ++i)
        if (std::bit_cast<std::uint32_t>(left[i]) != std::bit_cast<std::uint32_t>(right[i])) return false;
    return true;
}

bool context_preserved(const Context &before, const Context &after) {
    for (std::size_t i = 1; i < before.gpr.size(); ++i)
        if (i != 2 && before.gpr[i] != after.gpr[i]) return false;
    return after.gpr[0] == 0u && before.hi == after.hi && before.lo == after.lo &&
           same_float_array(before.fpr, after.fpr) && before.fcr31 == after.fcr31 &&
           before.vfpu == after.vfpu && before.vfpu_ctrl == after.vfpu_ctrl &&
           before.vfpu_rng_w == after.vfpu_rng_w && before.vfpu_rng_z == after.vfpu_rng_z;
}

bool callee_saved_preserved(const Context &before, const Context &after) {
    for (unsigned reg = 16; reg <= 23; ++reg)
        if (before.gpr[reg] != after.gpr[reg]) return false;
    return before.gpr[27] == after.gpr[27] && before.gpr[28] == after.gpr[28] &&
           before.gpr[29] == after.gpr[29] && before.gpr[30] == after.gpr[30] &&
           before.gpr[31] == after.gpr[31];
}

struct ImportResult {
    std::uint32_t value{};
    bool context_ok{};
    bool callee_saved_ok{};
    Context before{};
    Context after{};
};

template <std::size_t N>
ImportResult invoke_import(psprecomp::Runtime &runtime, Context &ctx, const char *library,
                           std::uint32_t nid, const std::array<std::uint32_t, N> &args,
                           std::uint32_t continuation) {
    for (std::size_t i = 0; i < args.size(); ++i) ctx.gpr[4u + i] = args[i];
    ctx.pc = kCallPc;
    ctx.gpr[31] = continuation;
    const Context before = ctx;
    runtime.invoke_import(library, nid, ctx);
    return ImportResult{ctx.gpr[2], context_preserved(before, ctx),
                        callee_saved_preserved(before, ctx), before, ctx};
}

void get_thread_id(psprecomp::Runtime &runtime, Context &ctx, std::int32_t &result) {
    const auto called = invoke_import(runtime, ctx, "ThreadManForUser", kGetThreadIdNid,
                                      std::array<std::uint32_t, 5>{}, kImportContinuation);
    if (!called.context_ok || !called.callee_saved_ok || ctx.pc != kImportContinuation)
        throw std::runtime_error("GetThreadId changed caller context or continuation");
    result = static_cast<std::int32_t>(called.value);
}

void write_u32_array(std::ostream &out, const std::array<std::uint32_t, 4> &values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        out << '"' << hex(values[i]) << '"';
    }
    out << ']';
}

void write_abi(std::ostream &out, const Context &ctx) {
    out << "{\"a0\":\"" << hex(ctx.gpr[4]) << "\",\"a1\":\"" << hex(ctx.gpr[5])
        << "\",\"a2\":\"" << hex(ctx.gpr[6]) << "\",\"a3\":\"" << hex(ctx.gpr[7])
        << "\",\"gp\":\"" << hex(ctx.gpr[28]) << "\",\"k1\":\"" << hex(ctx.gpr[27])
        << "\",\"sp\":\"" << hex(ctx.gpr[29]) << "\",\"fp\":\"" << hex(ctx.gpr[30])
        << "\",\"ra\":\"" << hex(ctx.gpr[31]) << "\",\"pc\":\"" << hex(ctx.pc) << "\"}";
}

#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
void write_report(const std::string &path, const FixtureState &fixture) {
    const auto &profile = *fixture.bridge_state;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot open native report path");
    out << "{\"schema\":\"psprecomp.vshbridge.registration.native.v1\","
        << "\"dispatch\":\"Runtime.invoke_import\",\"status\":\"complete\","
        << "\"caller_profile\":\"native-kernel-created-thread-attr-0x00104000\","
        << "\"thread\":{\"parent_uid\":" << fixture.parent_uid
        << ",\"created_uid\":" << fixture.created_uid
        << ",\"worker_get_thread_id\":" << fixture.worker_get_thread_id
        << ",\"parent_resume_get_thread_id\":" << fixture.parent_resume_get_thread_id
        << ",\"worker_user_level\":" << fixture.worker_level
        << ",\"worker_attr_request\":\"0x00104000\",\"worker_attr_observed\":\""
        << hex(fixture.worker_attr) << "\",\"parent_attr_observed\":\"" << hex(fixture.parent_attr)
        << "\",\"worker_stack_owned\":" << (fixture.worker_stack_owned ? "true" : "false")
        << ",\"parent_stack_owned\":" << (fixture.parent_stack_owned ? "true" : "false")
        << ",\"worker_gp\":\"" << hex(fixture.worker_gp)
        << "\",\"worker_k1\":\"" << hex(fixture.worker_k1)
        << "\",\"worker_sp\":\"" << hex(fixture.worker_sp)
        << "\",\"worker_fp\":\"" << hex(fixture.worker_fp)
        << "\",\"parent_gp\":\"" << hex(fixture.parent_gp)
        << "\",\"parent_sp\":\"" << hex(fixture.parent_sp)
        << "\",\"start_thread_preempted\":" << (fixture.start_thread_preempted ? "true" : "false")
        << ",\"worker_exit_resumed_parent\":" << (fixture.worker_exit_resumed_parent ? "true" : "false")
        << ",\"parent_gp_restored\":" << (fixture.parent_gp_restored ? "true" : "false")
        << ",\"parent_sp_restored\":" << (fixture.parent_sp_restored ? "true" : "false") << "},\"calls\":[";
    for (std::size_t i = 0; i < fixture.calls.size(); ++i) {
        if (i) out << ',';
        const auto &call = fixture.calls[i];
        const auto &profile_call = fixture.bridge_calls->at(i);
        out << "{\"case\":\"" << call.input.name << "\",\"args\":[";
        for (std::size_t j = 0; j < call.input.argument_count; ++j) {
            if (j) out << ',';
            out << '"' << hex(call.input.args[j]) << '"';
        }
        out << "],\"slot\":\"" << hex(profile_call.slot) << "\",\"callback_id\":\""
            << hex(profile_call.callback_id) << "\",\"result\":\"" << hex(call.result)
            << "\",\"caller_uid\":" << call.caller_uid << ",\"user_level\":" << call.user_level
            << ",\"continuation\":\"" << hex(call.continuation)
            << "\",\"context_preserved\":" << (call.context_preserved ? "true" : "false")
            << ",\"callee_saved_preserved\":" << (call.callee_saved_preserved ? "true" : "false")
            << ",\"table_before\":";
        write_u32_array(out, call.table_before);
        out << ",\"table_after\":";
        write_u32_array(out, call.table_after);
        out << ",\"abi_before\":";
        write_abi(out, call.before);
        out << ",\"abi_after\":";
        write_abi(out, call.after);
        out << '}';
    }
    out << "],\"final_table\":";
    write_u32_array(out, profile.slots);
    out << "}\n";
    out.flush();
    if (!out) throw std::runtime_error("native report write failed");
}
#elif defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
void write_power_state(std::ostream &out, bool valid, std::uint32_t value) {
    out << "{\"valid\":" << (valid ? "true" : "false") << ",\"value\":";
    if (valid) out << '"' << hex(value) << '"';
    else out << "null";
    out << '}';
}

void write_report(const std::string &path, const FixtureState &fixture) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot open native report path");
    out << "{\"schema\":\"psprecomp.vshbridge.power-wakeup.native.v1\","
        << "\"dispatch\":\"Runtime.invoke_import\",\"status\":\"complete\","
        << "\"caller_profile\":\"native-kernel-created-thread-attr-0x00104000\","
        << "\"thread\":{\"parent_uid\":" << fixture.parent_uid
        << ",\"created_uid\":" << fixture.created_uid
        << ",\"worker_get_thread_id\":" << fixture.worker_get_thread_id
        << ",\"parent_resume_get_thread_id\":" << fixture.parent_resume_get_thread_id
        << ",\"worker_user_level\":" << fixture.worker_level
        << ",\"worker_attr_request\":\"0x00104000\",\"worker_attr_observed\":"
        << '"' << hex(fixture.worker_attr) << '"' << ",\"parent_attr_observed\":\""
        << hex(fixture.parent_attr) << "\",\"worker_stack_owned\":"
        << (fixture.worker_stack_owned ? "true" : "false")
        << ",\"parent_stack_owned\":" << (fixture.parent_stack_owned ? "true" : "false")
        << ",\"worker_gp\":\"" << hex(fixture.worker_gp)
        << "\",\"worker_k1\":\"" << hex(fixture.worker_k1)
        << "\",\"worker_sp\":\"" << hex(fixture.worker_sp)
        << "\",\"worker_fp\":\"" << hex(fixture.worker_fp)
        << "\",\"parent_gp\":\"" << hex(fixture.parent_gp)
        << "\",\"parent_sp\":\"" << hex(fixture.parent_sp)
        << "\",\"start_thread_preempted\":" << (fixture.start_thread_preempted ? "true" : "false")
        << ",\"worker_exit_resumed_parent\":" << (fixture.worker_exit_resumed_parent ? "true" : "false")
        << ",\"parent_gp_restored\":" << (fixture.parent_gp_restored ? "true" : "false")
        << ",\"parent_sp_restored\":" << (fixture.parent_sp_restored ? "true" : "false") << "},\"calls\":[";
    for (std::size_t i = 0; i < fixture.power_abi_calls.size(); ++i) {
        if (i) out << ',';
        const auto &call = fixture.power_abi_calls[i];
        const auto &state_call = fixture.power_calls->at(i);
        out << "{\"case\":\"" << call.input.name << "\",\"args\":[";
        for (std::size_t j = 0; j < call.input.argument_count; ++j) {
            if (j) out << ',';
            out << '"' << hex(call.input.args[j]) << '"';
        }
        out << "],\"result\":\"" << hex(call.result)
            << "\",\"caller_uid\":" << call.caller_uid
            << ",\"user_level\":" << call.user_level
            << ",\"continuation\":\"" << hex(call.continuation)
            << "\",\"context_preserved\":" << (call.context_preserved ? "true" : "false")
            << ",\"callee_saved_preserved\":" << (call.callee_saved_preserved ? "true" : "false")
            << ",\"stack_arg5_before\":\"" << hex(call.stack_arg5_before)
            << "\",\"stack_arg5_after\":\"" << hex(call.stack_arg5_after)
            << "\",\"wakeup_state_before\":";
        write_power_state(out, state_call.before_valid, state_call.before_value);
        out << ",\"wakeup_state_after\":";
        write_power_state(out, state_call.after_valid, state_call.after_value);
        out << ",\"abi_before\":";
        write_abi(out, call.before);
        out << ",\"abi_after\":";
        write_abi(out, call.after);
        out << '}';
    }
    out << "],\"final_wakeup_state\":";
    write_power_state(out, fixture.power_state->value_valid, fixture.power_state->wakeup_value);
    out << "}\n";
    out.flush();
    if (!out) throw std::runtime_error("native report write failed");
}
#endif

void parent_start(psprecomp::Runtime &runtime, Context &ctx) {
    if (g_fixture == nullptr) throw std::runtime_error("fixture state unavailable");
    g_fixture->parent_gp = ctx.gpr[28];
    g_fixture->parent_sp = ctx.gpr[29];
    const std::uint32_t module_name = ctx.gpr[5];
    g_fixture->parent_attr = g_fixture->kernel->current_thread_attributes();
    get_thread_id(runtime, ctx, g_fixture->parent_uid);
    if (g_fixture->parent_uid <= 0 || psprecomp::runtime_thread_uid() != g_fixture->parent_uid ||
        g_fixture->kernel->current_thread_id() != g_fixture->parent_uid ||
        !g_fixture->kernel->current_thread_stack_contains(g_fixture->parent_sp) ||
        g_fixture->kernel->current_user_level() != 8u)
        throw std::runtime_error("invalid parent scheduler identity");

    const auto created = invoke_import(runtime, ctx, "ThreadManForUser", kWorkerEntryNid,
        std::array<std::uint32_t, 5>{module_name, kWorkerEntry, 0x1Fu, 0x4000u, kWorkerAttr},
        kImportContinuation);
    if (!created.context_ok || !created.callee_saved_ok || ctx.pc != kImportContinuation ||
        static_cast<std::int32_t>(created.value) <= 0)
        throw std::runtime_error("CreateThread failed or changed its caller context");
    g_fixture->created_uid = static_cast<std::int32_t>(created.value);

    ctx.pc = kCallPc;
    ctx.gpr[31] = kParentContinuation;
    ctx.gpr[4] = static_cast<std::uint32_t>(g_fixture->created_uid);
    ctx.gpr[5] = 0u;
    ctx.gpr[6] = 0u;
    runtime.invoke_import("ThreadManForUser", kStartThreadNid, ctx);
    g_fixture->start_thread_preempted =
        psprecomp::runtime_thread_uid() == g_fixture->created_uid;
    if (!g_fixture->start_thread_preempted)
        throw std::runtime_error("StartThread did not hand execution to the higher-priority child");
    // StartThread changed the scheduler's active Context. Do not touch ctx here.
}

void worker_entry(psprecomp::Runtime &runtime, Context &ctx) {
    if (g_fixture == nullptr || g_fixture->created_uid <= 0)
        throw std::runtime_error("worker started without a successful CreateThread");
    g_fixture->worker_gp = ctx.gpr[28];
    g_fixture->worker_k1 = ctx.gpr[27];
    g_fixture->worker_sp = ctx.gpr[29];
    g_fixture->worker_fp = ctx.gpr[30];
    g_fixture->worker_attr = g_fixture->kernel->current_thread_attributes();
    g_fixture->worker_stack_owned = g_fixture->kernel->current_thread_stack_contains(g_fixture->worker_sp);
    get_thread_id(runtime, ctx, g_fixture->worker_get_thread_id);
    g_fixture->worker_level = g_fixture->kernel->current_user_level();
    if (g_fixture->worker_get_thread_id != g_fixture->created_uid ||
        psprecomp::runtime_thread_uid() != g_fixture->created_uid ||
        g_fixture->kernel->current_thread_id() != g_fixture->created_uid ||
        g_fixture->worker_gp != g_fixture->parent_gp || g_fixture->worker_level != 8u ||
        g_fixture->worker_attr != kWorkerAttr || !g_fixture->worker_stack_owned)
        throw std::runtime_error("worker UID, inherited GP, or caller level mismatch");
#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
    if (g_fixture->inputs.size() != 3u)
        throw std::runtime_error("expected exactly three original branch fixtures");
    for (const FixtureInput &input : g_fixture->inputs) {
        const auto before_table = g_fixture->bridge_state->slots;
        const unsigned level = g_fixture->kernel->current_user_level();
        const auto invoked = invoke_import(runtime, ctx, "sceVshBridge",
            native_vsh_bridge_registration::kExportNid,
            std::array<std::uint32_t, 4>{input.args[0], input.args[1], input.args[2], input.args[3]},
            kImportContinuation);
        const auto &state = *g_fixture->bridge_state;
        const auto &observations = *g_fixture->bridge_calls;
        if (observations.size() != g_fixture->calls.size() + 1u ||
            psprecomp::runtime_thread_uid() != g_fixture->created_uid)
            throw std::runtime_error("bridge import changed caller thread or omitted its state witness");
        const auto &profile_call = observations.back();
        AbiCall call{};
        call.input = input;
        call.result = invoked.value;
        call.caller_uid = static_cast<std::uint32_t>(g_fixture->worker_get_thread_id);
        call.user_level = level;
        call.continuation = ctx.pc;
        call.context_preserved = invoked.context_ok;
        call.callee_saved_preserved = invoked.callee_saved_ok;
        call.table_before = before_table;
        call.table_after = state.slots;
        call.before = invoked.before;
        call.after = invoked.after;
        if (profile_call.slot != input.args[0] ||
            profile_call.callback_id != input.args[1] || profile_call.user_level != level ||
            profile_call.result != invoked.value || profile_call.before != before_table ||
            profile_call.after != state.slots)
            throw std::runtime_error("bridge handler observation disagrees with actual import context");
        if (!call.context_preserved || !call.callee_saved_preserved ||
            ctx.pc != kImportContinuation || ctx.gpr[4] != input.args[0] || ctx.gpr[5] != input.args[1] ||
            ctx.gpr[6] != input.args[2] || ctx.gpr[7] != input.args[3])
            throw std::runtime_error("bridge import changed ABI state or arguments");
        g_fixture->calls.push_back(call);
    }
#elif defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
    if (g_fixture->inputs.size() != 1u || g_fixture->inputs.front().argument_count != 5u)
        throw std::runtime_error("expected exactly one five-argument original Power fixture");
    for (const FixtureInput &input : g_fixture->inputs) {
        const std::uint64_t stack_arg_address = std::uint64_t(ctx.gpr[29]) + 0x10u;
        if (stack_arg_address > 0xFFFFFFFCu)
            throw std::runtime_error("fifth argument address overflows the guest address space");
        const auto first_stack_arg_byte = static_cast<std::uint32_t>(stack_arg_address);
        const auto last_stack_arg_byte = first_stack_arg_byte + 3u;
        if (!g_fixture->kernel->current_thread_stack_contains(first_stack_arg_byte) ||
            !g_fixture->kernel->current_thread_stack_contains(last_stack_arg_byte) ||
            !runtime.memory().contains(first_stack_arg_byte, 4u))
            throw std::runtime_error("fifth argument is outside the owned worker stack");
        runtime.memory().store32(first_stack_arg_byte, input.args[4]);
        const auto stack_arg5_before = runtime.memory().load32(first_stack_arg_byte);
        const bool wakeup_valid_before = g_fixture->power_state->value_valid;
        const std::uint32_t wakeup_value_before = g_fixture->power_state->wakeup_value;
        const unsigned level = g_fixture->kernel->current_user_level();
        const auto invoked = invoke_import(runtime, ctx, "sceVshBridge",
            native_vsh_power_wakeup::kExportNid,
            std::array<std::uint32_t, 4>{input.args[0], input.args[1], input.args[2], input.args[3]},
            kImportContinuation);
        const auto stack_arg5_after = runtime.memory().load32(first_stack_arg_byte);
        const bool wakeup_valid_after = g_fixture->power_state->value_valid;
        const std::uint32_t wakeup_value_after = g_fixture->power_state->wakeup_value;
        const auto &observations = *g_fixture->power_calls;
        if (observations.size() != g_fixture->power_abi_calls.size() + 1u ||
            psprecomp::runtime_thread_uid() != g_fixture->created_uid)
            throw std::runtime_error("Power import changed caller thread or omitted its state witness");
        const auto &profile_call = observations.back();
        PowerAbiCall call{};
        call.input = input;
        call.result = invoked.value;
        call.caller_uid = static_cast<std::uint32_t>(g_fixture->worker_get_thread_id);
        call.user_level = level;
        call.continuation = ctx.pc;
        call.stack_arg5_before = stack_arg5_before;
        call.stack_arg5_after = stack_arg5_after;
        call.context_preserved = invoked.context_ok;
        call.callee_saved_preserved = invoked.callee_saved_ok;
        call.before = invoked.before;
        call.after = invoked.after;
        for (unsigned index = 0; index < profile_call.args.size(); ++index)
            if (profile_call.args[index] != input.args[index])
                throw std::runtime_error("Power handler observation disagrees with input registers");
        if (profile_call.user_level != level || profile_call.result != invoked.value ||
            profile_call.before_valid != wakeup_valid_before ||
            (profile_call.before_valid && profile_call.before_value != wakeup_value_before) ||
            profile_call.after_valid != wakeup_valid_after ||
            (profile_call.after_valid && profile_call.after_value != wakeup_value_after))
            throw std::runtime_error("Power handler observation disagrees with actual import context");
        if (!call.context_preserved || !call.callee_saved_preserved ||
            ctx.pc != kImportContinuation || ctx.gpr[4] != input.args[0] ||
            ctx.gpr[5] != input.args[1] || ctx.gpr[6] != input.args[2] ||
            ctx.gpr[7] != input.args[3] || stack_arg5_before != input.args[4] ||
            stack_arg5_after != input.args[4])
            throw std::runtime_error("Power import changed ABI state, argument memory, or continuation");
        g_fixture->power_abi_calls.push_back(call);
    }
#endif

    ctx.pc = kCallPc;
    ctx.gpr[31] = kImportContinuation;
    ctx.gpr[4] = 0u;
    runtime.invoke_import("ThreadManForUser", kExitDeleteThreadNid, ctx);
    g_fixture->worker_exit_resumed_parent =
        psprecomp::runtime_thread_uid() == g_fixture->parent_uid;
    if (!g_fixture->worker_exit_resumed_parent)
        throw std::runtime_error("ExitDeleteThread did not resume the parent continuation");
    // ExitDeleteThread switched to the saved parent Context. Do not touch ctx.
}

void parent_resume(psprecomp::Runtime &runtime, Context &ctx) {
    if (g_fixture == nullptr || !g_fixture->worker_exit_resumed_parent ||
        psprecomp::runtime_thread_uid() != g_fixture->parent_uid)
        throw std::runtime_error("parent continuation reached without child retirement");
    g_fixture->parent_gp_restored = ctx.gpr[28] == g_fixture->parent_gp;
    g_fixture->parent_sp_restored = ctx.gpr[29] == g_fixture->parent_sp;
    g_fixture->parent_stack_owned = g_fixture->kernel->current_thread_stack_contains(ctx.gpr[29]);
    get_thread_id(runtime, ctx, g_fixture->parent_resume_get_thread_id);
    if (g_fixture->parent_resume_get_thread_id != g_fixture->parent_uid ||
        g_fixture->kernel->current_thread_id() != g_fixture->parent_uid ||
        !g_fixture->parent_gp_restored || !g_fixture->parent_sp_restored ||
        !g_fixture->parent_stack_owned)
        throw std::runtime_error("parent continuation did not restore its original ABI context");
    g_fixture->complete = true;
    ctx.gpr[2] = 0u;
    ctx.pc = pspweb::kThreadReturnAddress;
}

std::vector<FixtureInput> read_fixture(const std::string &path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open reference-derived fixture input");
    std::vector<FixtureInput> result;
    std::string name;
    std::uint32_t a0{}, a1{}, a2{}, a3{}, a4{};
#if defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
    while (in >> name >> std::hex >> a0 >> a1 >> a2 >> a3 >> a4) {
        result.push_back(FixtureInput{name, {a0, a1, a2, a3, a4}, 5u});
    }
    if (!in.eof() || result.size() != 1u)
        throw std::runtime_error("malformed or incomplete original Power wakeup fixture");
#else
    while (in >> name >> std::hex >> a0 >> a1 >> a2 >> a3) {
        result.push_back(FixtureInput{name, {a0, a1, a2, a3, 0u}, 4u});
    }
    if (!in.eof() || result.size() != 3u)
        throw std::runtime_error("malformed or incomplete original branch fixture");
#endif
    return result;
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) return 64;
    FixtureState fixture;
    try {
        fixture.inputs = read_fixture(argv[1]);
        g_fixture = &fixture;
        psprecomp::Runtime runtime;
        pspweb::Kernel kernel(runtime);
        fixture.kernel = &kernel;
        kernel.install({});
#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
        install_vsh_profile(runtime, kernel, fixture.bridge_state, fixture.bridge_calls);
#elif defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
        install_vsh_profile(runtime, kernel, fixture.power_state, fixture.power_calls);
#else
        install_vsh_profile(runtime, kernel);
#endif
        runtime.register_function(kParentEntry, parent_start, "vsh-bridge-fixture-parent");
        runtime.register_function(kWorkerEntry, worker_entry, "vsh-bridge-fixture-worker");
        runtime.register_function(kParentContinuation, parent_resume, "vsh-bridge-fixture-parent-resume");
        kernel.boot(kParentEntry, kParentGp, "vsh-bridge-registration-fixture");
        (void)kernel.frame(1000.0);
#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
        if (!fixture.complete || fixture.calls.size() != 3u ||
            fixture.bridge_calls->size() != 3u)
            throw std::runtime_error("native scheduler did not complete the three-call fixture");
#elif defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
        if (!fixture.complete || fixture.power_abi_calls.size() != 1u ||
            fixture.power_calls->size() != 1u)
            throw std::runtime_error("native scheduler did not complete the Power wakeup fixture");
#else
        if (!fixture.complete)
            throw std::runtime_error("native scheduler did not complete the fixture");
#endif
        write_report(argv[2], fixture);
        return 0;
    } catch (const std::exception &error) {
        std::ofstream failure(argv[2], std::ios::binary | std::ios::trunc);
#if defined(PSPRECOMP_VSH_POWER_WAKEUP_PROFILE)
        if (failure) failure << "{\"schema\":\"psprecomp.vshbridge.power-wakeup.native.v1\","
                             << "\"status\":\"failed\",\"error\":\"fixture execution rejected\"}\n";
#else
        if (failure) failure << "{\"schema\":\"psprecomp.vshbridge.registration.native.v1\","
                             << "\"status\":\"failed\",\"error\":\"fixture execution rejected\"}\n";
#endif
        (void)error;
        return 2;
    }
}
