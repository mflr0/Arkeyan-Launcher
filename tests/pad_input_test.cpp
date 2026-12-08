// ArkeyanLauncherTest's checks for the pads' keys (launcher/ui/pad_input.h): the left stick moves the focus like the d-pad.
// Called from launcher_test.cpp's main; returns the number of failures.
#include "launcher/ui/pad_input.h"
#include "imgui.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

#define PAD_EXPECT(condition)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__, __LINE__, #condition);                                  \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    constexpr int Full = 32767;
    constexpr SDL_GamepadButton None = SDL_GAMEPAD_BUTTON_INVALID;

    // One ImGui frame with `state` fed; what DpadDown and the stick's own key did in it.
    struct Frame
    {
        bool downPressed = false, downHeld = false, stickKey = false;
    };
    Frame Step(const ui::PadState& state, ui::StickDpad& stick)
    {
        ImGuiIO& io = ImGui::GetIO();
        ui::FeedPadKeys(io, state, stick);
        ImGui::NewFrame();
        Frame frame;
        frame.downPressed = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false);
        frame.downHeld = ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown);
        frame.stickKey = ImGui::IsKeyDown(ImGuiKey_GamepadLStickDown);
        ImGui::EndFrame();
        return frame;
    }
}

int PadInputChecks()
{
    g_failures = 0;
    // The stick alone: nothing near rest, a direction past half way, kept down to a third, the stronger axis wins.
    {
        ui::StickDpad stick;
        PAD_EXPECT(stick.Update(0, Full * 4 / 10) == None);
        PAD_EXPECT(stick.Update(0, Full * 6 / 10) == SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        PAD_EXPECT(stick.Update(0, Full * 4 / 10) == SDL_GAMEPAD_BUTTON_DPAD_DOWN); // under half, over a third: kept
        PAD_EXPECT(stick.Update(0, Full * 2 / 10) == None);
        PAD_EXPECT(stick.Update(-Full * 6 / 10, 0) == SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        PAD_EXPECT(stick.Update(-Full * 6 / 10, -Full * 8 / 10) == SDL_GAMEPAD_BUTTON_DPAD_LEFT); // a sweep: still left
        PAD_EXPECT(stick.Update(-Full * 2 / 10, -Full * 8 / 10) == SDL_GAMEPAD_BUTTON_DPAD_UP);
        PAD_EXPECT(stick.Update(Full * 7 / 10, -Full * 6 / 10) == SDL_GAMEPAD_BUTTON_DPAD_UP); // still over a third up
        PAD_EXPECT(stick.Update(Full * 7 / 10, -Full * 2 / 10) == SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        PAD_EXPECT(stick.Update(-32768, 0) == SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    }
    // In ImGui: a held stick is one d-pad press held (ImGui's repeat moves on), never pressed again every other frame,
    // and the stick's own key stays up.
    {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(640, 480);
        io.DeltaTime = 1.0f / 60;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        ui::StickDpad stick;
        ui::PadState pushed;
        pushed.axes[SDL_GAMEPAD_AXIS_LEFTY] = Full;
        int presses = 0, held = 0;
        bool stickKey = false;
        for (int i = 0; i < 8; i++)
        {
            const Frame frame = Step(pushed, stick);
            presses += frame.downPressed;
            held += frame.downHeld;
            stickKey |= frame.stickKey;
        }
        PAD_EXPECT(presses == 1);
        PAD_EXPECT(held == 8);
        PAD_EXPECT(!stickKey);
        // The d-pad held with the stick the same way: still one press. Then both let go: up.
        ui::PadState both = pushed;
        both.buttons[SDL_GAMEPAD_BUTTON_DPAD_DOWN] = true;
        PAD_EXPECT(!Step(both, stick).downPressed);
        PAD_EXPECT(!Step(ui::PadState{}, stick).downHeld);
        // The d-pad alone still works.
        ui::PadState dpad;
        dpad.buttons[SDL_GAMEPAD_BUTTON_DPAD_DOWN] = true;
        PAD_EXPECT(Step(dpad, stick).downPressed);
        PAD_EXPECT(Step(dpad, stick).downHeld);
        // Another button and a trigger come through.
        ui::PadState a;
        a.buttons[SDL_GAMEPAD_BUTTON_SOUTH] = true;
        a.axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = Full;
        ui::FeedPadKeys(io, a, stick);
        ImGui::NewFrame();
        PAD_EXPECT(ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false));
        PAD_EXPECT(ImGui::IsKeyDown(ImGuiKey_GamepadR2));
        ImGui::EndFrame();
        ImGui::DestroyContext(context);
        ImGui::SetCurrentContext(previous);
    }
    return g_failures;
}
