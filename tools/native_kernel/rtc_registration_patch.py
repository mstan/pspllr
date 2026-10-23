#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Derive the bounded, same-owner RTC callback registration candidate."""
from __future__ import annotations

HISTORICAL_PRIVATE_CANDIDATE_SOURCE_PINS = {
    "host/kernel.hpp": "9cc3757e85ef0ce8d7b6d09038985fc3dd2742fd5f29cb10cc045c75e73d4e28",
    "host/kernel.cpp": "22d5f352a832df4fc6e1a72f0a3a5020cca522395550f3a0301e0aea704dd981",
    "host/devices.cpp": "8fe9d446d9988fa8b814d5eeb6f9588e6d9ee604018ee5077f7dcbf29da74422",
    "source-change.json": "f081fecbc15acfc399a900093d079edb7bc9e5a571a39159b565349b6af37dc7",
}


def _replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError("RTC callback family source anchor changed")
    return text.replace(old, new)


def derive_header(text: str) -> str:
    callback_record = '''struct KernelCallbackRecord {
    std::int32_t uid{};
    std::string name;
    std::uint32_t entry{};
    std::uint32_t common_arg{};
    std::uint32_t creator_gp{};
    std::int32_t owner_thread_uid{};
    bool pending{};
    std::uint32_t notify_count{};
    std::uint32_t notify_arg{};
};

'''
    text = _replace_once(text,
        'struct SubInterrupt {\n'
        '    std::uint32_t handler{};\n'
        '    std::uint32_t arg{};\n'
        '    std::uint32_t gp{};\n'
        '    bool enabled{};\n'
        '    std::int32_t running{}; // uid of the handler thread while it runs\n'
        '};\n\n',
        'struct SubInterrupt {\n'
        '    std::uint32_t handler{};\n'
        '    std::uint32_t arg{};\n'
        '    std::uint32_t gp{};\n'
        '    bool enabled{};\n'
        '    std::int32_t running{}; // uid of the handler thread while it runs\n'
        '};\n\n' + callback_record)

    observer = '''    // Read-only witnesses for the selected RTC registration comparison.
    [[nodiscard]] bool callback_snapshot(std::int32_t uid, KernelCallbackRecord &out) const {
        const auto found = kernel_callbacks_.find(uid);
        if (found == kernel_callbacks_.end()) return false;
        out = found->second;
        return true;
    }
    [[nodiscard]] std::uint32_t rtc_callback_registration() const noexcept {
        return rtc_registered_callback_uid_;
    }
'''
    text = _replace_once(text,
        '    [[nodiscard]] bool current_thread_stack_contains(std::uint32_t pointer) const noexcept {\n'
        '        const auto found = threads_.find(current_uid_);\n'
        '        return found != threads_.end() && pointer <= found->second.stack_top &&\n'
        '               pointer >= found->second.stack_top - found->second.stack_size;\n'
        '    }\n',
        '    [[nodiscard]] bool current_thread_stack_contains(std::uint32_t pointer) const noexcept {\n'
        '        const auto found = threads_.find(current_uid_);\n'
        '        return found != threads_.end() && pointer <= found->second.stack_top &&\n'
        '               pointer >= found->second.stack_top - found->second.stack_size;\n'
        '    }\n' + observer)

    text = _replace_once(text,
        '    void sceKernelCreateCallback(Ctx &ctx);\n'
        '    void sceKernelCheckCallback(Ctx &ctx);\n',
        '    void sceKernelCreateCallback(Ctx &ctx);\n'
        '    void sceKernelDeleteCallback(Ctx &ctx);\n'
        '    void sceKernelNotifyCallback(Ctx &ctx);\n'
        '    void sceKernelCheckCallback(Ctx &ctx);\n'
        '    bool record_callback_notification(KernelCallbackRecord &record, std::uint32_t argument);\n')
    text = _replace_once(text,
        '    void sceKernelLibcClock(Ctx &ctx);\n',
        '    void sceKernelLibcClock(Ctx &ctx);\n'
        '    void sceRtcRegisterCallback(Ctx &ctx);\n'
        '    void sceRtcUnregisterCallback(Ctx &ctx);\n')
    text = _replace_once(text,
        '    std::map<std::int32_t, GeCallback> ge_callbacks_;\n',
        '    std::map<std::int32_t, GeCallback> ge_callbacks_;\n'
        '    std::map<std::int32_t, KernelCallbackRecord> kernel_callbacks_;\n'
        '    std::uint32_t rtc_registered_callback_uid_{0xFFFFFFFFu};\n')
    return text


def derive_kernel_source(text: str) -> str:
    text = _replace_once(text,
        '    hle(tm, 0xE81CAF8Fu, "sceKernelCreateCallback", &Kernel::sceKernelCreateCallback);\n'
        '    hle(tm, 0x349D6D6Cu, "sceKernelCheckCallback", &Kernel::sceKernelCheckCallback);',
        '    hle(tm, 0xE81CAF8Fu, "sceKernelCreateCallback", &Kernel::sceKernelCreateCallback);\n'
        '    hle(tm, 0xEDBA5844u, "sceKernelDeleteCallback", &Kernel::sceKernelDeleteCallback);\n'
        '    hle(tm, 0xC11BA8C4u, "sceKernelNotifyCallback", &Kernel::sceKernelNotifyCallback);\n'
        '    hle(tm, 0x349D6D6Cu, "sceKernelCheckCallback", &Kernel::sceKernelCheckCallback);')
    old = ('void Kernel::sceKernelCreateCallback(Ctx &ctx) { finish(ctx, static_cast<std::uint32_t>(new_uid())); }\n'
           'void Kernel::sceKernelCheckCallback(Ctx &ctx) { finish(ctx, 0u); }')
    implementation = '''void Kernel::sceKernelCreateCallback(Ctx &ctx) {
    Thread *owner = current();
    const std::uint32_t entry = ctx.gpr[5];
    if (owner == nullptr || owner->uid != current_uid_) {
        rt_.stop("callback_create_without_owner");
        return;
    }
    if (entry < kUserPartitionStart || entry >= kUserPartitionEnd || (entry & 3u) != 0u) {
        rt_.stop("callback_create_unqualified_entry");
        return;
    }
    KernelCallbackRecord record;
    record.uid = new_uid();
    record.name = read_string(ctx.gpr[4], 32u);
    record.entry = entry;
    record.common_arg = ctx.gpr[6];
    record.creator_gp = ctx.gpr[28];
    record.owner_thread_uid = owner->uid;
    const std::int32_t uid = record.uid;
    kernel_callbacks_.emplace(uid, std::move(record));
    finish(ctx, static_cast<std::uint32_t>(uid));
}

void Kernel::sceKernelDeleteCallback(Ctx &ctx) {
    (void)ctx;
    rt_.stop("callback_delete_unqualified");
}

void Kernel::sceKernelNotifyCallback(Ctx &ctx) {
    (void)ctx;
    rt_.stop("callback_notify_unqualified");
}

bool Kernel::record_callback_notification(KernelCallbackRecord &record, std::uint32_t argument) {
    if (record.notify_count == std::numeric_limits<std::uint32_t>::max()) {
        rt_.stop("callback_notify_count_overflow_unqualified");
        return false;
    }
    record.pending = true;
    ++record.notify_count;
    record.notify_arg = argument;
    return true;
}

void Kernel::sceKernelCheckCallback(Ctx &ctx) {
    (void)ctx;
    rt_.stop("callback_delivery_unqualified");
}'''
    return _replace_once(text, old, implementation)


def derive_devices_source(text: str) -> str:
    text = _replace_once(text, '#include <ctime>\n', '#include <ctime>\n#include <limits>\n')
    text = _replace_once(text,
        '    hle("sceRtc", 0xC41C2853u, "sceRtcGetTickResolution", &Kernel::sceRtcGetTickResolution);\n',
        '    hle("sceRtc", 0xC41C2853u, "sceRtcGetTickResolution", &Kernel::sceRtcGetTickResolution);\n'
        '    hle("sceRtc", 0xFB3B18CDu, "sceRtcRegisterCallback", &Kernel::sceRtcRegisterCallback);\n'
        '    hle("sceRtc", 0x6A676D2Du, "sceRtcUnregisterCallback", &Kernel::sceRtcUnregisterCallback);\n')
    text = _replace_once(text,
        '    hle(tm, 0xEDBA5844u, "sceKernelDeleteCallback", &Kernel::return_zero);\n',
        '')
    implementation = '''
void Kernel::sceRtcRegisterCallback(Ctx &ctx) {
    constexpr std::uint32_t kUnknownCallback = 0x80000100u;
    if (current() == nullptr || current_uid_ <= 0) {
        rt_.stop("rtc_register_without_current_owner");
        return;
    }
    if (rtc_registered_callback_uid_ != 0xFFFFFFFFu) {
        rt_.stop("rtc_duplicate_registration_unqualified");
        return;
    }
    const std::int32_t uid = static_cast<std::int32_t>(ctx.gpr[4]);
    const auto found = kernel_callbacks_.find(uid);
    if (found == kernel_callbacks_.end()) {
        finish(ctx, kUnknownCallback);
        return;
    }
    auto &record = found->second;
    if (record.owner_thread_uid != current_uid_) {
        rt_.stop("rtc_register_cross_owner_unqualified");
        return;
    }
    if (record.notify_count == std::numeric_limits<std::uint32_t>::max()) {
        rt_.stop("rtc_callback_notify_count_overflow_unqualified");
        return;
    }
    rtc_registered_callback_uid_ = static_cast<std::uint32_t>(uid);
#ifdef PSP_RTC_INJECT_MISSING_NOTIFY
    // Negative-only object: retain the registration write and omit its notification.
#else
    if (!record_callback_notification(record, 0u)) {
        rtc_registered_callback_uid_ = 0xFFFFFFFFu;
        return;
    }
#endif
#ifdef PSP_RTC_INJECT_WRONG_RESULT
    finish(ctx, 0xDEAD0001u);
#else
    finish(ctx, 0u);
#endif
}

void Kernel::sceRtcUnregisterCallback(Ctx &ctx) {
    constexpr std::uint32_t kInvalidCallback = 0x80000025u;
    if (current() == nullptr || current_uid_ <= 0) {
        rt_.stop("rtc_unregister_without_current_owner");
        return;
    }
    const std::uint32_t uid = ctx.gpr[4];
    if (rtc_registered_callback_uid_ == 0xFFFFFFFFu ||
        rtc_registered_callback_uid_ != uid) {
        finish(ctx, kInvalidCallback);
        return;
    }
    rtc_registered_callback_uid_ = 0xFFFFFFFFu;
#ifdef PSP_RTC_INJECT_CLEAR_PENDING
    const auto found = kernel_callbacks_.find(static_cast<std::int32_t>(uid));
    if (found != kernel_callbacks_.end()) found->second.pending = false;
#endif
    finish(ctx, 0u);
}
'''
    return _replace_once(text,
        'void Kernel::sceKernelLibcClock(Ctx &ctx) { finish(ctx, static_cast<std::uint32_t>(now_us())); }\n',
        'void Kernel::sceKernelLibcClock(Ctx &ctx) { finish(ctx, static_cast<std::uint32_t>(now_us())); }\n'
        + implementation)
