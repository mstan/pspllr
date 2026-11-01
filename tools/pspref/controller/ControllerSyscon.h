// SPDX-License-Identifier: GPL-3.0-or-later
// Controller packet packing adapted from Jpcsp MMIOHandlerSyscon.java,
// revision cd20cf312b358b4260f26f6754f9c62926c70ba6, GPL-3.0-or-later.
// The original Ctrl module owns sampling, filtering, rings and read/wait state.
#pragma once

#include <array>
#include <cstdint>

namespace PspllrController {

struct RawInput {
    uint32_t buttons;
    uint8_t lx;
    uint8_t ly;
};

struct ControllerReply {
    std::array<uint8_t, 16> bytes{};
    unsigned length = 0;  // Includes the checksum byte.
};

// Only the three commands reached in the admitted original Ctrl module.
// Polling bits belong to this Syscon transport, never the native Ctrl mode.
inline bool ControllerResponse(uint8_t command, uint8_t txLength,
        uint8_t polling, uint8_t status, const RawInput &input, ControllerReply &out) {
    if ((command != 7 && command != 8 && command != 0x33) ||
            txLength != (command == 0x33 ? 3 : 2))
        return false;
    ControllerReply reply;
    reply.bytes[0] = status;
    reply.bytes[2] = 0x82;
    unsigned at = 3;
    if (command == 7 || command == 8) {
        const uint32_t keys = input.buttons ^ 0x20F7F3F9u;
        reply.bytes[at++] = uint8_t(((keys & 0xF000) >> 8) | ((keys & 0xF0) >> 4));
        reply.bytes[at++] = uint8_t(((keys & 0xF0000) >> 12) | ((keys & 0x300) >> 7) | (keys & 9));
        reply.bytes[at++] = uint8_t((keys & 0x0BF00000) >> 20);
        reply.bytes[at++] = uint8_t((keys & 0x30000000) >> 28);
        if (command == 8) {
            reply.bytes[at++] = (polling & 1) ? input.lx : 128;
            reply.bytes[at++] = (polling & 1) ? input.ly : 128;
        }
    }
    reply.bytes[1] = uint8_t(at);
    uint8_t sum = 0;
    for (unsigned i = 0; i < at; ++i)
        sum = uint8_t(sum + reply.bytes[i]);
    reply.bytes[at] = uint8_t(~sum);
    reply.length = at + 1;
    out = reply;
    return true;
}

}  // namespace PspllrController
