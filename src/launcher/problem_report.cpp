#include "launcher/problem_report.h"
#include "launcher/game_install.h"
#include "launcher/game_run.h"
#include "launcher/i18n.h"
#include "launcher/launcher_log.h"
#include "launcher/report.h"
#include "launcher/shortcut.h"
#include "launcher/updater.h"
#include "shared/collection/datadir.h"
#include "shared/runtime_names.h"
#include <SDL3/SDL.h>
#include <cctype>
#include <fmt/format.h>

namespace
{
    std::string UrlEncode(const std::string& text)
    {
        std::string out;
        for (unsigned char c : text)
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
                out += char(c);
            else
                out += fmt::format("%{:02X}", c);
        return out;
    }

    const std::string Issues = "https://github.com/mflr0/Arkeyan-Launcher/issues/";

    void OpenIssue(const std::string& title, const std::string& body)
    {
        SDL_OpenURL((Issues + "new?title=" + UrlEncode(title) + "&body=" + UrlEncode(body)).c_str());
    }

    // The folder in the file manager: a file URL on macOS and Linux, the path itself on Windows (ShellExecute).
    void ShowFolder(const std::filesystem::path& folder)
    {
        std::string path = datadir::Text(folder);
#if defined(_WIN32)
        SDL_OpenURL(path.c_str());
#else
        std::string url = "file://";
        for (unsigned char c : path)
        {
            if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~')
                url += char(c);
            else
            {
                static const char Hex[] = "0123456789ABCDEF";
                url += '%';
                url += Hex[c >> 4];
                url += Hex[c & 15];
            }
        }
        SDL_OpenURL(url.c_str());
#endif
    }
}

launcher_report::Sources CurrentReportSources(
    const std::string& configPath, const LauncherConfig& config, const std::string& gameId, const std::string& iso)
{
    WaitGameLogs();
    launcher_report::Sources sources;
    sources.runtimeFolder = gameId == ActiveGame() ? RuntimeLogFolder() : GameDataFolder(gameId);
    sources.logFolder = GameLogFolder();
    // The capture is every game's: only this game's run goes in its report.
    const std::vector<std::pair<std::string, std::filesystem::path>> own{ { gameId,
        runtime_names::ReadLog(sources.runtimeFolder) } };
    sources.lastRun = NewestGameLog(CaptureLog(sources.logFolder), own);
    if (sources.lastRun.game != gameId)
        sources.lastRun = NewestGameLog({}, own);
    sources.lastRun.game = gameId;
    sources.settingsFile = datadir::FromText(configPath);
    sources.iso = iso;
    std::string kit;
    if (std::optional<InstallKit> found = FindInstallKit(config, gameId))
        kit = found->version;
    sources.versions = launcher_report::ReadVersions(LauncherVersion(), kit, sources.runtimeFolder);
    launcher_report::Identity identity = launcher_report::CurrentIdentity(sources.iso);
    sources.userName = identity.userName;
    sources.computerName = identity.computerName;
    sources.homeFolder = identity.homeFolder;
    return sources;
}

bool CopyGameLog()
{
    std::string online = launcherlog::LastOnline(GameLogFolder());
    if (!online.empty())
        online = "\n===== Last online room (launcher.log) =====\n" + online;
    const std::string log = GameLogText(60 * 1024 - online.size()) + online; // an issue takes 64 KB
    return !log.empty() &&
           SDL_SetClipboardText(launcher_report::Anonymous(log, launcher_report::CurrentIdentity("")).c_str());
}

SavedReport SaveProblemReportText(const std::string& text, bool show, const std::string& name)
{
    SavedReport saved;
    saved.file = launcher_report::SaveToFirstFolder(text, name.empty() ? launcher_report::FileName() : name,
        ManagedByRecompLauncher() ? std::vector<std::filesystem::path>{ GameLogFolder() }
                                  : std::vector<std::filesystem::path>{ DesktopFolder(), GameLogFolder() });
    if (saved.file.empty())
        saved.error = "no folder could be written";
    else if (show)
        ShowFolder(saved.file.parent_path());
    return saved;
}

SavedReport SaveProblemReport(const std::string& configPath, const LauncherConfig& config, const std::string& gameId,
    const std::string& iso, bool show)
{
    return SaveProblemReportText(
        launcher_report::BuildReport(CurrentReportSources(configPath, config, gameId, iso)), show);
}

void ShowGameStopped(const GameInfo& game, int exitCode, const std::string& configPath, const LauncherConfig& config,
    const std::string& iso, SDL_Window* parent)
{
    SDL_InitSubSystem(SDL_INIT_VIDEO);
    std::string message = Tf("{} stopped unexpectedly (exit code {}).\n\nPress Report to save a report file with the "
                             "log and where the game stopped.",
        game.name, exitCode);
    const SDL_MessageBoxButtonData buttons[] = { { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 2, Tr("Report") },
        { 0, 1, Tr("Copy log") }, { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, Tr("Close") } };
    SDL_MessageBoxData box{ SDL_MESSAGEBOX_ERROR, parent, Tr("The game stopped unexpectedly"), message.c_str(), 3,
        buttons, nullptr };
    for (;;)
    {
        int pressed = 0;
        if (!SDL_ShowMessageBox(&box, &pressed) || pressed == 0)
            return;
        if (pressed == 1)
        {
            CopyGameLog();
            continue;
        }
        ReportGameStopped(game, exitCode, configPath, config, iso);
        return;
    }
}

void ReportGameStopped(const GameInfo& game, int exitCode, const std::string& configPath, const LauncherConfig& config,
    const std::string& iso)
{
    SavedReport saved = SaveProblemReport(configPath, config, game.id, iso);
    std::string title = fmt::format("The game stopped unexpectedly (exit code {})", exitCode);
    std::string body = "What I was doing:\n\n\n" +
                       (saved.file.empty() ? std::string("The report file could not be saved; the log is below.\n")
                                           : "The report file is " + saved.file.filename().string() +
                                                 " (on my Desktop or in the logs folder); I attach it here:\n\n");
    OpenIssue(title, body);
}

std::string EditionIssueUrl(const GameInfo& game, const std::string& summary)
{
    // The ids of the form's fields (.github/ISSUE_TEMPLATE/new_disc_edition.yml); SDL names the systems as it does.
    return Issues +
           "new?template=new_disc_edition.yml&title=" + UrlEncode(std::string("New disc edition: ") + game.name) +
           "&system=" + UrlEncode(SDL_GetPlatform()) + "&details=" + UrlEncode(summary);
}

void OpenProblemIssue(const GameInfo& game, const std::string& reportFile)
{
    std::string body = fmt::format("Game: {}\n\nWhat happened:\n\n\n", game.name);
    body += reportFile.empty() ? std::string("I attach the problem report here:\n\n")
                               : "The report file is " + reportFile + "; I attach it here:\n\n";
    OpenIssue(fmt::format("{}: ", game.name), body);
}
