// A game's HD textures (docs/tools/hd_textures.md): the "Use HD textures" switch in its settings > Video > Textures, the kit's texture
// step run alone when it is flipped on a built game, and the progress and failure it shows. Off by default ([<game>] hd_textures, which
// the game reads too: it alone decides whether the game uses <game folder>/textures-hd, in the games folder when one is set).
#include "launcher/android_app.h"
#include "launcher/env.h"
#include "launcher/ui/launcher_app.h"
#include "shared/collection/datadir.h"
#include <algorithm>
#include <fmt/format.h>
#include <fstream>

namespace launcher_ui
{
    namespace
    {
        // The HD textures of a whole disc, measured with the kit's builder (docs/tools/hd_textures.md).
        uint64_t PackBytes(std::string_view game)
        {
            const double gigabytes = game == "ssa_wiiu"                            ? 5.4
                                     : game == "giants" || game == "trapteam_wiiu" ? 4.8
                                     : game == "swapforce_wiiu"                    ? 2.8
                                     : game == "ssa"                               ? 2.3
                                     : FirstEdition(game) == "swapforce"           ? 2.2
                                     : FirstEdition(game) == "superchargers"
                                         ? 2.6
                                         : 3.0; // Imaginators 3.0; Trap Team the same until measured
            return uint64_t(gigabytes * double(1ull << 30));
        }
    }

    // Every game: the builder reads the Alchemy games' textures from the disc's archives, and Spyro's Adventure's and Giants' (Lux)
    // from their level and UI files. Not on a GPU without BC textures: the games ignore them there.
    bool App::HdTexturesOffered() const
    {
        // The builder makes none for a 3DS game.
        if (!androidapp::GpuReadsBcTextures() || m_s->game.platform == GamePlatform::N3DS)
            return false;
        const std::string_view id = FirstEdition(m_s->game);
        return id == "ssa" || id == "giants" || id == "swapforce" || id == "trapteam" || id == "superchargers" ||
               id == "imaginators";
    }

    bool App::HdTexturesWanted(const GameSlot& slot) const
    {
        return (slot.game.platform == GamePlatform::Xbox360 || slot.game.platform == GamePlatform::WiiU) &&
               ParseBool(SettingGet(m_config, slot.game.id, "hd_textures", "0"));
    }

    std::filesystem::path App::HdTexturesFolder() const
    {
        return BuildKnowsGamesFolder(m_config, m_s->check.xexSha256)
                   ? GameInstallFolder(m_s->check.xexSha256) / "textures-hd"
                   : GameFileOf(m_s->game.id, "textures-hd");
    }

    bool App::AnyHdTextures() const
    {
        return std::any_of(
            m_slots.begin(), m_slots.end(), [](const auto& slot) { return slot->hdJob.Running() || slot->hdWaiting; });
    }

    // The switch's row, in the Video tab's list.
    void App::DrawHdTextures()
    {
        if (!HdTexturesOffered())
            return;
        const bool built = !m_s->installed.runtime.empty();
        const std::string size = ui::FormatSize(PackBytes(m_s->game.id));
        std::string hint =
            m_s->game.platform == GamePlatform::WiiU
                ? Tf("Doubles the game's textures from its folder. About {} of disk, a few minutes.", size)
                : Tf("Doubles the game's textures from your disc. About {} of disk, a few minutes.", size);
        bool disabled = false;
        if (m_s->kit && !m_s->kit->hdTextures)
        {
            hint = Tr("Needs newer game tools: reinstall the game to get them.");
            disabled = true;
        }
        else if (m_s->hdJob.Running() || m_s->hdWaiting || Installing())
            disabled = true;
        else if (built && (GameIsRunning(FoldersOf(m_s->game.id)) || m_session.Running() == m_s->game.id))
        {
            hint = Tr("Quit the game first.");
            disabled = true;
        }
        else if (built && m_s->disc != DiscState::Ready)
        {
            hint = SourceText(m_s->game, N_("Choose the disc image first."), N_("Choose the game's file first."));
            disabled = true;
        }
        else if (!built)
            hint += "\n" + std::string(Tr("They are made when the game is installed."));
        ui::SettingRow(Tr("Use HD textures"), hint.c_str());
        bool value = HdTexturesWanted(*m_s);
        if (ui::Toggle("##hdtextures", &value, disabled))
            SetHdTextures(value);
    }

    // Under the list: the work in progress with its Stop, or why the last try did not make it.
    void App::DrawHdStatus()
    {
        if (!HdTexturesOffered())
            return;
        auto note = [](const std::string& text, unsigned color = ui::color::Dim) {
            ui::Text(ui::TextStyle::Caption, text.c_str(), color, ImGui::GetContentRegionAvail().x);
        };
        if (m_s->hdJob.Running())
        {
            const InstallProgress progress = m_s->hdJob.Snapshot();
            note(m_s->hdOn ? Tr("Making the HD textures. You can keep using the launcher; the game waits.")
                           : Tr("Removing the HD textures."));
            if (progress.total > 0)
                ui::ProgressBar(
                    float(double(std::min(progress.done, progress.total)) / double(progress.total)), -1, true);
            else
                ui::IndeterminateBar();
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            const ui::ButtonOptions stop{ .icon = ui::Icon::Stop };
            ui::AlignRight(ui::ButtonWidth(Tr("Stop"), stop));
            if (ui::Button(Tr("Stop"), stop))
                m_s->hdJob.Cancel();
            return;
        }
        if (m_s->hdWaiting)
        {
            note(WaitReason(*m_s));
            const ui::ButtonOptions stop{ .icon = ui::Icon::Stop };
            ui::AlignRight(ui::ButtonWidth(Tr("Stop"), stop));
            if (ui::Button(Tr("Stop"), stop))
            {
                m_s->hdWaiting = false;
                Set(m_s->game.id, "hd_textures", "0");
            }
            return;
        }
        if (!m_s->hdMessage.empty())
            note(m_s->hdMessage, ui::color::Danger);
    }

    // The player flipped the switch: the setting is kept; a built game with its disc at hand does the work now.
    void App::SetHdTextures(bool on)
    {
        Set(m_s->game.id, "hd_textures", on ? "1" : "0");
        m_s->hdMessage.clear();
        if (!m_s->installed.runtime.empty() && m_s->disc == DiscState::Ready)
            StartHdTextures(on);
    }

    // Making the pack is a build: while others hold every place it waits. Removing it is quick.
    void App::StartHdTextures(bool on)
    {
        if (KitChangingFirst())
        {
            m_s->hdWaiting = false;
            if (on)
                Set(m_s->game.id, "hd_textures", "0");
            return;
        }
        if (on && !BuildMayStartNow())
        {
            if (!WaitsItsTurn(*m_s))
                m_s->waitSince = SDL_GetTicks();
            m_s->hdWaiting = true;
            return;
        }
        m_s->hdWaiting = false;
        m_s->kit = FindInstallKit(m_config, m_s->game.id);
        if (m_s->hdJob.StartHdTextures(m_s->kit, m_s->discPath, GameDataFolder(m_s->game.id), on,
                !GamesFolder().empty() && !BuildKnowsGamesFolder(m_config, m_s->check.xexSha256), BesideBuild(),
                UpdateFolder()))
        {
            m_s->hdWatch = true;
            m_s->hdOn = on;
            return;
        }
        m_s->hdMessage = m_s->hdJob.Snapshot().error;
        if (on)
            Set(m_s->game.id, "hd_textures", "0");
        Toast(m_s->hdMessage, ui::ToastKind::Error);
    }

    // The work ended (polled for every game): say how, and keep the switch true to what is on disk.
    void App::FinishHdTextures()
    {
        if (m_s->hdWaiting)
        {
            if (Installing())
                m_s->hdWaiting = false; // the game's own build makes the pack at its end
            else if (BuildMayStartNow())
                StartHdTextures(true);
            return;
        }
        if (!m_s->hdWatch || m_s->hdJob.Running())
            return;
        m_s->hdWatch = false;
        const InstallProgress progress = m_s->hdJob.Snapshot();
        using State = InstallProgress::State;
        if (progress.state == State::Done)
        {
            TaskEnded(TaskKind::HdTextures, Tr(m_s->hdOn ? N_("HD textures ready") : N_("HD textures removed")), false);
            return;
        }
        // HD textures left half made would be read by the game: they go, and the switch with them.
        if (m_s->hdOn)
        {
            Set(m_s->game.id, "hd_textures", "0");
            std::error_code error;
            datadir::RemoveTree(HdTexturesFolder(), error);
        }
        if (progress.state == State::Cancelled)
        {
            TaskStopped(Tr("HD textures stopped"));
            return;
        }
        m_s->hdMessage = progress.error.empty() ? std::string(Tr("The HD textures weren't made.")) : progress.error;
        TaskEnded(TaskKind::HdTextures, m_s->hdMessage, true);
    }

    // ARKEYAN_LAUNCHER_TEST_HDTEX=<game> (scratch data, ARKEYAN_LAUNCHER_TEST_DROP the game's disc, ARKEYAN_LAUNCHER_KIT a kit that knows the
    // option; ARKEYAN_LAUNCHER_TEST_HDTEX_CANCEL=1 stops the work half way): the game recorded as built, its Video tab, the switch
    // flipped as a click would, the work in progress, and how it ended, one shot each. Checks go to stderr as "FAIL ...".
    // With ARKEYAN_LAUNCHER_TEST_NO_BC=1, a GPU without BC textures: the tab alone, without the switch.
    void App::TestHdTexturesScript(uint64_t now)
    {
        static int stage = 0;
        const std::string id = LauncherEnv("ARKEYAN_LAUNCHER_TEST_HDTEX");
        const bool cancel = LauncherEnv("ARKEYAN_LAUNCHER_TEST_HDTEX_CANCEL") != nullptr;
        auto shoot = [&](const char* name, uint64_t settle = 600) {
            m_testShot = fmt::format("hdtex-{}-{}", id, name);
            m_testAt = now + settle;
            stage++;
        };
        auto expect = [&](bool ok, const char* what) {
            fprintf(stderr, "%s hdtex: %s\n", ok ? "ok" : "FAIL", what);
            m_testFailures += ok ? 0 : 1;
        };
        const std::filesystem::path game = GameInstallFolder(m_s->check.xexSha256);
        if (LauncherEnv("ARKEYAN_LAUNCHER_TEST_NO_BC") != nullptr) // no disc needed: the tab alone
        {
            if (stage > 0)
            {
                m_running = false;
                return;
            }
            SelectGame(*FindGame(id.c_str()));
            m_page = Page::GameSettings;
            ShowGameTab(GameTab::Picture);
            expect(HdTexturesWanted(*m_s), "no BC textures: the player's choice is on");
            expect(!HdTexturesOffered(), "no BC textures: not offered, so not shown, made at an install or exported");
            shoot("no-bc");
            return;
        }
        switch (stage)
        {
        case 0:
            SelectGame(*FindGame(id.c_str()));
            m_page = Page::Play;
            if (m_s->disc == DiscState::None)
                StartVerify(LauncherEnv("ARKEYAN_LAUNCHER_TEST_DROP"));
            stage++;
            return;
        case 1: // the disc is checked: the game is recorded as built, with a stand-in executable
        {
            if (m_s->disc == DiscState::Verifying)
                return;
            expect(m_s->disc == DiscState::Ready, "the disc is verified");
            std::error_code error;
            std::filesystem::create_directories(game, error);
            const std::filesystem::path runtime = game / "stand-in-game";
            std::ofstream(runtime) << "stand-in\n";
            RecordInstalledGame(m_config, m_s->check.xexSha256, datadir::Text(runtime), "0.9.1", "0.1.0");
            RefreshInstall();
            m_page = Page::GameSettings;
            ShowGameTab(GameTab::Picture);
            expect(!HdTexturesWanted(*m_s), "off by default");
            shoot("1-off");
            return;
        }
        case 2:
            if (m_s->kit &&
                !m_s->kit->hdTextures) // too old a kit: the switch is disabled with its reason, nothing to run
            {
                expect(!m_s->hdJob.Running() && !HdTexturesWanted(*m_s), "a kit too old for it: nothing starts");
                m_running = false;
                return;
            }
            if (cancel) // what a run stopped half way leaves behind (the fake builder writes none)
            {
                std::error_code error;
                std::filesystem::create_directories(game / "textures-hd", error);
                std::ofstream(game / "textures-hd" / "0000000000000000.dds") << "half";
            }
            SetHdTextures(true);
            expect(m_s->hdJob.Running() && HdTexturesWanted(*m_s), "flipped on: the work runs, the setting is kept");
            stage++;
            return;
        case 3: // some progress to show
        {
            const InstallProgress progress = m_s->hdJob.Snapshot();
            if (m_s->hdJob.Running() && progress.total == 0)
                return;
            shoot("2-running");
            return;
        }
        case 4: // stopped on purpose, or left to end by itself
            if (cancel)
                m_s->hdJob.Cancel();
            if (m_s->hdJob.Running())
                return;
            stage++;
            return;
        case 5:
            if (m_s->hdWatch)
                return;
            if (cancel)
            {
                expect(!HdTexturesWanted(*m_s), "stopped: the switch is back to Off");
                expect(!std::filesystem::exists(game / "textures-hd"), "stopped: no half-made folder");
                shoot("3-stopped");
            }
            else if (!m_s->hdMessage.empty())
            {
                expect(!HdTexturesWanted(*m_s), "failed: the switch is back to Off");
                shoot("3-failed");
            }
            else
            {
                expect(HdTexturesWanted(*m_s), "done: the switch stays On");
                shoot("3-done");
            }
            return;
        default: m_running = false; return;
        }
    }
}
