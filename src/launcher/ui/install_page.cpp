// Installing the game: the INSTALL flow's state (StartInstall, PollInstall, what a launcher restart finds) and the
// progress card that replaces the logo on Play (docs/install.md).
#include "launcher/android_app.h"
#include "launcher/install_checklist.h"
#include "launcher/env.h"
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/text_fit.h"
#include "shared/collection/datadir.h"
#include "shared/platform/platform.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <fstream>
#include <utility>
#include <fmt/format.h>

namespace launcher_ui
{
    namespace
    {
        std::string Utf8(const std::filesystem::path& path)
        {
            std::u8string text = path.u8string();
            return std::string(text.begin(), text.end());
        }
        void DrawInstallRowIcon(ImDrawList* draw, InstallChecklist::RowState state, ImVec2 centre, float iconSize)
        {
            using RowState = InstallChecklist::RowState;
            switch (state)
            {
            case RowState::Done: ui::DrawStatusIcon(draw, ui::Status::Success, centre, iconSize); break;
            case RowState::Running: ui::DrawStatusIcon(draw, ui::Status::Busy, centre, iconSize); break;
            case RowState::Failed: ui::DrawStatusIcon(draw, ui::Status::Error, centre, iconSize); break;
            case RowState::Stopped:
                ui::DrawStatusIcon(draw, ui::Status::Info, ui::Icon::Pause, centre, iconSize);
                break;
            case RowState::Waiting:
                ui::DrawIcon(draw, ui::Icon::Unknown, centre, iconSize, ui::Col(ui::color::Edge));
                break;
            }
        }
    }

    bool OpenFolder(const std::filesystem::path& folder)
    {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::string path = Utf8(folder);
#if defined(_WIN32)
        return SDL_OpenURL(path.c_str()); // ShellExecute opens a folder from its path
#elif defined(__ANDROID__)
        return androidapp::OpenFolder(path);
#else
        // A file URL: everything but unreserved characters and '/' percent-encoded ("Application Support").
        std::string url = "file://";
        for (unsigned char c : path)
        {
            if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~')
                url += char(c);
            else
                url += fmt::format("%{:02X}", c);
        }
        return SDL_OpenURL(url.c_str());
#endif
    }

    void App::RefreshInstall()
    {
        m_s->kit = FindInstallKit(m_config, m_s->game.id, WantedKitTag(*m_s));
        m_s->installed = FindInstalledGame(m_config, m_s->check.xexSha256);
        m_s->ownRuntime = FindRuntime(m_s->game, m_config);
        CleanLanguages(); // of an earlier session, closed in the middle

        // An install of an earlier session that never finished (the launcher was closed, or it failed): shown again, with
        // its steps read back from its log, so the player can resume it. It shows on its own game's page; the page shown
        // stays (this also runs for a game in the background: a disc read, a games folder move).
        if (m_s->installer.Running() || m_s->installView || m_s->check.xexSha256.empty())
            return;
        std::string section = "install." + m_s->check.xexSha256;
        std::string state = SettingGet(m_config, section, "state");
        if (state != "running" && state != "failed")
            return;
        InstallProgress previous = ReadInstallLog(GameDataFolder(m_s->game.id));
#if defined(__ANDROID__)
        if (previous.state == InstallProgress::State::Interrupted && previous.apkSession >= 0 &&
            !previous.pendingApk.empty())
            previous.state = InstallProgress::State::Running;
        std::error_code error;
        const bool finishedApk = previous.runtime.ends_with(".apk");
        if (finishedApk && !std::filesystem::is_regular_file(datadir::FromText(previous.runtime), error))
            previous.state = InstallProgress::State::Interrupted;
#else
        constexpr bool finishedApk = false;
#endif
        if (previous.state == InstallProgress::State::Idle ||
            (previous.state == InstallProgress::State::Done && !finishedApk))
            return;
        m_s->installPast = std::move(previous);
        m_s->installKitVersion = m_s->kit ? m_s->kit->version : std::string();
        if (state == "running")
        {
            uint32_t pid = uint32_t(SettingInt(m_config, section, "pid", 0));
            m_s->installPastPid = PlatformProcessAlive(pid) ? pid : 0;
        }
        m_s->installSha = m_s->check.xexSha256;
        m_s->installView = true;
        m_s->installLog = false;
        m_toasts
            .Clear(); // the page comes back with the card's own buttons at the toasts' corner: nothing stale over them
    }

    bool App::NeedsInstall() const { return NeedsInstall(*m_s); }

    bool App::NeedsInstall(const GameSlot& slot) const
    {
        return slot.disc == DiscState::Ready && slot.installed.runtime.empty() && slot.ownRuntime.empty();
    }

    bool App::GameInstalled(std::string_view id) const
    {
        return std::any_of(m_slots.begin(), m_slots.end(), [&](const auto& slot) {
            return slot->game.id == id && (!slot->installed.runtime.empty() || !slot->ownRuntime.empty());
        });
    }

    bool App::UpdateAvailable() const { return UpdateAvailable(*m_s); }

    bool App::UpdateAvailable(const GameSlot& slot) const
    {
        if (slot.disc != DiscState::Ready || slot.installed.runtime.empty() || slot.skipUpdate ||
            FindEnabledGame(slot.game.id, m_config) == nullptr) // hidden: not in Update all
            return false;
        const GameUpdate* pending = PendingUpdate(slot);
        return pending != nullptr && GameNeedsRebuild(pending->version, slot.installed.gameVersion);
    }

    bool App::AnyGameUpdate() const
    {
        for (const auto& slot : m_slots)
            if (UpdateAvailable(*slot))
                return true;
        return false;
    }

    const GameUpdate* App::PendingUpdate(const GameSlot& slot) const
    {
        for (const GameUpdate& update : m_gameUpdates)
            if (update.id == slot.game.id)
                return &update;
        return nullptr;
    }

    std::string App::WantedKitTag(const GameSlot& slot) const
    {
        // The channel's games line names the kit, including a return from a test build to a final release.
        const GameUpdate* pending = PendingUpdate(slot);
        return pending != nullptr ? pending->kit : "v" + LauncherVersion();
    }

    std::string App::GameVersion(const GameSlot& slot) const
    {
        if (!slot.installed.runtime.empty())
            return slot.installed.gameVersion;
        if (std::string version = slot.kit ? slot.kit->GameVersion(slot.game.id) : std::string(); !version.empty())
            return version;
        // Only the shown game has its kit looked up: the release says the others'.
        const GameUpdate* latest = PendingUpdate(slot);
        return latest != nullptr ? latest->version : std::string();
    }

    void App::SetInstallState(const std::string& sha, const char* state)
    {
        auto& section = m_config["install." + sha];
        if (state == nullptr)
        {
            section.erase("state");
            section.erase("pid");
            section.erase("started");
        }
        else
            section["state"] = state;
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
    }

    bool App::KitNeedsFetch(const GameSlot& slot) const
    {
        if (ManagedByRecompLauncher()) // RecompLauncher installs the kit with the launcher: nothing is downloaded
            return false;
        if (!slot.kit)
            return true;
        if (slot.kit->chosen)
            return false;
        // Once the requested release was fetched (or the nearest one there is), an older tag is the best there is.
        std::string tag = WantedKitTag(slot);
        bool fetched = SettingGet(m_config, "update", "kit_fetched") == tag;
        // A kit at hand that builds a different version would repeat the offer after every rebuild: fetch it again.
        if (const GameUpdate* pending = PendingUpdate(slot);
            pending != nullptr && !slot.kit->GameVersion(slot.game.id).empty())
        {
            SemVer kitBuilds = ParseSemVer(slot.kit->GameVersion(slot.game.id)),
                   offered = ParseSemVer(pending->version);
            // Once per release and version: if that release's own kit still builds another version, do not download it
            // again and again (the update then says what it can build).
            const std::string once = tag + " " + slot.game.id + " " + pending->version;
            if (kitBuilds.valid && offered.valid && CompareSemVer(kitBuilds, offered) != 0 &&
                SettingGet(m_config, "update", "kit_refetched") != once)
                return true;
        }
        const std::string source = slot.kit->tag.empty() ? slot.kit->release : slot.kit->tag;
        return !slot.kit->Builds(slot.game.id) ||
               ((IsNewer(source, tag) || KitOlderThanLauncher(*slot.kit, tag)) && !fetched);
    }

    void App::StartInstall()
    {
        if (m_s->installer.Running() || m_s->installPast.WaitingForApk())
            return;
        if (m_s->hdJob.Running()) // it works on the build's folder
        {
            Toast(Tr("Wait for the HD textures to finish"), ui::ToastKind::Error);
            return;
        }
        if (m_s->languagesJob.Running())
        {
            Toast(Tr("Wait for the languages to finish"), ui::ToastKind::Error);
            return;
        }
        if (KitChangingFirst())
            return;
        if (KitDownloadBusy(*m_s))
        {
            Toast(Tr("Wait for the game tools to finish downloading"), ui::ToastKind::Error);
            return;
        }
        if (!UpdatingAll() && DefenderNoticeFirst([this] { StartInstall(); }))
            return;
        if (GamesFolderMissingFirst([this] { StartInstall(); })) // an unplugged drive: never built somewhere else
            return;
        if (!DiscStillThere())
            return;
        if (m_session.Running() == m_s->game.id) // its build can't be replaced while it runs
        {
            Toast(Tf("{} is running", GameName(m_s->game.id, GameNameForm::Short)), ui::ToastKind::Error);
            return;
        }
        RefreshInstall();
        if (m_s->kit && m_s->kit->chosen && !m_s->kit->Builds(m_s->game.id))
        {
            Toast(Tf("These game tools can't build {}", m_s->game.name),
                ui::ToastKind::Error); // the player's own kit: not ours to replace
            return;
        }
        if (NeedsInstall(*m_s) && DiscDamaged(*m_s)) // the button is greyed: a damaged image is never installed
            return;
        if (NeedsInstall(*m_s) && GpuWarningFirst([this] { StartInstall(); }))
            return;
        m_s->installSha = m_s->check.xexSha256;
        m_s->installKitVersion = m_s->kit ? m_s->kit->version : std::string();
        m_s->installView = true;
        m_s->installLog = false;
        m_s->installPast = {};
        m_s->installPastPid = 0;
        m_s->kitUsed = false;
        m_s->kitError.clear();
        m_s->checkUsed = false;
        m_s->checkError.clear();
        m_page = Page::Play;
        // A first install waits for the image check (its first row); an update rebuilds a game the player already has.
        if (NeedsInstall(*m_s) && DiscChecking(*m_s))
        {
            m_s->checkUsed = m_s->installAfterCheck = true;
            m_s->checkStep = { "check", "Checking the disc", SDL_GetTicks(), 0 };
            if (!m_s->discCheck.Running())
                m_s->discCheckWanted = true;
            return; // FinishDiscCheck goes on (ContinueAfterCheck)
        }
        ContinueInstall();
    }

    void App::ContinueInstall()
    {
        // StartInstall refuses while tools download; past a disc check, one may have started since: wait for it, as
        // its kit may serve this game too.
        if (KitDownloadBusy(*m_s))
        {
            m_s->kitWaiting = true;
            m_s->kitStep = { "kit", "Downloading the game tools", SDL_GetTicks(), 0 };
            return; // PollInstall goes on
        }
        if (KitNeedsFetch(*m_s))
        {
            if (const GameUpdate* pending = PendingUpdate(*m_s))
                m_config["update"]["kit_refetched"] = WantedKitTag(*m_s) + " " + m_s->game.id + " " + pending->version;
            StartKitDownload();
        }
        else
            StartInstaller();
    }

    void App::CancelInstall()
    {
#if defined(__ANDROID__)
        if (m_s->installPast.WaitingForApk())
        {
            androidapp::AbandonInstall(m_s->installPast.apkSession);
            androidapp::ForgetInstall(m_s->installPast.apkSession);
            m_s->installPast = {};
            m_s->installView = false;
            SetInstallState(m_s->installSha, nullptr);
            TaskStopped(Tr("Installation canceled"));
            return;
        }
#endif
        m_s->installer.Cancel();
        m_s->kitDownload.Cancel();
        if (m_s->installAfterCheck || m_s->kitWaiting || m_s->buildWaiting) // the check goes on for the Disc tab
        {
            m_s->installAfterCheck = m_s->kitWaiting = m_s->buildWaiting = m_s->checkUsed = m_s->installView = false;
            TaskStopped(Tr("Installation canceled"));
        }
    }

    // ---- Update all -----------------------------------------------------------------------------------------------------
    // The games that have an update are started BuildPlaces at a time, each as
    // UPDATE on its page would (StartInstall, with its own slot in place, the page the player is on left alone). The next
    // one starts when one has finished, built or not; a failure shows on that game's page as usual and the run goes on.
    // Never while tools download: the next game may need them. Cancel stops the running ones and the rest.

    int App::GamesToUpdate() const
    {
        int count = 0;
        for (const auto& slot : m_slots)
            count += UpdateAvailable(*slot) ? 1 : 0;
        return count;
    }

    void App::StartUpdateAll()
    {
        if (UpdatingAll() || DefenderNoticeFirst([this] { StartUpdateAll(); }))
            return;
        m_updateAll = {};
        for (const auto& slot : m_slots)
            if (UpdateAvailable(*slot) && !slot->installer.Running() && !slot->kitDownload.Running())
                m_updateAll.queue.push_back(slot->game.id);
        m_updateAll.total = int(m_updateAll.queue.size());
        PollUpdateAll();
    }

    void App::CancelUpdateAll()
    {
        m_updateAll.queue.clear();
        GameSlot* shown = m_s;
        for (const auto& slot : m_slots)
            if (std::find(m_updateAll.current.begin(), m_updateAll.current.end(), slot->game.id) !=
                m_updateAll.current.end())
            {
                m_s = slot.get();
                CancelInstall();
            }
        m_s = shown;
        // PollInstall sees the cancel and says so; the run ends when the games have stopped.
    }

    int App::BuildsRunning() const
    {
        int count = 0;
        for (const auto& slot : m_slots)
            count += (slot->installer.Running() ? 1 : 0) + (slot->hdJob.Running() ? 1 : 0) +
                     (slot->languagesJob.Running() ? 1 : 0);
        return count;
    }

    std::string App::BuildsSetting() const
    {
        const bool older = SettingGet(m_config, "update", "all_at_once") == "1"; // the switch before 0.10.2
        return SettingGet(m_config, "launcher", "builds_at_once", older ? "all" : "auto");
    }

    int App::BuildPlaces() const { return BuildsAtOnce(BuildsSetting(), ThisMachine()); }

    bool App::PlaysBesideBuilds() const
    {
        return PlayBesideBuilds(SettingGet(m_config, "launcher", "play_beside_builds", "auto"), ThisMachine());
    }

    bool App::MayRunBeside(const std::string& game) const
    {
        return PlaysBesideBuilds() && online::ReadGameOnline(m_config, game).mode == online::Mode::Solo;
    }

    bool App::GameLetsBuild() const { return m_session.Running().empty() || MayRunBeside(m_session.Running()); }

    const char* App::PlayBlocked(const GameSlot& game, bool online) const
    {
        const bool beside = !online && MayRunBeside(game.game.id);
        const char* reason = nullptr;
        for (const auto& slot : m_slots)
        {
            if (beside && slot.get() != &game)
                continue;
            if (slot->installer.Running())
                return Tr("Wait for the installation to finish");
            if (slot->hdJob.Running())
                reason = Tr("Wait for the HD textures to finish");
            else if (slot->languagesJob.Running())
                reason = Tr("Wait for the languages to finish");
        }
        return reason;
    }

    bool App::BuildMayStartNow() const
    {
        if (!GameLetsBuild() || m_session.Running() == m_s->game.id || RoomOpen() || BuildsRunning() >= BuildPlaces())
            return false;
        std::error_code error;
        if (BuildsRunning() > 0)
            if (const auto disk = std::filesystem::space(GamesFolder(), error);
                !error && !RoomForBuild(disk.available, BuildsRunning()))
                return false; // the one that runs may need what is left
        // After those that wait since earlier, but for the one whose game is running.
        const bool waits = WaitsItsTurn(*m_s);
        return std::none_of(m_slots.begin(), m_slots.end(), [&](const auto& slot) {
            return slot.get() != m_s && WaitsItsTurn(*slot) && m_session.Running() != slot->game.id &&
                   (!waits || slot->waitSince < m_s->waitSince);
        });
    }

    int App::BesideBuild() const
    {
        return BuildPlaces() == NoBuildLimit ? 0 : BuildsRunning() + (m_session.Running().empty() ? 0 : 1);
    }

    std::string App::WaitReason(const GameSlot& slot) const
    {
        const std::string& running = m_session.Running();
        if (!running.empty() && (running == slot.game.id || !GameLetsBuild()))
            return Tf("Starts when you quit {}", GameName(running, GameNameForm::Short));
        return RoomOpen() ? Tr("Starts when you leave the online room") : Tr("Waiting for another game to finish");
    }

    void App::PollUpdateAll()
    {
        if (!UpdatingAll())
            return;
        // Started and not ended: a build may wait for its image check, or for the tools another one downloads.
        auto busy = [](const GameSlot& slot) {
            return slot.installer.Running() || slot.kitDownload.Running() || slot.buildWaiting ||
                   slot.installAfterCheck || slot.kitWaiting;
        };
        for (auto it = m_updateAll.current.begin(); it != m_updateAll.current.end();)
        {
            GameSlot* slot = nullptr;
            for (const auto& opened : m_slots)
                if (opened->game.id == *it)
                    slot = opened.get();
            if (slot != nullptr && busy(*slot))
            {
                ++it;
                continue;
            }
            if (slot != nullptr && (UpdateAvailable(*slot) || !slot->kitError.empty()))
                m_updateAll.failed++; // stopped before it was built (failed or cancelled)
            it = m_updateAll.current.erase(it);
        }
        while (!m_updateAll.queue.empty())
        {
            const bool downloading =
                m_kitRepair.Running() ||
                std::any_of(m_slots.begin(), m_slots.end(), [](const auto& s) { return s->kitDownload.Running(); });
            if (downloading || int(m_updateAll.current.size()) >= BuildPlaces())
                return;
            const std::string id = m_updateAll.queue.front();
            m_updateAll.queue.erase(m_updateAll.queue.begin());
            GameSlot* slot = nullptr;
            for (const auto& opened : m_slots)
                if (std::string_view(opened->game.id) == id)
                    slot = opened.get();
            if (slot == nullptr || !UpdateAvailable(*slot) ||
                m_session.Running() == id) // a running game keeps its build
                continue;
            GameSlot* shown = m_s;
            const Page page = m_page;
            m_s = slot;
            SetActiveGame(id);
            StartInstall();
            const bool started = busy(*m_s);
            m_s = shown;
            SetActiveGame(m_s->game.id);
            m_page = page;
            if (started)
            {
                m_updateAll.current.push_back(id);
                m_updateAll.started++;
                continue;
            }
            m_updateAll.failed++;
        }
        if (!m_updateAll.current.empty())
            return;
        if (m_updateAll.total > 1)
            Toast(m_updateAll.failed == 0
                      ? Tr("All games are updated")
                      : Tf("Games updated: {} of {}", m_updateAll.total - m_updateAll.failed, m_updateAll.total),
                m_updateAll.failed != 0 ? ui::ToastKind::Error : ui::ToastKind::Success);
    }

    // No kit, or one that is older than the release wanted or can't build this game: the first step of the install fetches
    // the right one (docs/install.md).
    void App::StartKitDownload()
    {
        m_s->kitUsed = true;
        m_s->kitTag = WantedKitTag(*m_s);
        m_s->kitStep = { "kit", "Downloading the game tools", SDL_GetTicks(), 0 };
        m_s->kitDownload.Start(
            SettingGet(m_config, "update", "kit_repo", "mflr0/Arkeyan-Launcher"), m_s->kitTag, DownloadedKitsFolder());
    }

    void App::StartInstaller()
    {
        if (!BuildMayStartNow())
        {
            if (!WaitsItsTurn(*m_s))
                m_s->waitSince = SDL_GetTicks();
            m_s->buildWaiting = true; // PollInstall starts it when its turn comes
            m_s->waitStep = { "wait", "Waiting for another game to finish", SDL_GetTicks(), 0 };
            return;
        }
        m_s->buildWaiting = false;
        // A kit that lost a file (an antivirus, often) would fail the build in an unclear way: the file is named instead.
        if (!KitIntact())
        {
            m_s->installView = m_s->kitUsed = false;
            return;
        }
        const std::string languages = LanguagesToInstall();
        m_s->languagesAsked = !languages.empty();
        if (m_s->installer.Start(m_s->kit, m_s->discPath, GameInstallFolder(m_s->installSha),
                HdTexturesOffered() && HdTexturesWanted(*m_s) && m_s->kit && m_s->kit->hdTextures,
                GameDataFolder(m_s->game.id), BesideBuild(), UpdateFolder(), languages))
        {
            auto& section = m_config["install." + m_s->installSha];
            section["pid"] = std::to_string(m_s->installer.ProcessId());
            section["started"] = std::to_string(int64_t(std::time(nullptr)));
            SetInstallState(m_s->installSha, "running");
        }
    }

    InstallProgress App::InstallSnapshot(size_t logTail) { return InstallSnapshot(*m_s, logTail); }

    InstallProgress App::InstallSnapshot(GameSlot& slot, size_t logTail)
    {
        if (!slot.checkUsed)
            return InstallSnapshotAfterCheck(slot, logTail);
        if (slot.installAfterCheck || !slot.checkError.empty())
        {
            // Still reading the disc, or it found the image damaged: the check's row alone.
            InstallProgress progress;
            progress.steps.push_back(slot.checkStep);
            progress.state = slot.checkError.empty() ? InstallProgress::State::Running : InstallProgress::State::Failed;
            progress.error = slot.checkError;
            progress.done = slot.discCheck.Bytes() >> 20; // MB
            progress.total = slot.discCheck.Total() >> 20;
            return progress;
        }
        InstallProgress progress = InstallSnapshotAfterCheck(slot, logTail);
        progress.steps.insert(progress.steps.begin(), slot.checkStep);
        return progress;
    }

    InstallProgress App::InstallSnapshotAfterCheck(GameSlot& slot, size_t logTail)
    {
        if (slot.buildWaiting)
        {
            InstallProgress progress;
            if (slot.kitUsed)
                progress.steps.push_back(slot.kitStep);
            progress.steps.push_back(slot.waitStep);
            progress.state = InstallProgress::State::Running;
            progress.action = WaitReason(slot);
            return progress;
        }
        if (slot.kitWaiting)
        {
            InstallProgress progress;
            progress.steps.push_back(slot.kitStep);
            progress.state = InstallProgress::State::Running;
            return progress;
        }
        if (slot.kitUsed)
        {
            KitDownloader::Snapshot_ kit = slot.kitDownload.Snapshot();
            using Kit = KitDownloader::State;
            InstallProgress progress;
            progress.steps.push_back(slot.kitStep);
            if (!slot.kitError.empty() || kit.state != Kit::Done)
            {
                progress.state = !slot.kitError.empty() || kit.state == Kit::Failed ? InstallProgress::State::Failed
                                 : kit.state == Kit::Cancelled                      ? InstallProgress::State::Cancelled
                                                                                    : InstallProgress::State::Running;
                progress.error = !slot.kitError.empty() ? slot.kitError : kit.error;
                progress.done = kit.done >> 20; // MB
                progress.total = kit.total >> 20;
                return progress;
            }
            // Downloaded: the kit's step, done, then Arkeyan-Builder's.
            progress = slot.installer.Snapshot(logTail);
            progress.steps.insert(progress.steps.begin(), slot.kitStep);
            return progress;
        }
        if (slot.installPast.state == InstallProgress::State::Idle)
            return slot.installer.Snapshot(logTail);
        InstallProgress progress = slot.installPast;
        size_t first = progress.log.size() - std::min(logTail, progress.log.size());
        progress.log.erase(progress.log.begin(), progress.log.begin() + ptrdiff_t(first));
        return progress;
    }

    void App::PollInstall()
    {
#if defined(__ANDROID__)
        InstallProgress& previous = m_s->installPast;
        if (previous.WaitingForApk() && SDL_GetTicks() >= m_s->installPastCheck)
        {
            m_s->installPastCheck = SDL_GetTicks() + 200;
            std::string message;
            const auto result = androidapp::InstallStatus(previous.apkSession, message);
            if (result != androidapp::Install::Waiting)
            {
                const int session = previous.apkSession;
                const auto folder = GameDataFolder(m_s->game.id);
                std::error_code error;
                if (result == androidapp::Install::Installed &&
                    std::filesystem::is_regular_file(datadir::FromText(previous.pendingApk), error))
                {
                    const std::string confirmed = "@apk-installed " + previous.pendingApk;
                    std::ofstream log(folder / "install.log", std::ios::app | std::ios::binary);
                    log << confirmed << std::endl;
                    previous.Apply(confirmed, 0);
                    previous.state = InstallProgress::State::Done;
                    if (log)
                        androidapp::ForgetInstall(session);
                }
                else
                {
                    previous.state = InstallProgress::State::Interrupted;
                    if (result == androidapp::Install::Refused || result == androidapp::Install::Failed)
                    {
                        previous.state = InstallProgress::State::Failed;
                        previous.error =
                            result == androidapp::Install::Refused
                                ? Tr("Android didn't install the game. Install it again and allow the install to play.")
                                : Tf("Android couldn't install the game: {}", message);
                        std::ofstream log(folder / "install.log", std::ios::app | std::ios::binary);
                        log << "@error " << previous.error << std::endl;
                        if (log)
                            androidapp::ForgetInstall(session);
                        SetInstallState(m_s->installSha, "failed");
                    }
                    else
                    {
                        androidapp::AbandonInstall(session);
                        androidapp::ForgetInstall(session);
                    }
                }
            }
        }
#endif
        // A builder left running by an earlier launcher: wait for it to stop before offering to resume.
        if (m_s->installPastPid != 0 && SDL_GetTicks() >= m_s->installPastCheck)
        {
            m_s->installPastCheck = SDL_GetTicks() + 1000;
            if (!PlatformProcessAlive(m_s->installPastPid))
                m_s->installPastPid = 0;
        }
        if (m_s->buildWaiting)
        {
            if (BuildMayStartNow())
                StartInstaller();
            return;
        }
        if (m_s->kitWaiting)
        {
            if (!KitDownloadBusy(*m_s))
            {
                m_s->kitWaiting = false;
                RefreshInstall(); // the kit just downloaded may build this game too
                ContinueInstall();
            }
            return;
        }
        if (m_s->kitUsed && m_s->kitError.empty() && m_s->installView && !m_s->installer.Running() &&
            m_s->kitStep.endedAt == 0)
        {
            KitDownloader::Snapshot_ kit = m_s->kitDownload.Snapshot();
            if (kit.state == KitDownloader::State::Done)
            {
                m_s->kitStep.endedAt = SDL_GetTicks();
                Set("update", "kit_tag", kit.tag);
                Set("update", "kit_fetched", m_s->kitTag);
                RefreshInstall();
                if (m_s->kit && m_s->kit->Builds(m_s->game.id))
                {
                    m_s->installKitVersion = m_s->kit->version;
                    StartInstaller();
                }
                else
                {
                    m_s->kitError = m_s->kit ? Tf("These game tools can't build {}", m_s->game.name)
                                             : Tr("The game tools are incomplete.");
                    InstallFailed();
                }
            }
            else if (kit.state == KitDownloader::State::Cancelled)
            {
                m_s->installView = m_s->kitUsed = false;
                TaskStopped(Tr("Installation canceled"));
            }
            else if (kit.state == KitDownloader::State::Failed)
            {
                m_s->kitStep.endedAt = SDL_GetTicks();
                InstallFailed();
            }
            return;
        }
        const bool recovered = m_s->installPast.state == InstallProgress::State::Done;
        if (!m_s->installView || m_s->installer.Running() ||
            (!recovered && m_s->installPast.state != InstallProgress::State::Idle))
            return;
        InstallProgress progress = recovered ? std::exchange(m_s->installPast, {}) : m_s->installer.Snapshot();
        if (progress.state == InstallProgress::State::Done)
        {
            if (recovered)
            {
                const auto folder = GameDataFolder(m_s->game.id);
                CleanAfterInstall(GameInstallFolder(m_s->installSha), folder);
                MarkGameLayout(folder);
            }
            // The version built: what the kit says, else (a kit that does not) what the release published for the game.
            std::string version = m_s->kit ? m_s->kit->GameVersion(m_s->game.id) : std::string();
            if (const GameUpdate* pending = PendingUpdate(*m_s); version.empty() && pending != nullptr)
                version = pending->version;
            RecordInstalledGame(m_config, m_s->installSha, progress.runtime, m_s->installKitVersion, version);
            // A build that reads the games folder: a later move takes its HD textures and game data along.
            if (m_s->kit && m_s->kit->gamesFolder)
                m_config["install." + m_s->installSha]["games_folder"] = "1";
            if (m_s->kit && m_s->kit->languages)
                m_config["install." + m_s->installSha]["languages"] = "1";
            SetInstallState(m_s->installSha, nullptr);
            if (!AnyInstalling() && !AnyHdTextures() &&
                !AnyLanguagesJob()) // else the older kits go after a later install
                RemoveOlderKits(m_s->installer.KitFolder());
            // What the install wrote, for the file check at the next starts.
            m_integrity.WriteGameList(GameInstallFolder(m_s->installSha), datadir::FromText(progress.runtime));
            std::erase_if(m_findings, [&](const IntegrityFinding& finding) { return finding.id == m_s->game.id; });
            const char* const done = Tr(m_s->installed.runtime.empty() ? N_("Installed") : N_("Updated"));
            if (progress.moviesIncomplete)
            {
                KeepResult(TaskKind::Install, done, false);
                Toast(Tf("{} is installed, but some movies or loading screens may show black. Reinstall it from its "
                         "settings to try again.",
                          m_s->game.name),
                    ui::ToastKind::Warning);
            }
            else
                TaskEnded(TaskKind::Install, done, false);
            if (JapaneseOnly(m_s->game))
            {
                RefreshAddedLanguages();
                if (m_s->languagesAsked && !LanguagesAdded())
                {
                    Set(m_s->game.id, "languages_disc", "");
                    KeepResult(TaskKind::Languages, Tr("The languages weren't added."), true);
                    Toast(Tr("The game is installed, but the languages weren't added. Try again in its settings."),
                        ui::ToastKind::Error);
                }
            }
            m_s->installView = false;
            RefreshInstall();
        }
        else if (progress.state == InstallProgress::State::Cancelled)
        {
            SetInstallState(m_s->installSha, nullptr);
            m_s->installView = false;
            TaskStopped(Tr("Installation canceled"));
            CleanLanguages();
        }
        else if (progress.state == InstallProgress::State::Failed &&
                 SettingGet(m_config, "install." + m_s->installSha, "state") != "failed")
        {
            SetInstallState(m_s->installSha, "failed");
            CleanLanguages();
            InstallFailed();
        }
    }

    // Its page says why, with what to do; from anywhere else, a message.
    void App::InstallFailed()
    {
        const char* const text = Tr(m_s->installed.runtime.empty() ? N_("Install failed") : N_("Update failed"));
        if (m_page == Page::Play && m_shown == m_s)
            KeepResult(TaskKind::Install, text, true);
        else
            TaskEnded(TaskKind::Install, text, true);
    }

    // The progress card: a checklist of Arkeyan-Builder's steps (waiting, running with a spinner, done with a tick and its time,
    // failed), the overall bar and the time left, the current action on one line, the log behind "Show details".
    void App::DrawInstall(ImVec2 at, ImVec2 size)
    {
        InstallProgress progress = InstallSnapshot(m_s->installLog ? 600 : 0);
        uint64_t now = SDL_GetTicks();
        InstallChecklist list = MakeInstallChecklist(progress, now, m_s->game.id);

        const float bottom = at.y + size.y;
        const float top = at.y;
        ImGui::SetCursorScreenPos(at);
        ImGui::SetNextWindowPos(ImVec2(at.x, bottom), ImGuiCond_Always, ImVec2(0, 1));
        ImGui::SetNextWindowSizeConstraints(ImVec2(size.x, 0), size);
        BeginCard("##install", ImVec2(size.x, 0), ImGuiChildFlags_AutoResizeY);
        at = ImGui::GetWindowPos();
        m_drawn["install-card-anchored"] = at.y >= top && at.y + ImGui::GetWindowHeight() == bottom ? "yes" : "no";
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ui::space::S, ui::space::XS));
        const float width = ImGui::GetContentRegionAvail().x;
        const float left = ImGui::GetCursorScreenPos().x;

        DrawInstallTitle(progress, left, width);

        DrawInstallProgress(list, progress.state == InstallProgress::State::Running, width);

        DrawInstallChecklist(list, progress, left, width);

        DrawInstallMessage(list, progress, width);

        std::vector<InstallAction> actions;
        const float buttonsH = PrepareInstallActions(actions, progress, width);

        DrawInstallLog(progress, at, size, width, buttonsH);

        DrawInstallActions(progress, actions, ImVec2(left, at.y), size, width, buttonsH);
        ImGui::PopStyleVar();
        EndCard();
    }

    void App::DrawInstallTitle(const InstallProgress& progress, float left, float width)
    {
        using State = InstallProgress::State;
        const bool failed = progress.state == State::Failed;
        const bool interrupted = progress.state == State::Interrupted;
        const bool finished = progress.state == State::Done;
        // Title, and once stopped a close button on its right. The percentage is the bar's, said once.
        const char* title = finished ? Tr("Game installed: press PLAY")
                            : failed ? Tr("INSTALLATION STOPPED")
                            : interrupted
                                ? Tr("INSTALLATION INTERRUPTED")
                                : Tr(m_s->installed.runtime.empty()
                                          ? N_("INSTALLING THE GAME")
                                          : N_("UPDATING THE GAME")); // a built game being rebuilt is an update
        const ImVec2 titleAt = ImGui::GetCursorScreenPos();
        ui::Text(ui::TextStyle::Title, title, failed ? ui::color::Danger : ui::color::Ink,
            width - (failed || interrupted ? ui::height::Normal + ui::space::S : 0));
        const float titleBottom = ImGui::GetCursorPosY();
        if (failed || interrupted)
        {
            const float closeSize = ui::HeightOf(ui::Size::Normal);
            ImGui::SetCursorScreenPos(
                ImVec2(left + width - closeSize, titleAt.y + ui::CapMiddle(ui::TextStyle::Title) - closeSize / 2));
            if (ui::IconButton("##closeinstall", ui::Icon::Cross, Tr("Close")))
            {
                m_s->installView = m_s->kitUsed = false;
                SetInstallState(m_s->installSha, nullptr);
                m_s->installPast = {};
            }
            ImGui::SetCursorPosY(titleBottom);
        }
    }

    void App::DrawInstallProgress(const InstallChecklist& list, bool running, float width)
    {
        // The weighted percentage is the one progress statement. Steps have very different costs.
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        ui::ProgressBar(list.overall, -1, true);
        std::string times;
        if (list.elapsedMs > 0)
            times = Tf("{} elapsed", InstallDuration(list.elapsedMs));
        if (running)
        {
            const std::string remaining = InstallTimeLeft(list.etaMs);
            if (!remaining.empty())
                times += (times.empty() ? "" : " · ") + remaining;
        }
        if (!times.empty())
            ui::Text(ui::TextStyle::Caption, times.c_str(), ui::color::InkSoft, width);
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
    }

    void App::DrawInstallStep(const InstallChecklist::Row& row, bool current, bool running, float left, float width)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        using RowState = InstallChecklist::RowState;
        const float iconSize = ui::icon::Small;
        const float rowH = ui::SizeOf(ui::TextStyle::Body) + ui::space::XS;
        const float textX = iconSize + ui::space::S;
        const ImVec2 rowAt = ImGui::GetCursorScreenPos();
        DrawInstallRowIcon(draw, current && running ? RowState::Running : row.state,
            ImVec2(rowAt.x + iconSize / 2, rowAt.y + ui::CapMiddle(ui::TextStyle::Body)), iconSize);
        ImGui::SetCursorScreenPos(ImVec2(rowAt.x + textX, rowAt.y));
        unsigned ink = row.state == RowState::Waiting  ? ui::color::Dim
                       : row.state == RowState::Failed ? ui::color::Danger
                       : current                       ? ui::color::Ink
                                                       : ui::color::InkSoft;
        const bool hasTime = (current && running) || (row.state == RowState::Done && row.timed && row.ms >= 1000);
        const float timeSpace =
            hasTime ? ui::TextSize(ui::TextStyle::Caption, InstallDuration(row.ms).c_str()).x + ui::space::S : 0;
        ui::Text(ui::TextStyle::Body, row.title.c_str(), ink, width - textX - timeSpace, current);
        const float titleHeight = ImGui::GetItemRectSize().y;
        const float titleW = ImGui::GetItemRectSize().x;

        // Its time on the right: the running time, or how long a done step took.
        std::string time;
        if (current && running)
            time = InstallDuration(row.ms);
        else if (row.state == RowState::Done && row.timed && row.ms >= 1000)
            time = InstallDuration(row.ms);
        float timeW = 0;
        if (!time.empty())
        {
            ui::PushText(ui::TextStyle::Caption);
            timeW = ImGui::CalcTextSize(time.c_str()).x;
            ui::DrawText(draw, ImVec2(left + width - timeW, rowAt.y + (rowH - ImGui::GetFontSize()) / 2 - 1),
                ui::Col(current ? ui::color::Ink : ui::color::Dim), time.c_str());
            ui::PopText();
        }
        // The running step's own bar, between its title and its time, with its count.
        if (current && running && row.fraction >= 0)
        {
            const std::string count = fmt::format("{} / {}", row.done, row.total);
            const float countW = ui::TextSize(ui::TextStyle::Caption, count.c_str()).x;
            const float barLeft = rowAt.x + textX + std::max(titleW + ui::space::M, width * 0.42f);
            const float barW = left + width - timeW - ui::space::M - countW - ui::space::S - barLeft;
            if (barW > 2 * ui::space::XXL)
            {
                ImGui::SetCursorScreenPos(ImVec2(barLeft, rowAt.y + (rowH - ui::space::XS) / 2 - 1));
                ui::ProgressBar(row.fraction, barW);
                ui::PushText(ui::TextStyle::Caption);
                ui::DrawText(draw,
                    ImVec2(barLeft + barW + ui::space::S, rowAt.y + (rowH - ImGui::GetFontSize()) / 2 - 1),
                    ui::Col(ui::color::InkSoft), count.c_str());
                ui::PopText();
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(rowAt.x, rowAt.y + std::max(rowH, titleHeight + ui::space::XS)));
    }

    void App::DrawInstallChecklist(
        const InstallChecklist& list, const InstallProgress& progress, float left, float width)
    {
        using State = InstallProgress::State;
        const bool running = progress.state == State::Running;
        const bool failed = progress.state == State::Failed;
        const bool interrupted = progress.state == State::Interrupted;
        using RowState = InstallChecklist::RowState;
        // The checklist. With the details open, only the current step: the log takes the room.
        // Once stopped, the steps done fold into one line, to leave room for the message.
        const float iconSize = ui::icon::Small;
        const float rowH = ui::SizeOf(ui::TextStyle::Body) + ui::space::XS;
        bool fold = (failed || interrupted) && list.current > 0;
        const float textX = iconSize + ui::space::S;
        if (fold && !m_s->installLog)
        {
            const ImVec2 rowAt = ImGui::GetCursorScreenPos();
            DrawInstallRowIcon(ImGui::GetWindowDrawList(), RowState::Done,
                ImVec2(rowAt.x + iconSize / 2, rowAt.y + ui::CapMiddle(ui::TextStyle::Body)), iconSize);
            ImGui::SetCursorScreenPos(ImVec2(rowAt.x + textX, rowAt.y));
            ui::Text(ui::TextStyle::Body, Tr("Completed steps"), ui::color::InkSoft, -1);
            ImGui::SetCursorScreenPos(ImVec2(rowAt.x, rowAt.y + rowH));
        }
        for (size_t i = 0; i < list.rows.size(); i++)
        {
            const InstallChecklist::Row& row = list.rows[i];
            bool current = int(i) == list.current;
            if (((failed || interrupted) && list.current < 0) || ((m_s->installLog || fold) && !current))
                continue;
            DrawInstallStep(row, current, running, left, width);
        }
    }

    void App::DrawInstallMessage(const InstallChecklist& list, const InstallProgress& progress, float width)
    {
        using State = InstallProgress::State;
        const bool running = progress.state == State::Running;
        const bool failed = progress.state == State::Failed;
        const bool interrupted = progress.state == State::Interrupted;
        // Under the steps: what Arkeyan-Builder does now (one line that replaces itself), or why it stopped.
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        if (running)
        {
            ui::PushText(ui::TextStyle::Caption);
            const std::string action = ui::Ellipsize(list.action.c_str(), width);
            ui::PopText();
            ui::Text(ui::TextStyle::Caption, action.c_str(), ui::color::InkSoft, -1);
        }
        else if (failed)
        {
            const std::string headline = InstallFailureHeadline(list, progress, m_s->game.id);
            ui::Text(ui::TextStyle::Label, headline.c_str(), ui::color::Ink, 0, true);
            if (MissingMetalToolchain(progress))
            {
                // Xcode 26 downloads it apart: the steps, and the command to paste (issue #67).
                ui::Text(
                    ui::TextStyle::Caption, Tr("1. Open Terminal (Applications > Utilities)."), ui::color::InkSoft);
                ui::Text(ui::TextStyle::Caption, Tr("2. Paste the command and press Return:"), ui::color::InkSoft);
                ui::Text(ui::TextStyle::Caption, MetalToolchainCommand, ui::color::Ink);
                ui::Text(ui::TextStyle::Caption,
                    Tr("3. Wait until it says it's done (a few minutes, about 700 MB), then press Retry."),
                    ui::color::InkSoft);
                if (ui::Button(Tr("Copy command"), { .kind = ui::ButtonKind::Secondary, .size = ui::Size::Small }))
                {
                    SDL_SetClipboardText(MetalToolchainCommand);
                    Toast(Tr("Command copied"), ui::ToastKind::Success);
                }
            }
            else
            {
                if (!progress.error.empty() && progress.error != headline)
                    ui::Text(ui::TextStyle::Caption, progress.error.c_str(), ui::color::InkSoft);
                ui::Text(ui::TextStyle::Caption,
                    UnsupportedVersion(progress)
                        ? Tr("You can ask for it on GitHub, with a file the launcher makes from your disc.")
                    : list.current < 0 ? Tr("Retry to start the installation.")
                                       : Tr("Retry to continue from this step."),
                    ui::color::InkSoft);
            }
        }
        else if (interrupted)
            ui::Text(ui::TextStyle::Body,
                m_s->installPastPid != 0
                    ? Tr("The earlier install is still stopping. Resume in a moment.")
                    : Tr("Arkeyan Launcher closed during the install. Resume to continue from this step."),
                ui::color::InkSoft);
    }

    float App::PrepareInstallActions(std::vector<InstallAction>& actions, const InstallProgress& progress, float width)
    {
        using State = InstallProgress::State;
        const bool running = progress.state == State::Running;
        const bool failed = progress.state == State::Failed;
        const bool interrupted = progress.state == State::Interrupted;
        if (failed || interrupted)
        {
            if (UnsupportedVersion(progress))
                actions.push_back({ AskEditionLabel(),
                    { .kind = ui::ButtonKind::Primary, .loading = m_s->editionJob.Running() }, {} });
            else
                actions.push_back({ failed ? Tr("Retry") : Tr("Resume"),
                    { .kind = ui::ButtonKind::Primary, .disabled = m_s->installPastPid != 0 }, {} });
            actions.push_back({ Tr("Copy log"), {}, {} });
            actions.push_back({ Tr("Logs"), { .icon = ui::Icon::Folder, .tooltip = Tr("Open logs folder") }, {} });
        }
        actions.push_back({ m_s->installLog ? Tr("Hide details") : Tr("Show details"),
            { .kind = failed || interrupted ? ui::ButtonKind::Ghost : ui::ButtonKind::Secondary }, {} });
        if (running)
            actions.push_back({ Tr("Cancel"), {}, {} });
        float actionX = 0, actionY = 0;
        for (size_t i = 0; i < actions.size(); i++)
        {
            InstallAction& action = actions[i];
            const float w = ui::ButtonWidth(action.label.c_str(), action.options);
            // A ghost label keeps a neighbouring button on its row, so its inset never reads as a new left edge.
            const float together =
                i + 2 == actions.size() && actions.back().options.kind == ui::ButtonKind::Ghost
                    ? w + ui::space::S + ui::ButtonWidth(actions.back().label.c_str(), actions.back().options)
                    : w;
            if (actionX > 0 && actionX + together > width)
            {
                actionX = 0;
                actionY += ui::height::Normal + ui::space::XS;
            }
            action.offset = ImVec2(actionX, actionY);
            actionX += w + ui::space::S;
        }
        return actionY + ui::height::Normal;
    }

    void App::DrawInstallLog(const InstallProgress& progress, ImVec2 at, ImVec2 size, float width, float buttonsH)
    {
        // The log follows its content, capped by the space available after reserving every row of actions.
        if (m_s->installLog)
        {
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            const float room = size.y - (ImGui::GetCursorScreenPos().y - at.y) - buttonsH - ui::space::M -
                               ui::space::XXS - ui::space::L;
            float logH = room;
            ImFont* mono = ui::Ctx().fonts.mono;
            const float monoSize = ui::SizeOf(ui::TextStyle::Caption);
            {
                // Short logs take only their lines and padding. Long logs use all the space up to the page margin.
                ImGui::PushFont(mono, monoSize);
                const float step = ImGui::GetTextLineHeight();
                const float logPadding = 2 * (ui::space::S + ImGui::GetStyle().ChildBorderSize);
                float lines = progress.logLines > progress.log.size() ? 1.0f : 0.0f;
                const float logWidth = width - 2 * ui::space::S - ImGui::GetStyle().ScrollbarSize;
                for (const std::string& line : progress.log)
                    lines += std::max(
                        1.0f, std::ceil(ImGui::CalcTextSize(line.c_str(), nullptr, false, logWidth).y / monoSize));
                ImGui::PopFont();
                const float contentH = lines * step + logPadding;
                logH = std::max(logPadding + step, std::min(logH, contentH));
            }
            ImGui::PushStyleColor(ImGuiCol_ChildBg, Rgb(ui::color::Inset));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui::radius::Control);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::space::S, ui::space::S));
            ImGui::BeginChild(
                "##installlog", ImVec2(0, logH), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PushTextWrapPos(
                0.0f); // the kit's lines are long and not ours: they wrap inside the box, nothing scrolls sideways
            ImGuiStorage* logState = ImGui::GetStateStorage();
            const ImGuiID scrollKey = ImGui::GetID("##previous-log-bottom");
            const float previousBottom = logState->GetFloat(scrollKey, 0);
            const bool atBottom = ImGui::IsWindowAppearing() || ImGui::GetScrollY() >= previousBottom - ui::space::XXS;
            m_drawn["install-log-follow"] =
                ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - ui::space::XXS ? "yes" : "no";
            ImGui::PushFont(mono, monoSize);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
            if (progress.logLines > progress.log.size())
                ImGui::TextColored(ImColor(Rgb(ui::color::Dim)), "%s",
                    Tf("({} earlier lines in Copy log)", progress.logLines - progress.log.size()).c_str());
            for (const std::string& line : progress.log)
            {
                bool error = line.starts_with("error") || line.find(": error") != std::string::npos;
                bool heading = line.starts_with("== ");
                ImGui::TextColored(ImColor(Rgb(error     ? ui::color::Danger
                                               : heading ? ui::color::Ink
                                                         : ui::color::InkSoft)),
                    "%s", line.c_str());
            }
            ImGui::PopTextWrapPos();
            ImGui::PopStyleVar();
            ImGui::PopFont();
            logState->SetFloat(scrollKey, ImGui::GetScrollMaxY());
            if (atBottom)
                ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor();
        }
    }

    void App::DrawInstallActions(const InstallProgress& progress, const std::vector<InstallAction>& actions, ImVec2 at,
        ImVec2 size, float width, float buttonsH)
    {
        using State = InstallProgress::State;
        const bool running = progress.state == State::Running;
        const bool failed = progress.state == State::Failed;
        const bool interrupted = progress.state == State::Interrupted;
        const float left = at.x;
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        const ImVec2 buttonsAt = ImGui::GetCursorScreenPos();
        m_drawn["install-actions-fit"] = "yes";
        for (size_t i = 0; i < actions.size(); i++)
        {
            const InstallAction& action = actions[i];
            ImGui::SetCursorScreenPos(ImVec2(left + action.offset.x, buttonsAt.y + action.offset.y));
            const bool hit = ui::Button(action.label.c_str(), action.options);
            if (!action.options.disabled)
                TakeFocus(FocusTo::Page);
            const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
            if (min.x < left || max.x > left + width ||
                max.y > at.y + std::min(size.y, ImGui::GetWindowHeight()) - ui::space::L)
                m_drawn["install-actions-fit"] = "no";
            if (!hit)
                continue;
            if ((failed || interrupted) && i == 0)
                UnsupportedVersion(progress) ? AskEdition() : StartInstall();
            else if ((failed || interrupted) && i == 1)
            {
                std::string text;
                if (m_s->installPast.state == State::Idle)
                    text = m_s->installer.FullLog();
                if (m_s->kitUsed && !progress.error.empty())
                    text += progress.error + "\n";
                for (const std::string& line : m_s->installPast.log)
                    text += line + "\n";
                SDL_SetClipboardText(text.c_str());
                Toast(Tr("Log copied"), ui::ToastKind::Success);
            }
            else if ((failed || interrupted) && i == 2)
            {
                if (!OpenFolder(GameDataFolder(m_s->game.id))) // the install's logs
                    Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
            }
            else if (running && i == actions.size() - 1)
                CancelInstall();
            else
                m_s->installLog = !m_s->installLog;
        }
        ImGui::SetCursorScreenPos(ImVec2(left, buttonsAt.y + buttonsH));
    }

    // The install screens (ARKEYAN_LAUNCHER_TEST_INSTALL, with ARKEYAN_LAUNCHER_KIT set to <build>/fake-kit): the Install button, the
    // progress card early and during the compile, with its log, a failure, a retry that succeeds, Game data, and an
    // install read back after a restart.
    void App::TestInstallScript(uint64_t now)
    {
        // Deterministic display fixtures: no disc, installer or figure writes. The real install script below still
        // exercises the fake kit; these also cover a first install and an interrupted update with a playable build.
        const char* mode = LauncherEnv("ARKEYAN_LAUNCHER_TEST_INSTALL");
        if (mode != nullptr && std::string_view(mode) == "layout")
        {
            using State = InstallProgress::State;
            struct Fixture
            {
                const char* name;
                State state;
                bool details = false, built = false;
            };
            static const Fixture fixtures[] = { { "10-install", State::Idle }, { "11-installing", State::Running },
                { "12-install-checklist", State::Running }, { "13-install-details", State::Running, true },
                { "14-install-failed", State::Failed }, { "15-installed", State::Idle, false, true },
                { "16-game-data", State::Idle, false, true },
                { "17-install-interrupted", State::Interrupted, false, true },
                { "18-first-interrupted", State::Interrupted }, { "19-failed-details", State::Failed, true },
                { "20-interrupted-details", State::Interrupted, true, true }, { "21-tools", State::Running },
                { "22-starting", State::Running }, { "23-finished", State::Done, true, true },
                { "24-start-failed", State::Failed }, { "25-long-log", State::Interrupted, true, true },
                { "26-play-without-update", State::Idle, false, true }, { "control-home", State::Idle, false, true },
                { "control-game", State::Idle, false, true }, { "control-update", State::Idle, false, true },
                { "control-settings", State::Idle, false, true } };
            static int settledFrames = 0;
            if (m_testBegan != 0)
            {
                // The page's content rises into place after a page change: measure it at rest.
                const bool risen = m_pageShownAt == 0 || SDL_GetTicks() - m_pageShownAt >= uint64_t(ui::motion::Normal);
                if (++settledFrames < 6 || now < m_testBegan || !risen)
                    return;
                const Fixture& previous = fixtures[m_testStep - 1];
                Screenshot(previous.name);
                if (m_page == Page::Play)
                {
                    fprintf(stderr, "install anchors: %s controller=%s portal=%s panel=%s\n", previous.name,
                        m_drawn["install-controller-rect"].c_str(), m_drawn["install-portal-rect"].c_str(),
                        m_drawn["install-panel-rect"].c_str());
                    if (previous.state != State::Idle && m_drawn["install-card-anchored"] != "yes")
                    {
                        fprintf(stderr,
                            "FAIL install card: %s must end above the pills and stay below the top margin\n",
                            previous.name);
                        m_testFailures++;
                    }
                }
                if (previous.state != State::Idle && m_drawn["install-actions-fit"] != "yes")
                {
                    fprintf(stderr, "FAIL install actions: %s (%s) exceed card padding\n", previous.name,
                        i18n::Current().c_str());
                    m_testFailures++;
                }
                else if (previous.state == State::Failed || previous.state == State::Interrupted)
                    fprintf(stderr, "install actions fit: %s (%s)\n", previous.name, i18n::Current().c_str());
                if (std::string_view(previous.name) == "25-long-log" && m_drawn["install-log-follow"] != "yes")
                {
                    fprintf(stderr, "FAIL install log: new details follow the last line\n");
                    m_testFailures++;
                }
            }
            if (m_testStep >= int(std::size(fixtures)))
            {
                m_running = false;
                return;
            }
            if (m_testStep > 0 && std::string_view(fixtures[m_testStep - 1].name) == "26-play-without-update")
            {
                const bool playable = !m_s->installView && m_s->skipUpdate && SlotStatus(m_s).button == Tr("PLAY");
                fprintf(stderr, "%s\n",
                    playable ? "install play: ready without updating"
                             : "FAIL install play: stopped card still blocks PLAY");
                if (!playable)
                    m_testFailures++;
            }
            const Fixture& fixture = fixtures[m_testStep];
            const std::string_view name = fixture.name;
            if (m_testStep == 0)
                SelectGame(*FindGame("giants"));
            m_s->disc = DiscState::Ready;
            m_s->check.status = GameSourceStatus::Ok;
            m_s->check.xexSha256 = "install-card-fixture";
            m_s->installSha = m_s->check.xexSha256;
            m_s->discPath = (GameDataFolder(m_s->game.id) / "disc.iso").string();
            m_s->installed = fixture.built ? InstalledGame{ "fixture-runtime", "0.7.1", "0.8.1" } : InstalledGame{};
            if (fixture.state == State::Done)
                m_s->installed.gameVersion = "0.8.4";
            m_gameUpdates = fixture.built && (fixture.state == State::Interrupted || name == "control-update")
                                ? std::vector<GameUpdate>{ { "giants", "0.8.4", "v0.7.1" } }
                                : std::vector<GameUpdate>{};
            m_s->skipUpdate = false;
            m_testPlayWithout = false;
            m_s->installView = fixture.state != State::Idle;
            m_s->installLog = fixture.details;
            m_s->installPast = {};
            m_s->installPast.state = fixture.state;
            if (name != "22-starting" && name != "24-start-failed")
            {
                for (const char* step : { "toolchain", "disc", "recompile", "shaders" })
                    m_s->installPast.steps.push_back({ step, step, 0, 0 });
                m_s->installPast.done = 201;
                m_s->installPast.total = 1118;
            }
            if (name == "21-tools")
                m_s->installPast.steps = { { "kit", "Downloading the game tools", 0, 0 } };
            if (fixture.state == State::Failed)
                m_s->installPast.error = "The compiler stopped before the game was built.";
            if (name == "24-start-failed")
            {
                m_s->installPast.startFailed = true;
                m_s->installPast.error = Tr("The game tools are incomplete.");
            }
            m_s->installPast.action = name == "21-tools"      ? Tr("Downloading the game tools")
                                      : name == "22-starting" ? Tr("Starting the installer")
                                                              : "Preparing the next group of shaders";
            m_s->installPast.log = { "== Translating the shaders", "Preparing the next group of shaders",
                "201 / 1118" };
            if (name == "25-long-log")
                for (int i = 0; i < 100; i++)
                    m_s->installPast.log.push_back(fmt::format("Preparing the next group of shader objects: {}", i));
            m_s->installPast.logLines = m_s->installPast.log.size();
            if (name == "26-play-without-update")
            {
                m_s->installView = true;
                m_s->installPast.state = State::Interrupted;
                m_gameUpdates = { { "giants", "0.8.4", "v0.7.1" } };
                m_testPlayWithout = true;
            }
            m_quitPrompt = false;
            m_toasts.Clear();
            m_page = name == "16-game-data"       ? Page::GameSettings
                     : name == "control-home"     ? Page::Home
                     : name == "control-settings" ? Page::Settings
                                                  : Page::Play;
            ShowGameTab(GameTab::Manage, GameSection::Repair);
            m_testStep++;
            settledFrames = 0;
            m_testBegan = now + 200;
            return;
        }
        InstallProgress progress = m_s->installer.Snapshot();
        if (m_testReal)
        {
            // The real kit: INSTALL, then a screenshot every few minutes until it ends (and PLAY with ARKEYAN_LAUNCHER_TEST_PLAY).
            const char* every = LauncherEnv("ARKEYAN_LAUNCHER_TEST_EVERY");
            uint64_t interval = (every != nullptr ? uint64_t(std::atoi(every)) : 120) * 1000;
            if (m_testStep == 0)
            {
                m_page = Page::Play;
                if (m_s->disc == DiscState::None && !m_testDrop.empty())
                    StartVerify(m_testDrop);
                if (m_s->disc == DiscState::Ready)
                    StartInstall();
                // ARKEYAN_LAUNCHER_TEST_DEFENDER, ARKEYAN_LAUNCHER_TEST_GPU: the dialog's shot
                if (m_s->installView || m_defenderNoticeOpen || m_gpuWarningOpen)
                    m_testAt = now + 3000;
            }
            else if (m_s->installer.Running() || m_s->installView)
                m_testAt = now + (m_s->installer.Running() ? interval : 2000);
            else if (m_testStep < 1000)
            {
                m_testStep = 1000; // after the last shot
                m_testAt = now + 1500;
            }
            else
            {
                // ARKEYAN_LAUNCHER_TEST_PLAY: then PLAY, as the button does, once the game is built.
                if (LauncherEnv("ARKEYAN_LAUNCHER_TEST_PLAY") != nullptr && m_s->disc == DiscState::Ready &&
                    !NeedsInstall())
                {
                    m_s->chosen = m_s->discPath;
                    m_s->chosenRuntime = m_s->installed.runtime;
                    UnsetGameVariable("ARKEYAN_LAUNCHER_SHOTS"); // else the game runs its own shots
                }
                m_running = false;
            }
            return;
        }
        switch (m_testStep)
        {
        case 0:
            m_page = Page::Play;
            if (m_s->disc == DiscState::None && !m_testDrop.empty())
                StartVerify(m_testDrop);
            if (m_s->disc == DiscState::Ready || m_s->disc == DiscState::Failed || m_testDrop.empty())
                m_testAt = now + 400;
            break;
        case 1:
            if (!m_s->installView)
            {
                SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL", "movies", true);
                SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY", "0.08", true);
                StartInstall();
                break;
            }
            if (progress.steps.size() >= 3 || progress.state != InstallProgress::State::Running)
                m_testAt = now + 300;
            break;
        case 2:
            // Closing the window now asks first.
            if ((progress.steps.size() >= 5 && progress.done >= 30) ||
                progress.state != InstallProgress::State::Running)
            {
                m_quitPrompt = AnyInstalling();
                m_testAt = now + 100;
            }
            break;
        case 3:
            m_quitPrompt = false;
            m_s->installLog = true;
            m_testAt = now + 300;
            break;
        case 4:
            m_s->installLog = false;
            if (progress.state != InstallProgress::State::Running)
                m_testAt = now + 300;
            break;
        case 5:
            if (progress.state == InstallProgress::State::Failed)
            {
                SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
                SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY", "0.01", true);
                StartInstall();
            }
            else if (!m_s->installView)
                m_testAt = now + 400;
            break;
        case 6:
            m_page = Page::GameSettings;
            ShowGameTab(GameTab::Manage, GameSection::Repair);
            m_testAt = now + 400;
            break;
        case 7:
            if (!m_s->installView)
            {
                // As if the launcher had been closed during the compile.
                std::ofstream(GameDataFolder(m_s->game.id) / "install.log", std::ios::trunc)
                    << "@step toolchain Preparing the compiler\n@step disc Reading the disc\n@step recompile "
                       "Translating the game code\n"
                       "@step shaders Translating the shaders\n@step compile Compiling the game\n@progress 812 2304\n";
                m_config["install." + m_s->check.xexSha256]["pid"] = "0";
                SetInstallState(m_s->check.xexSha256, "running");
                RefreshInstall();
                m_page = Page::Play;
                m_testAt = now + 400;
            }
            break;
        default: m_running = false; break;
        }
    }
}
