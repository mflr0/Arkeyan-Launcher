#pragma once

// The pads' buttons and sticks given to Dear ImGui by the launcher itself (its SDL backend reads only the first pad and moves
// the focus with the d-pad only): every connected pad, and the left stick moves the focus like the d-pad.
#include <SDL3/SDL_gamepad.h>
#include <cstdint>
#include <span>

struct ImGuiIO;

namespace ui
{
    // One frame of every pad, merged: a button held on any pad, each axis at its farthest from rest.
    struct PadState
    {
        bool buttons[SDL_GAMEPAD_BUTTON_COUNT] = {};
        int16_t axes[SDL_GAMEPAD_AXIS_COUNT] = {};
    };
    PadState ReadPads(std::span<SDL_Gamepad* const> pads);

    // The left stick as a d-pad: one direction at a time (the stronger axis), taken past half way and kept until the stick
    // comes back under a third, so a stick near the threshold or swept along a diagonal never presses twice.
    struct StickDpad
    {
        SDL_GamepadButton held = SDL_GAMEPAD_BUTTON_INVALID; // the d-pad button the stick holds
        SDL_GamepadButton Update(int x, int y);
    };

    // Sends `state` as ImGui's gamepad keys (and tells ImGui a pad is there), the left stick as the d-pad (the stick's own keys stay up: they would scroll
    // the window as well).
    void FeedPadKeys(ImGuiIO& io, const PadState& state, StickDpad& stick);
}
