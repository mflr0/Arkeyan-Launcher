// The graphics card warning: before an install on Windows, when neither Direct3D 12 nor Vulkan runs here (gpu_check.h). Never
// a block: a game installed here can be exported to another device.
#include "launcher/env.h"
#include "launcher/shortcut.h"
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/launcher_ui.h"
#include "shared/collection/datadir.h"
#include <utility>

namespace launcher_ui
{
    void App::StartGpuCheck()
    {
        // The phone games draw with OpenGL.
        if (m_gpuResult || m_gpuCheck.valid() || m_s->game.platform == GamePlatform::Android)
            return;
        // Tests: ARKEYAN_LAUNCHER_TEST_GPU=<card> shows the warning for that card on any system; ArkeyanLauncherTest sets
        // ARKEYAN_LAUNCHER_NO_GPU_CHECK: it is not the launcher.
        if (const char* card = LauncherEnv("ARKEYAN_LAUNCHER_TEST_GPU"))
            m_gpuResult = { false, { card } };
#if defined(_WIN32)
        else if (LauncherEnv("ARKEYAN_LAUNCHER_NO_GPU_CHECK") == nullptr)
            m_gpuCheck = std::async(std::launch::async, gpucheck::Run, datadir::Text(SelfExecutable()));
#endif
        else
            m_gpuResult = gpucheck::Result{};
    }

    bool App::GpuWarningFirst(std::function<void()> then)
    {
        if (m_gpuWarningOpen)
            return true; // already asking: the first request waits for the answer
        if (m_gpuAccepted || m_s->game.platform == GamePlatform::Android)
            return false;
        StartGpuCheck();
        if (m_gpuCheck.valid())
            m_gpuResult = m_gpuCheck.get(); // most often ready: it began when the page showed INSTALL
        if (m_gpuResult->runs)
            return false;
        m_gpuWarningOpen = true;
        m_gpuThen = std::move(then);
        return true;
    }

    void App::DrawGpuWarning()
    {
        if (!m_gpuWarningOpen)
            return;
        bool open = true, go = false;
        if (ui::BeginModal("##gpuwarning", Tr("The game can't run on this device"), &open, ui::ModalSize::Medium))
        {
            ui::Text(ui::TextStyle::Body, Tr("It needs a graphics card with DirectX 12 or Vulkan."), ui::color::Ink);
            for (const std::string& card : m_gpuResult->cards)
                ui::Text(ui::TextStyle::Body, Tf("Graphics card: {}", card).c_str(), ui::color::Ink);
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            ui::Text(ui::TextStyle::Body, Tr("If your card supports it, update its driver."), ui::color::InkSoft);
            ui::Text(ui::TextStyle::Body, Tr("You can still install the game and export it to another device."),
                ui::color::InkSoft);
            go = ui::ModalActions(&open, Tr("Install anyway"), Tr("Cancel")) == ui::ModalResult::Confirm;
            ui::EndModal();
        }
        if (open)
            return;
        m_gpuWarningOpen = false;
        const std::function<void()> then = std::exchange(m_gpuThen, nullptr);
        m_gpuAccepted = go; // until the launcher closes; Cancel: shown again at the next install
        if (go && then)
            then();
    }
}
