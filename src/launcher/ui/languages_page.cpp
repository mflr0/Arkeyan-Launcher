// The languages a Japanese game gets from the disc of its Wii edition (docs/install.md, "More languages"): the kit's step
// run alone on a game already installed, or at the end of its installation, and the section of the game's settings that
// asks for the disc. [<game>] languages_disc keeps the disc; what was made is in the game's languages/ folder
// (shared/disc/languages.h).
#include "launcher/env.h"
#include "launcher/ui/launcher_app.h"
#include "shared/collection/datadir.h"
#include <algorithm>
#include <fstream>

namespace launcher_ui
{
    namespace
    {
        // The game was built by a kit whose game reads languages/ ([install.<sha256>] languages=1).
        bool BuildReadsLanguages(const LauncherConfig& config, const std::string& xexSha256)
        {
            return SettingGet(config, "install." + xexSha256, "languages") == "1";
        }
    }

    bool App::LanguagesAdded() const
    {
        return JapaneseOnly(m_s->game) && StoredDiscLanguages(m_config, m_s->game.id).text.size() > 1;
    }

    // The disc to pass to the installation: chosen, still there, and not used yet.
    std::string App::LanguagesToInstall() const
    {
        const std::string disc = JapaneseOnly(m_s->game) ? SettingGet(m_config, m_s->game.id, "languages_disc") : "";
        std::error_code error;
        return !disc.empty() && m_s->kit && m_s->kit->languages && WithAddedLanguages(m_s->game, {}).text.empty() &&
                       std::filesystem::is_regular_file(datadir::FromText(disc), error)
                   ? disc
                   : std::string();
    }

    bool App::AnyLanguagesJob() const
    {
        return std::any_of(
            m_slots.begin(), m_slots.end(), [](const auto& slot) { return slot->languagesJob.Running(); });
    }

    void App::DrawAddedLanguages()
    {
        if (!JapaneseOnly(m_s->game))
            return;
        ui::SectionHeader(Tr("More languages (optional)"));
        if (m_s->languagesJob.Running())
        {
            const InstallProgress progress = m_s->languagesJob.Snapshot();
            ui::Text(ui::TextStyle::Body,
                m_s->languagesOn ? Tr("Adding the languages. You can keep using the launcher; the game waits.")
                                 : Tr("Removing the languages."));
            if (progress.total > 0)
                ui::ProgressBar(
                    float(double(std::min(progress.done, progress.total)) / double(progress.total)), -1, true);
            else
                ui::IndeterminateBar();
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            const ui::ButtonOptions stop{ .icon = ui::Icon::Stop };
            ui::AlignRight(ui::ButtonWidth(Tr("Stop"), stop));
            if (ui::Button(Tr("Stop"), stop))
                m_s->languagesJob.Cancel();
            return;
        }
        if (m_s->languagesQueued)
        {
            ui::Text(ui::TextStyle::Body, WaitReason(*m_s).c_str());
            const ui::ButtonOptions stop{ .icon = ui::Icon::Stop };
            ui::AlignRight(ui::ButtonWidth(Tr("Stop"), stop));
            if (ui::Button(Tr("Stop"), stop))
            {
                m_s->languagesQueued = false;
                Set(m_s->game.id, "languages_disc", "");
            }
            return;
        }
        const bool added = LanguagesAdded(), built = !m_s->installed.runtime.empty(),
                   running = GameIsRunning(FoldersOf(m_s->game.id)) || m_session.Running() == m_s->game.id;
        const std::string chosen = added ? std::string() : SettingGet(m_config, m_s->game.id, "languages_disc");
        std::string text = Tr("The game is in Japanese. Your Wii disc of Spyro's Adventure adds its languages: the "
                              "texts, the voices and the movies.");
        if (added)
        {
            std::string names;
            for (const Choice& choice : GameLanguageChoices(m_config, m_s->game.id, false))
                if (std::string_view(choice.value) != "ja")
                    names += (names.empty() ? "" : ", ") + std::string(Tr(choice.label));
            text = Tf("Added from your Wii disc: {}", names);
        }
        else if (!chosen.empty() && !built)
            text = Tf("Added when the game is installed: {}",
                LauncherMiddleEllipsis(datadir::Text(datadir::FromText(chosen).filename()), 60));
        ui::Text(ui::TextStyle::Body, text.c_str());
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        const bool old = (m_s->kit && !m_s->kit->languages) ||
                         (built && !added && !BuildReadsLanguages(m_config, m_s->check.xexSha256));
        const bool busy = old || Installing() || running || (built && m_s->disc != DiscState::Ready);
        if (added || (!chosen.empty() && !built))
        {
            if (ui::Button(Tr("Remove the languages"), { .disabled = busy }))
                SetLanguagesDisc({});
        }
        else if (ui::Button(Tr("Choose the Wii disc..."), { .disabled = busy }))
            BrowseLanguages();
        const char* hint = old       ? Tr("Needs newer game tools: reinstall the game to get them.")
                           : running ? Tr("Quit the game first.")
                           : added   ? Tr("The game goes back to Japanese. Your disc is not touched.")
                                     : Tr("Your own copy, as an .rvz. It takes a minute or two and 1 GB of disk.");
        ui::Text(ui::TextStyle::Caption, hint, ui::color::Dim);
        if (!m_s->languagesMessage.empty())
            ui::Text(ui::TextStyle::Caption, m_s->languagesMessage.c_str(), ui::color::Danger,
                ImGui::GetContentRegionAvail().x);
    }

    void App::BrowseLanguages()
    {
        const SDL_DialogFileFilter filters[] = { { Tr("Wii disc"), "rvz" } };
        const std::vector<std::string> chosen = ChooseFiles(m_window, SDL_FILEDIALOG_OPENFILE,
            Tr("Choose the Wii disc..."), filters, false, m_s->discPath.empty() ? nullptr : m_s->discPath.c_str());
        if (!chosen.empty())
            SetLanguagesDisc(chosen.front());
    }

    // The disc the player gave, or none to remove its languages. An installed game changes now, else at its installation.
    void App::SetLanguagesDisc(const std::string& path)
    {
        if (!path.empty())
        {
            const LanguagesDisc disc = CheckLanguagesDisc(path);
            if (disc != LanguagesDisc::Right)
            {
                Toast(disc == LanguagesDisc::Other
                          ? Tr("This isn't the Wii disc of Spyro's Adventure.")
                          : Tr("Couldn't read this disc. Choose the .rvz of your Wii disc of Spyro's Adventure."),
                    ui::ToastKind::Error);
                return;
            }
        }
        m_s->languagesMessage.clear();
        Set(m_s->game.id, "languages_disc", path);
        m_s->languagesWaiting = !path.empty() && m_s->disc == DiscState::Verifying;
        if (m_s->languagesWaiting)
            return;
        if (!m_s->installed.runtime.empty() && m_s->disc == DiscState::Ready)
        {
            // An older build would stay in Japanese: the disc is kept, a reinstall uses it.
            if (!path.empty() && !LanguagesAdded() && !BuildReadsLanguages(m_config, m_s->check.xexSha256))
                Toast(Tr("Needs newer game tools: reinstall the game to get them."), ui::ToastKind::Warning);
            else
                StartLanguages(!path.empty());
        }
        else if (path.empty())
        {
            std::error_code error; // what an earlier installation left
            datadir::RemoveTree(GameFileOf(m_s->game.id, "languages"), error);
            RefreshAddedLanguages();
        }
        else
            Toast(Tf("Added when the game is installed: {}",
                      LauncherMiddleEllipsis(datadir::Text(datadir::FromText(path).filename()), 60)),
                ui::ToastKind::Success);
    }

    // The builder writes about 1 GB in languages.new, then swaps it with languages/ (languages.old meanwhile).
    void App::CleanLanguages()
    {
        if (!JapaneseOnly(m_s->game) || m_s->installer.Running() || m_s->languagesJob.Running() ||
            PlatformProcessAlive(uint32_t(SettingInt(m_config, "install." + m_s->check.xexSha256, "pid", 0))))
            return;
        std::error_code error;
        const std::filesystem::path old = GameFileOf(m_s->game.id, "languages.old"),
                                    used = old.parent_path() / "languages";
        if (std::filesystem::exists(old, error) && !std::filesystem::exists(used, error))
            std::filesystem::rename(old, used, error); // stopped in the middle of the swap
        for (const char* name : { "languages.new", "languages.old" })
            datadir::RemoveTree(GameFileOf(m_s->game.id, name), error);
    }

    void App::StartLanguages(bool on)
    {
        if (m_s->languagesJob.Running())
            return;
        if (KitChangingFirst()) // says so
        {
            m_s->languagesQueued = false;
            if (on)
                Set(m_s->game.id, "languages_disc", "");
            return;
        }
        if (on && !BuildMayStartNow())
        {
            if (!WaitsItsTurn(*m_s))
                m_s->waitSince = SDL_GetTicks();
            m_s->languagesQueued = true;
            return;
        }
        m_s->languagesQueued = false;
        m_s->kit = FindInstallKit(m_config, m_s->game.id);
        m_s->languagesOn = on;
        m_s->languagesWatch = m_s->languagesJob.StartLanguages(m_s->kit, m_s->discPath, GameDataFolder(m_s->game.id),
            on ? SettingGet(m_config, m_s->game.id, "languages_disc") : std::string(), BesideBuild(), UpdateFolder());
        if (m_s->languagesWatch)
            return;
        m_s->languagesMessage = m_s->languagesJob.Snapshot().error;
        if (on)
            Set(m_s->game.id, "languages_disc", "");
        Toast(m_s->languagesMessage, ui::ToastKind::Error);
    }

    // The languages the game has now, for its lists and its next start.
    void App::RefreshAddedLanguages()
    {
        m_s->check.languages = WithAddedLanguages(m_s->game, art::LanguagesOnDisc(m_s->game.id, {}));
        StoreDiscLanguages(m_config, m_s->game.id, m_s->check.languages);
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
    }

    // The step ended (polled for every game). A stopped or failed one leaves the game as it was.
    void App::FinishLanguages()
    {
        if (m_s->languagesWaiting && m_s->disc != DiscState::Verifying)
        {
            m_s->languagesWaiting = false;
            if (m_s->disc == DiscState::Ready)
                SetLanguagesDisc(SettingGet(m_config, m_s->game.id, "languages_disc"));
        }
        if (m_s->languagesQueued)
        {
            if (Installing())
                m_s->languagesQueued = false; // the game's own build adds them at its end
            else if (BuildMayStartNow())
                StartLanguages(true);
            return;
        }
        if (!m_s->languagesWatch || m_s->languagesJob.Running())
            return;
        m_s->languagesWatch = false;
        const InstallProgress progress = m_s->languagesJob.Snapshot();
        CleanLanguages();
        RefreshAddedLanguages();
        if (progress.state == InstallProgress::State::Done)
        {
            TaskEnded(
                TaskKind::Languages, Tr(m_s->languagesOn ? N_("Languages added") : N_("Languages removed")), false);
            return;
        }
        if (m_s->languagesOn && !LanguagesAdded())
            Set(m_s->game.id, "languages_disc", "");
        if (progress.state == InstallProgress::State::Cancelled)
        {
            TaskStopped(Tr("Languages stopped"));
            return;
        }
        m_s->languagesMessage =
            progress.error.empty() ? std::string(Tr("The languages weren't added.")) : progress.error;
        TaskEnded(TaskKind::Languages, m_s->languagesMessage, true);
    }

    // ARKEYAN_LAUNCHER_TEST_LANGUAGES=<Wii disc> (scratch data, ARKEYAN_LAUNCHER_TEST_DROP the Japanese game, a kit that
    // knows the option): the game recorded as built, another file refused, the disc given as the button would, the work,
    // the lists, then the languages removed, one shot each. Checks go to stderr as "FAIL ...".
    void App::TestLanguagesScript(uint64_t now)
    {
        static int stage = 0;
        auto shoot = [&](const char* name) {
            m_testShot = std::string("languages-") + name;
            m_testAt = now + 600;
            stage++;
        };
        auto expect = [&](bool ok, const char* what) {
            fprintf(stderr, "%s languages: %s\n", ok ? "ok" : "FAIL", what);
            m_testFailures += ok ? 0 : 1;
        };
        const char* game = LauncherEnv("ARKEYAN_LAUNCHER_TEST_DROP");
        switch (stage)
        {
        case 0:
            SelectGame(*FindGame("ssa_wiiu"));
            m_page = Page::Play;
            if (m_s->disc == DiscState::None)
                StartVerify(game);
            stage++;
            return;
        case 1:
        {
            static bool given = false;
            if (m_s->disc == DiscState::Verifying && !given)
            {
                given = true;
                GiveSource(LauncherEnv("ARKEYAN_LAUNCHER_TEST_LANGUAGES"));
                expect(m_s->disc == DiscState::Verifying && m_s->languagesWaiting,
                    "the disc given during the game's check waits for its end");
            }
            if (m_s->disc == DiscState::Verifying || m_s->languagesWaiting)
                return;
            expect(m_s->disc == DiscState::Ready && !LanguagesAdded(), "the game is verified, in Japanese");
            expect(given && !m_toasts.Items().empty() && !SettingGet(m_config, "ssa_wiiu", "languages_disc").empty(),
                "the disc is kept for the installation, and it is said");
            Set("ssa_wiiu", "languages_disc", "");
            shoot("1-play");
            return;
        }
        case 2:
        {
            const std::filesystem::path folder = GameInstallFolder(m_s->check.xexSha256);
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            std::ofstream(folder / "stand-in-game") << "stand-in\n";
            RecordInstalledGame(
                m_config, m_s->check.xexSha256, datadir::Text(folder / "stand-in-game"), "0.10.2", "0.1.0");
            RefreshInstall();
            m_page = Page::GameSettings;
            ShowGameTab(GameTab::Sound);
            SetLanguagesDisc(datadir::Text(folder / "stand-in-game"));
            expect(!m_s->languagesJob.Running() && SettingGet(m_config, "ssa_wiiu", "languages_disc").empty(),
                "a file that is not the disc is refused");
            expect(CheckLanguagesDisc(m_s->discPath) == LanguagesDisc::Other, "nor the game's own files");
            SetLanguagesDisc(LauncherEnv("ARKEYAN_LAUNCHER_TEST_LANGUAGES"));
            expect(!m_s->languagesJob.Running() && !SettingGet(m_config, "ssa_wiiu", "languages_disc").empty(),
                "a build that can't read them starts nothing, the disc waits for a reinstall");
            m_config["install." + m_s->check.xexSha256]["languages"] = "1";
            m_toasts.Clear();
            shoot("2-refused");
            return;
        }
        case 3:
            SetLanguagesDisc(LauncherEnv("ARKEYAN_LAUNCHER_TEST_LANGUAGES"));
            expect(m_s->languagesJob.Running(), "the disc given: the work runs");
            stage++;
            return;
        case 4:
            if (m_s->languagesJob.Running() && m_s->languagesJob.Snapshot().done == 0)
                return;
            shoot("3-running");
            return;
        case 5: // the game's other edition picked meanwhile: the work still shows, on its page, its row and its card
        {
            // Ready to play but for the work: a stand-in build, never started.
            SelectGame(*FindGame("ssa"));
            m_page = Page::Play;
            m_s->disc = DiscState::Ready;
            m_s->discPath = "stand-in";
            m_s->installed.runtime = "stand-in";
            m_s->installed.gameVersion = "99.0.0";
            const SlotLine line = GameLine(*m_s);
            expect(StatusOf(line.state) == ui::Status::Busy && line.progress >= 0 && line.text.starts_with("Wii U"),
                "the game's row shows its other edition's work");
            expect(line.button == Tr("PLAY") && !line.buttonEnabled, "no game can be played meanwhile");
            m_toasts.Clear();
            PlayNow();
            expect(!m_toasts.Items().empty() && m_toasts.Items().back().text == Tr("Wait for the languages to finish"),
                "a start by any other way is refused, and says why");
            m_toasts.Clear();
            // A build waiting for its turn, before anything polls it: said so, under the work that runs.
            GameSlot& first = *m_s;
            first.buildWaiting = true;
            const std::vector<GameSlot*> work = WorkingSlots();
            expect(SlotLineOf(&first).state == SlotState::Waiting && work.size() == 2 && work.back() == &first,
                "a waiting build says so and comes last");
            first.buildWaiting = false;
            expect(SlotStatus(&first).text == Tr("Installed"), "no game says it is ready to play meanwhile");
            shoot("3b-other-edition");
            return;
        }
        case 6:
            expect(m_drawn["task:ssa_wiiu"].starts_with("Wii U · "), "the sidebar's block names the work");
            m_testEditions = true;
            shoot("3c-editions");
            return;
        case 7:
            m_page = Page::Home;
            shoot("3d-home");
            return;
        case 8:
            OpenTask(SlotFor(*FindGame("ssa_wiiu")), TaskKind::Languages);
            expect(std::string_view(m_s->game.id) == "ssa_wiiu" && m_page == Page::GameSettings &&
                       m_gameTab == GameTab::Sound,
                "the block leads to the work and its Stop");
            shoot("3e-page");
            return;
        case 9:
            if (m_s->languagesWatch)
                return;
            expect(LanguagesAdded() && m_s->languagesMessage.empty(), "the languages are there");
            expect(std::string_view(GameLanguageChoices(m_config, "ssa_wiiu", false).front().value) == "en" &&
                       std::string_view(GameLanguageChoices(m_config, "ssa_wiiu", false).back().value) == "ja",
                "the list starts with English and ends with Japanese");
            shoot("4-added");
            return;
        case 10:
            expect(WorkingSlots().empty() && SlotStatus(&SlotFor(*FindGame("ssa"))).buttonEnabled,
                "done: nothing left to show, the games can be played again");
            m_page = Page::Play;
            shoot("5-play");
            return;
        case 11:
            m_page = Page::GameSettings;
            SetLanguagesDisc({});
            expect(m_s->languagesJob.Running(), "removed: the work runs");
            stage++;
            return;
        case 12:
            if (m_s->languagesWatch)
                return;
            expect(!LanguagesAdded() && !std::filesystem::exists(GameFileOf("ssa_wiiu", "languages")),
                "removed: Japanese again, nothing left");
            shoot("6-removed");
            return;
        case 13:
            SetLanguagesDisc(LauncherEnv("ARKEYAN_LAUNCHER_TEST_LANGUAGES"));
            stage++;
            return;
        case 14:
            if (m_s->languagesJob.Running() && m_s->languagesJob.Snapshot().done == 0)
                return;
            expect(std::filesystem::exists(GameFileOf("ssa_wiiu", "languages.new")), "added again: half written");
            RequestQuit();
            expect(m_running && m_quitPrompt, "closing the launcher asks first");
            shoot("7-quit");
            return;
        case 15:
            m_quitPrompt = false;
            m_s->languagesJob.Cancel();
            stage++;
            return;
        case 16:
            if (m_s->languagesWatch)
                return;
            expect(!LanguagesAdded() && !std::filesystem::exists(GameFileOf("ssa_wiiu", "languages.new")) &&
                       SettingGet(m_config, "ssa_wiiu", "languages_disc").empty(),
                "stopped: nothing left on the disk");
            shoot("8-stopped");
            return;
        default: m_running = false; return;
        }
    }
}
