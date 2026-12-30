// The work that goes on in the background (an install, an update, HD textures, languages, a copy of the disc, an export):
// the sidebar's block, the Tasks page with all of it and what ended since the launcher opened, the taskbar's progress, and
// Settings > General > Installs. docs/launcher_ui.md, "Work in the background".
#include "launcher/env.h"
#include "launcher/install_checklist.h"
#include "launcher/ui/launcher_app.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <fmt/format.h>
#include <span>

namespace launcher_ui
{
    namespace
    {
        constexpr uint64_t DoneShownMs = 30000; // how long the sidebar keeps what ended well, the window looked at
        constexpr size_t ResultsKept = 20;
        constexpr float TaskRowH = 68;
        constexpr float TaskRowWide = 480; // under it, the row's button is its icon alone
        constexpr uint64_t TaskbarMs = 500;

        // For DrawGameMark: a hidden game's too, which the catalogue leaves out.
        LauncherGameEntry MarkOf(const GameInfo& game)
        {
            return { game.id, GameName(FirstEdition(game), GameNameForm::Short), StyleOf(game.id).fill, true };
        }
    }

    App::TaskKind App::TaskOf(const GameSlot& slot)
    {
        if (Installing(slot))
            return TaskKind::Install;
        if (slot.languagesJob.Running())
            return TaskKind::Languages;
        if (slot.hdJob.Running())
            return TaskKind::HdTextures;
        if (slot.copyJob.Running())
            return TaskKind::Copy;
        if (slot.portableJob.Running())
            return TaskKind::Export;
        return slot.languagesQueued ? TaskKind::Languages : slot.hdWaiting ? TaskKind::HdTextures : TaskKind::None;
    }

    // What runs, then what waits its turn, in the order it will start.
    std::vector<GameSlot*> App::WorkingSlots()
    {
        std::vector<GameSlot*> working;
        for (const auto& slot : m_slots)
            if (TaskOf(*slot) != TaskKind::None && SlotLineOf(slot.get()).progress >= 0)
                working.push_back(slot.get());
        std::ranges::stable_sort(working, {}, [&](GameSlot* slot) {
            const bool waits = SlotLineOf(slot).state == SlotState::Waiting;
            return std::pair(waits, waits ? slot->waitSince : 0);
        });
        return working;
    }

    // "Giants", with its console when the game has several editions: two of them can be at work.
    std::string App::TaskName(const GameInfo& game) const
    {
        const std::string name = GameName(FirstEdition(game), GameNameForm::Short);
        return Editions(game, m_config).size() > 1 ? name + " · " + ConsoleName(game.platform) : name;
    }

    // The step and the time left, in one line.
    std::string App::TaskStep(GameSlot& slot)
    {
        const uint64_t now = SDL_GetTicks();
        std::string step, left;
        const TaskKind kind = TaskOf(slot);
        if (SlotLineOf(&slot).state == SlotState::Waiting)
            return WaitReason(slot);
        if (kind == TaskKind::Install)
        {
            const InstallChecklist list = MakeInstallChecklist(InstallSnapshot(slot), now, slot.game.id);
            step = list.current >= 0 ? list.rows[size_t(list.current)].title : Tr("Starting the installer");
            left = InstallTimeLeft(list.etaMs);
        }
        else if (kind == TaskKind::Languages || kind == TaskKind::HdTextures)
        {
            const bool languages = kind == TaskKind::Languages;
            const InstallProgress progress = (languages ? slot.languagesJob : slot.hdJob).Snapshot();
            step = languages ? Tr(slot.languagesOn ? N_("Adding the languages") : N_("Removing the languages."))
                             : Tr(slot.hdOn ? N_("Making the HD textures") : N_("Removing the HD textures."));
            if (!progress.steps.empty() && progress.total > 0)
                left = InstallTimeLeft(StepTimeLeft(now - std::min(now, progress.steps.back().startedAt),
                    double(progress.done) / double(progress.total)));
        }
        else if (kind == TaskKind::Copy)
            step = slot.copyJob.Total() == 0 ? Tr("Copying...")
                                             : Tf("Copying: {} of {}", ui::FormatSize(slot.copyJob.Bytes()),
                                                   ui::FormatSize(slot.copyJob.Total()));
        else if (kind == TaskKind::Export)
            step = slot.portableJob.Total() == 0 ? Tr("Exporting...")
                                                 : Tf("Exporting: {} of {}", ui::FormatSize(slot.portableJob.Bytes()),
                                                       ui::FormatSize(slot.portableJob.Total()));
        return left.empty() ? step : step + " · " + left;
    }

    void App::StopTask(GameSlot& slot)
    {
        GameSlot* shown = m_s;
        switch (TaskOf(slot))
        {
        case TaskKind::Install:
            m_s = &slot;
            CancelInstall();
            m_s = shown;
            break;
        case TaskKind::Languages:
            slot.languagesJob.Cancel();
            if (std::exchange(slot.languagesQueued, false))
                Set(slot.game.id, "languages_disc", "");
            break;
        case TaskKind::HdTextures:
            slot.hdJob.Cancel();
            if (std::exchange(slot.hdWaiting, false))
                Set(slot.game.id, "hd_textures", "0");
            break;
        case TaskKind::Copy: slot.copyJob.Cancel(); break;
        case TaskKind::Export: slot.portableJob.Cancel(); break;
        case TaskKind::None: break;
        }
    }

    // The page that shows the work, or why it failed.
    void App::OpenTask(GameSlot& slot, TaskKind kind)
    {
        if (&slot != m_s)
            SelectGame(slot.game);
        if (kind == TaskKind::Install)
        {
            GoTo(Page::Play);
            return;
        }
        GoTo(Page::GameSettings);
        if (kind == TaskKind::Languages)
            ShowGameTab(GameTab::Sound);
        else if (kind == TaskKind::HdTextures)
            ShowGameTab(GameTab::Picture);
        else
            ShowGameTab(GameTab::Manage, kind == TaskKind::Copy ? GameSection::Disc : GameSection::None);
    }

    void App::TaskEnded(TaskKind kind, const std::string& text, bool failed)
    {
        Toast(Tf("{}: {}", TaskName(m_s->game), text), failed ? ui::ToastKind::Error : ui::ToastKind::Success);
        KeepResult(kind, text, failed);
    }

    void App::TaskStopped(const std::string& text) { Toast(Tf("{}: {}", TaskName(m_s->game), text)); }

    // For who was playing or away when it ended.
    void App::KeepResult(TaskKind kind, const std::string& text, bool failed)
    {
        m_taskResults.insert(m_taskResults.begin(), { &m_s->game, kind, text, failed, int64_t(std::time(nullptr)) });
        if (m_taskResults.size() > ResultsKept)
            m_taskResults.pop_back();
    }

    // What ended and was not seen yet. Seen: its game's page or the Tasks page was open; what went well also leaves by itself.
    std::vector<App::TaskResult*> App::NewResults()
    {
        const uint64_t now = SDL_GetTicks();
        const bool looking = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        std::vector<TaskResult*> unseen;
        for (TaskResult& result : m_taskResults)
        {
            if (looking && !result.seen)
            {
                if (result.shownAt == 0)
                    result.shownAt = now;
                const bool open = m_page == Page::Tasks ||
                                  (result.game == &m_s->game && (m_page == Page::Play || GameSubPage(m_page)));
                result.seen = open || (!result.failed && now - result.shownAt > DoneShownMs);
            }
            if (!result.seen)
                unseen.push_back(&result);
        }
        std::stable_partition(unseen.begin(), unseen.end(), [](const TaskResult* each) { return each->failed; });
        return unseen;
    }

    float App::TasksHeight(size_t rows) const
    {
        if (rows == 0)
            return 0;
        const float caption = ui::type::Caption + ui::space::XS;
        return 2 * ui::space::S + caption + float(std::min(rows, TasksShown)) * (SidebarGameRowMinH + ui::space::XXS) -
               ui::space::XXS + (TasksKeepGames() ? caption : 0);
    }

    // The sidebar's block: what failed, what runs or waits, what is done; two rows, all of it on the Tasks page.
    void App::DrawTasks(const std::vector<GameSlot*>& tasks, const std::vector<TaskResult*>& results)
    {
        const size_t count = tasks.size() + results.size();
        // Its rows are as wide as the sidebar's others, words on the same edge: the card goes round them.
        const ImVec2 min(ImGui::GetCursorScreenPos().x, std::floor(ImGui::GetCursorScreenPos().y)),
            max(min.x + SidebarW - 2 * ui::space::S, std::floor(min.y + TasksHeight(count))),
            cardMin(min.x - ui::space::XXS, min.y), cardMax(max.x + ui::space::XXS, max.y);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float radius = ui::radius::Control + ui::space::XXS;
        draw->AddRectFilled(cardMin, cardMax, ui::Col(ui::color::Raised), radius);
        draw->AddRect(cardMin, cardMax, ui::Col(ui::color::Hairline), radius, 0, ui::stroke::Hairline);
        if (m_page == Page::Tasks) // the bar of a selected row
            draw->AddRectFilled(ImVec2(cardMin.x, cardMin.y + radius),
                ImVec2(cardMin.x + ui::stroke::Selection, cardMax.y - radius), ui::Col(ui::color::Selected));
        auto caption = [&](float y, const std::string& text) {
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(draw, ImVec2(min.x + ui::space::S, y), ui::Col(ui::color::InkSoft), text.c_str());
            ui::PopText();
        };
        std::string heading = tasks.empty() ? Tr("Finished") : Tr("In progress");
        if (count > TasksShown)
            heading += " · " + std::to_string(count);
        caption(min.y + ui::space::S, heading);
        float y = min.y + ui::space::S + ui::type::Caption + ui::space::XS;
        size_t shown = 0;
        auto row = [&](const GameInfo& game, const std::string& text, ui::Status status, ui::Icon icon,
                       float progress) {
            if (shown++ >= TasksShown)
                return;
            ImGui::SetCursorScreenPos(ImVec2(min.x, y));
            y += SidebarGameRowMinH + ui::space::XXS;
            std::string line = text;
            if (Editions(game, m_config).size() > 1)
            {
                // Its console, unless the percentage would be cut ("Téléchargement des outils 42 %").
                const std::string named = std::string(ConsoleName(game.platform)) + " · " + text;
                if (ui::TextSize(ui::TextStyle::Caption, named.c_str()).x <=
                    max.x - min.x - 2 * ui::space::S - 2 * (ui::icon::Small + ui::space::S))
                    line = named;
            }
            ui::ListRowOptions options;
            options.subtitle = line.c_str();
            options.status = &status;
            options.statusIcon = icon;
            options.progress = progress;
            options.progressColor = StyleOf(game.id).fill; // as its row in the list
            options.width = max.x - min.x;
            options.exactHeight = SidebarGameRowMinH;
            options.chevron = true;
            if (m_testLanguages)
                m_drawn[std::string("task:") + game.id] = line;
            const std::string title = fmt::format(
                "{}##task{}{}", GameName(FirstEdition(game), GameNameForm::Short), game.id, progress < 0 ? "done" : "");
            if (ui::ListRow(title.c_str(), options) && !m_uninstalled)
                GoTo(m_page == Page::Tasks ? m_backPage : Page::Tasks);
            if (m_page == Page::Tasks)
                TakeFocus(FocusTo::Sidebar);
        };
        auto ended = [&](bool failed) {
            for (const TaskResult* result : results)
                if (result->failed == failed)
                    row(*result->game, result->text, failed ? ui::Status::Error : ui::Status::Success, ui::Icon::None,
                        -1);
        };
        ended(true);
        for (GameSlot* slot : tasks)
        {
            const SlotLine line = SlotLineOf(slot);
            row(slot->game, line.text, StatusOf(line.state), IconOf(line.state), line.progress);
        }
        ended(false);
        if (TasksKeepGames())
            caption(max.y - ui::space::S - ui::type::Caption, Tr("You can play when it ends"));
    }

    // A window with no sidebar: one row on Home, for the first of them.
    void App::DrawPhoneTasks(const std::vector<GameSlot*>& tasks, const std::vector<TaskResult*>& results, float width)
    {
        const bool failed = !results.empty() && results.front()->failed, ended = failed || tasks.empty();
        const size_t count = tasks.size() + results.size();
        const std::string more = count > 1 ? "+" + std::to_string(count - 1) : std::string();
        ui::ListRowOptions options;
        SlotLine line;
        if (!ended)
            line = SlotLineOf(tasks.front());
        const std::string text = ended ? results.front()->text : line.text;
        const ui::Status status = failed ? ui::Status::Error : ended ? ui::Status::Success : StatusOf(line.state);
        const GameInfo& game = ended ? *results.front()->game : tasks.front()->game;
        options.subtitle = text.c_str();
        options.status = &status;
        options.trailing = more.empty() ? nullptr : more.c_str();
        options.progress = ended ? -1 : line.progress;
        options.progressColor = StyleOf(game.id).fill;
        options.exactHeight = ui::height::Large;
        options.width = width;
        options.chevron = true;
        if (ui::ListRow((TaskName(game) + "##tasks").c_str(), options) && !m_uninstalled)
            GoTo(Page::Tasks);
    }

    bool App::TasksKeepGames() const { return !PlaysBesideBuilds() && BuildsRunning() > 0; }

    // One task on the page: its row opens the game's page, Stop at its right.
    void App::DrawTaskRow(GameSlot& slot)
    {
        ImGui::PushID(slot.game.id);
        const SlotLine line = SlotLineOf(&slot);
        const bool waits = line.state == SlotState::Waiting;
        const LauncherGameEntry entry = MarkOf(slot.game);
        const ui::ButtonOptions stop{ .icon = waits ? ui::Icon::Cross : ui::Icon::Stop };
        const char* const label = waits ? Tr("Cancel") : Tr("Stop");
        const float width = ImGui::GetContentRegionAvail().x;
        const bool narrow = width < TaskRowWide; // a phone held upright: the names before the words of the button
        const float stopW = narrow ? ui::height::Normal : ui::ButtonWidth(label, stop);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::string step = TaskStep(slot), percent = waits ? std::string() : ui::FormatPercent(line.progress);
        const ui::Status status = StatusOf(line.state);
        ui::ListRowOptions options;
        options.subtitle = step.c_str();
        options.status = &status;
        options.statusIcon = IconOf(line.state);
        options.trailing = waits || narrow ? nullptr : percent.c_str();
        options.progress = waits ? -1 : line.progress;
        options.progressColor = StyleOf(slot.game.id).fill;
        options.exactHeight = TaskRowH;
        options.width = width - stopW - ui::space::S;
        options.imageWidth = GameLogoW;
        options.image = [&](ImDrawList* draw, ImVec2 box, ImVec2 size) { DrawGameMark(draw, entry, box, size); };
        if (ui::ListRow(TaskName(slot.game).c_str(), options))
            OpenTask(slot, TaskOf(slot));
        TakeFocus(FocusTo::Page);
        ImGui::SetCursorScreenPos(ImVec2(at.x + width - stopW, at.y + (TaskRowH - ui::height::Normal) / 2));
        if (narrow ? ui::IconButton("##stop", stop.icon, label) : ui::Button(label, stop))
            StopTask(slot);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + TaskRowH + ui::space::XS));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::PopID();
    }

    void App::DrawTasksPage()
    {
        NewResults(); // seen here
        BeginSettingsPage("##taskscolumn", "Arkeyan Launcher", Tr("Tasks"), false);
        const std::vector<GameSlot*> tasks = WorkingSlots();
        if (!tasks.empty())
        {
            BeginCard("##tasks", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
            ui::SectionHeader(Tr("In progress"), nullptr, false);
            for (GameSlot* slot : tasks)
                DrawTaskRow(*slot);
            EndCard();
        }
        if (!m_taskResults.empty())
        {
            BeginCard("##ended", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            ui::SectionHeader(Tr("Finished"), nullptr, false);
            const ImVec2 rows = ImGui::GetCursorScreenPos();
            const ui::ButtonOptions clear{ .kind = ui::ButtonKind::Ghost, .size = ui::Size::Small };
            const float titleH = rows.y - at.y - ImGui::GetStyle().ItemSpacing.y;
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - ui::ButtonWidth(Tr("Clear"), clear),
                std::floor(at.y + (titleH - ui::HeightOf(clear.size)) / 2)));
            const bool cleared = ui::Button(Tr("Clear"), clear);
            ImGui::SetCursorScreenPos(rows);
            for (size_t i = 0; i < m_taskResults.size(); i++)
            {
                const TaskResult& result = m_taskResults[i];
                const LauncherGameEntry entry = MarkOf(*result.game);
                const std::string time = FormatClock(result.at);
                const ui::Status status = result.failed ? ui::Status::Error : ui::Status::Success;
                ui::ListRowOptions options;
                options.subtitle = result.text.c_str();
                options.status = &status;
                options.trailing = time.c_str();
                options.imageWidth = GameLogoW;
                options.image = [&](ImDrawList* draw, ImVec2 box, ImVec2 size) {
                    DrawGameMark(draw, entry, box, size);
                };
                if (ui::ListRow(fmt::format("{}##ended{}", TaskName(*result.game), i).c_str(), options))
                {
                    OpenTask(SlotFor(*result.game), result.kind);
                    break;
                }
                TakeFocus(FocusTo::Page);
            }
            EndCard();
            if (cleared)
                m_taskResults.clear();
        }
        if (tasks.empty() && m_taskResults.empty())
            ui::EmptyState(ui::Icon::Success, Tr("Nothing is running"));
        // What decides how many run, and where to change it.
        BeginCard("##limits", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
        const int places = BuildPlaces();
        const std::string title =
            places == NoBuildLimit ? Tr("Installs at once: no limit") : Tf("Installs at once: {}", places);
        if (ui::ListRow(title.c_str(), { .subtitle = PlaysBesideBuilds() ? Tr("You can play during an install")
                                                                         : Tr("You can play once the installs end"),
                                           .icon = ui::Icon::Gear,
                                           .chevron = true }))
        {
            m_tab = SettingsTab::General;
            GoTo(Page::Settings);
        }
        TakeFocus(FocusTo::Page);
        EndCard();
        EndSettingsPage();
    }

    // Settings > General > Installs.
    void App::DrawBuildLimits()
    {
        ui::SectionHeader(Tr("Installs"));
        if (!ui::BeginSettings("##builds"))
            return;
        const MachinePower machine = ThisMachine();
        const std::string places =
            Tf("Updates, HD textures and languages count too. Automatic: {} on this device.", machine.builds);
        ui::SettingRow(Tr("Installs at once"), places.c_str());
        SettingSelect("##buildsatonce", "launcher", "builds_at_once", BuildsAtOnceChoices,
            BuildsSetting() == "all" ? int(std::size(BuildsAtOnceChoices)) - 1 : 0);
        ui::SettingRow(Tr("Play during an install"), machine.play
                                                         ? Tr("The game can slow down. Automatic: yes on this device.")
                                                         : Tr("The game can slow down. Automatic: no on this device."));
        SettingSelect("##playbeside", "launcher", "play_beside_builds", PlayBesideChoices, 0);
        ui::EndSettings();
    }

    // The window's button in the taskbar: how far the work is, red when some failed and was not seen yet.
    void App::UpdateTaskbar()
    {
        const uint64_t now = SDL_GetTicks();
        if (now < m_taskbarAt)
            return;
        m_taskbarAt = now + TaskbarMs;
        float sum = 0;
        int count = 0;
        for (GameSlot* slot : WorkingSlots())
            if (const SlotLine line = SlotLineOf(slot); line.state != SlotState::Waiting)
            {
                sum += line.progress;
                count++;
            }
        const bool failed =
            std::ranges::any_of(m_taskResults, [](const TaskResult& each) { return each.failed && !each.seen; });
        const SDL_ProgressState state = count > 0 ? SDL_PROGRESS_STATE_NORMAL
                                        : failed  ? SDL_PROGRESS_STATE_ERROR
                                                  : SDL_PROGRESS_STATE_NONE;
        const int percent = count > 0 ? int(sum / float(count) * 100) : 100;
        if (state != std::exchange(m_taskbarState, state))
            SDL_SetWindowProgressState(m_window, state);
        if (state != SDL_PROGRESS_STATE_NONE && percent != std::exchange(m_taskbarPercent, percent))
            SDL_SetWindowProgressValue(m_window, float(percent) / 100);
    }

    // ARKEYAN_LAUNCHER_TEST_TASKS=1 (the fake kit, no disc): installs that wait, run together, stop and fail beside each
    // other, a game played meanwhile or not, the Tasks page and the sidebar at each step, and quitting during two installs.
    void App::TestTasksScript(uint64_t now)
    {
        static constexpr const char* Ids[] = { "ssa", "giants", "swapforce" };
        GameSlot &a = SlotFor(*FindGame(Ids[0])), &g = SlotFor(*FindGame(Ids[1])), &played = SlotFor(*FindGame(Ids[2]));
        auto expect = [&](bool ok, const char* what) {
            if (ok)
                return;
            fprintf(stderr, "FAIL tasks step %d: %s (\"%s\", \"%s\")\n", m_testStep, what, SlotLineOf(&a).text.c_str(),
                SlotLineOf(&g).text.c_str());
            m_testFailures++;
        };
        auto shoot = [&](const char* name) {
            m_testShot = fmt::format("tasks-{:02}-{}", m_testStep, name);
            m_testAt = now + 500;
        };
        auto env = [](const char* name, const char* value) {
            SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true);
        };
        auto install = [&](GameSlot& slot) {
            m_s = &slot;
            SetActiveGame(slot.game.id);
            m_s->kit = FindInstallKit(m_config, slot.game.id);
            m_s->installSha = slot.check.xexSha256;
            m_s->installView = true;
            StartInstaller();
        };
        if (m_testBegan == 0)
            m_testBegan = now;
        if (now - m_testBegan > 120000)
        {
            expect(false, "timeout");
            m_running = false;
            return;
        }
        switch (m_testStep)
        {
        case 0: // one at a time, as on a small machine: the second waits
            for (GameSlot* slot : { &a, &g, &played })
            {
                slot->disc = DiscState::Ready;
                slot->discPath = "stand-in";
                slot->started = true;
                slot->check.xexSha256 = std::string("tasks-") + slot->game.id;
            }
            played.installed.runtime = "stand-in";
            played.installed.gameVersion = "99.0.0";
            Set("launcher", "builds_at_once", "1");
            Set("launcher", "play_beside_builds", "0");
            if (int w = 0, h = 0; const char *size = LauncherEnv("ARKEYAN_LAUNCHER_TEST_SIZE"))
                if (std::sscanf(size, "%dx%d", &w, &h) == 2) // a phone's too
                {
                    SDL_SetWindowMinimumSize(m_window, 0, 0);
                    SDL_SetWindowSize(m_window, w, h);
                }
            env("FAKE_ARKEYAN_BUILDER_DELAY", "0.1");
            install(a);
            install(g);
            expect(a.installer.Running() && !g.installer.Running() && g.buildWaiting, "the second install waits");
            expect(WorkingSlots() == (std::vector<GameSlot*>{ &a, &g }), "what runs comes before what waits");
            expect(!SlotStatus(&played).buttonEnabled && TasksKeepGames(), "no game starts meanwhile");
            m_s = &played;
            GoTo(Page::Tasks);
            shoot("one-at-a-time");
            break;
        case 1: // the setting raised while it waits
            expect(!g.installer.Running(), "still waiting");
            Set("launcher", "builds_at_once", "2");
            Set("launcher", "play_beside_builds", "1");
            expect(SlotStatus(&played).buttonEnabled, "a game can start");
            m_testStep++;
            break;
        case 2:
            if (!g.installer.Running())
                return;
            expect(a.installer.Running(), "both install");
            expect(g.installer.Snapshot().jobs == SharedBuildJobs(a.installer.Snapshot().jobs, 1) ||
                       LauncherEnv("ARKEYAN_LAUNCHER_BUILD_JOBS") != nullptr,
                "the second with half the compilers");
            shoot("two");
            break;
        case 3: // one stopped, the other goes on
            StopTask(g);
            m_testStep++;
            break;
        case 4:
            if (g.installer.Running() || g.installView)
                return;
            expect(a.installer.Running() && WorkingSlots() == std::vector<GameSlot*>{ &a } && m_taskResults.empty(),
                "only the one that was stopped ends, with nothing to report");
            env("FAKE_ARKEYAN_BUILDER_FAIL", "recompile");
            env("FAKE_ARKEYAN_BUILDER_DELAY", "0.01");
            install(g);
            SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
            m_s = &played;
            GoTo(Page::Home);
            expect(g.installer.Running(), "it starts again");
            m_testStep++;
            break;
        case 5: // one failed, the other goes on
            if (g.installer.Running() || m_taskResults.empty())
                return;
            expect(a.installer.Running(), "the other install goes on");
            expect(m_taskResults.front().game == &g.game && m_taskResults.front().failed && !m_toasts.Items().empty(),
                "the failure is said, and kept");
            expect(NewResults().size() == 1 && NewResults().front()->failed, "the sidebar has it");
            shoot("one-failed");
            break;
        case 6:
            m_toasts.Clear();
            GoTo(Page::Tasks);
            shoot("page-failed");
            break;
        case 7:
            if (a.installer.Running() || a.installView)
                return;
            expect(m_taskResults.size() == 2 && m_taskResults.front().game == &a.game &&
                       !m_taskResults.front().failed && WorkingSlots().empty(),
                "the first install is done");
            expect(!a.installed.runtime.empty() && g.installed.runtime.empty(), "only its game can be played");
            m_toasts.Clear();
            shoot("finished");
            break;
        case 8:
            m_taskResults.clear();
            shoot("nothing");
            break;
        case 9:
            m_tab = SettingsTab::General;
            GoTo(Page::Settings);
            shoot("settings");
            break;
        case 10: // the launcher closed during two installs: asked first, and neither goes on without it (launcher_test.cpp)
            env("FAKE_ARKEYAN_BUILDER_DELAY", "0.5");
            for (GameSlot* slot : { &a, &g })
                install(*slot);
            expect(a.installer.Running() && g.installer.Running(), "both install again");
            RequestQuit();
            expect(m_quitPrompt && m_running, "quitting asks first");
            shoot("quit");
            break;
        default: m_running = false; break;
        }
    }
}
