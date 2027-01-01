// SPDX-License-Identifier: MIT
#include <SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"

// SDL's Switch driver already samples the handheld screen. Finger positions
// are normalized, so map them to the UI's logical size even on scaled panels.
bool PspllrSwitchUIEvent(const SDL_Event *event) {
    static bool held = false;
    static SDL_FingerID finger;
    auto &io = ImGui::GetIO();
    switch (event->type) {
    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
    case SDL_FINGERUP: {
        const auto &t = event->tfinger;
        if (t.touchId == SDL_MOUSE_TOUCHID) return false;
        if (event->type == SDL_FINGERDOWN) {
            if (held || io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return false;
            held = true;
            finger = t.fingerId;
            io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
            ImGui::GetStyle().TouchExtraPadding = ImVec2(5, 5);
        }
        if (!held || t.fingerId != finger) return false;
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(t.x * io.DisplaySize.x, t.y * io.DisplaySize.y);
        if (event->type != SDL_FINGERMOTION) {
            held = event->type == SDL_FINGERDOWN;
            io.AddMouseButtonEvent(0, held);
        }
        return true;
    }
    // Ignore SDL's additional mouse translation so one tap toggles once.
    case SDL_MOUSEMOTION:
        if (event->motion.which == SDL_TOUCH_MOUSEID) return true;
        break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        if (event->button.which == SDL_TOUCH_MOUSEID) return true;
        break;
    case SDL_WINDOWEVENT:
        if (event->window.event == SDL_WINDOWEVENT_FOCUS_LOST && held) {
            held = false;
            io.AddMouseButtonEvent(0, false);
        }
        break;
    }
    return ImGui_ImplSDL2_ProcessEvent(event);
}
