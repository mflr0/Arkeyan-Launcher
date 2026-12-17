#include "launcher/ui/pad_input.h"
#include "imgui.h"
#include <algorithm>
#include <cstdlib>

namespace ui
{
    namespace
    {
        constexpr int Press = 32767 / 2, Release = 32767 / 3; // the stick as a d-pad
        constexpr int DeadZone = 8000; // the right stick's rest, as SDL_gamepad.h suggests

        struct ButtonKey
        {
            SDL_GamepadButton button;
            ImGuiKey key;
        };
        constexpr ButtonKey Buttons[] = {
            { SDL_GAMEPAD_BUTTON_START, ImGuiKey_GamepadStart },
            { SDL_GAMEPAD_BUTTON_BACK, ImGuiKey_GamepadBack },
            { SDL_GAMEPAD_BUTTON_WEST, ImGuiKey_GamepadFaceLeft },
            { SDL_GAMEPAD_BUTTON_EAST, ImGuiKey_GamepadFaceRight },
            { SDL_GAMEPAD_BUTTON_NORTH, ImGuiKey_GamepadFaceUp },
            { SDL_GAMEPAD_BUTTON_SOUTH, ImGuiKey_GamepadFaceDown },
            { SDL_GAMEPAD_BUTTON_DPAD_LEFT, ImGuiKey_GamepadDpadLeft },
            { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, ImGuiKey_GamepadDpadRight },
            { SDL_GAMEPAD_BUTTON_DPAD_UP, ImGuiKey_GamepadDpadUp },
            { SDL_GAMEPAD_BUTTON_DPAD_DOWN, ImGuiKey_GamepadDpadDown },
            { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, ImGuiKey_GamepadL1 },
            { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, ImGuiKey_GamepadR1 },
            { SDL_GAMEPAD_BUTTON_LEFT_STICK, ImGuiKey_GamepadL3 },
            { SDL_GAMEPAD_BUTTON_RIGHT_STICK, ImGuiKey_GamepadR3 },
        };

        // 0..1 from `rest` to the axis' end (`sign` the way), as ImGui's analog keys read.
        float Analog(int value, int rest, int sign)
        {
            const float v = float(value * sign - rest) / float(32767 - rest);
            return std::clamp(v, 0.0f, 1.0f);
        }

        // How far the stick is pushed toward the d-pad `button`.
        int Along(SDL_GamepadButton button, int x, int y)
        {
            switch (button)
            {
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return -x;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return x;
            case SDL_GAMEPAD_BUTTON_DPAD_UP: return -y;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return y;
            default: return 0;
            }
        }

        void AnalogKey(ImGuiIO& io, ImGuiKey key, float value) { io.AddKeyAnalogEvent(key, value > 0.1f, value); }
    }

    PadState ReadPads(std::span<SDL_Gamepad* const> pads)
    {
        PadState state;
        for (SDL_Gamepad* pad : pads)
        {
            for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; button++)
                state.buttons[button] |= SDL_GetGamepadButton(pad, SDL_GamepadButton(button));
            for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; axis++)
            {
                const int16_t value = SDL_GetGamepadAxis(pad, SDL_GamepadAxis(axis));
                if (std::abs(int(value)) > std::abs(int(state.axes[axis])))
                    state.axes[axis] = value;
            }
        }
        return state;
    }

    SDL_GamepadButton StickDpad::Update(int x, int y)
    {
        if (held != SDL_GAMEPAD_BUTTON_INVALID && Along(held, x, y) >= Release)
            return held;
        held = SDL_GAMEPAD_BUTTON_INVALID;
        if (std::max(std::abs(x), std::abs(y)) >= Press)
            held = std::abs(x) > std::abs(y) ? (x < 0 ? SDL_GAMEPAD_BUTTON_DPAD_LEFT : SDL_GAMEPAD_BUTTON_DPAD_RIGHT)
                                             : (y < 0 ? SDL_GAMEPAD_BUTTON_DPAD_UP : SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        return held;
    }

    void FeedPadKeys(ImGuiIO& io, const PadState& state, StickDpad& stick)
    {
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        const SDL_GamepadButton stickButton =
            stick.Update(state.axes[SDL_GAMEPAD_AXIS_LEFTX], state.axes[SDL_GAMEPAD_AXIS_LEFTY]);
        for (const ButtonKey& entry : Buttons)
            io.AddKeyEvent(entry.key, state.buttons[entry.button] || entry.button == stickButton);
        AnalogKey(io, ImGuiKey_GamepadL2, Analog(state.axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER], 0, 1));
        AnalogKey(io, ImGuiKey_GamepadR2, Analog(state.axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER], 0, 1));
        for (ImGuiKey key : { ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, ImGuiKey_GamepadLStickUp,
                 ImGuiKey_GamepadLStickDown })
            io.AddKeyAnalogEvent(key, false, 0);
        const int rx = state.axes[SDL_GAMEPAD_AXIS_RIGHTX], ry = state.axes[SDL_GAMEPAD_AXIS_RIGHTY];
        AnalogKey(io, ImGuiKey_GamepadRStickLeft, Analog(rx, DeadZone, -1));
        AnalogKey(io, ImGuiKey_GamepadRStickRight, Analog(rx, DeadZone, 1));
        AnalogKey(io, ImGuiKey_GamepadRStickUp, Analog(ry, DeadZone, -1));
        AnalogKey(io, ImGuiKey_GamepadRStickDown, Analog(ry, DeadZone, 1));
    }
}
