#include "launcher/problem_report.h"
#include "launcher/game_install.h"
#include "launcher/game_run.h"
#include "launcher/i18n.h"
#include "launcher/launcher_log.h"
#include "launcher/report.h"
#include "launcher/shortcut.h"
#include "launcher/updater.h"
#include "shared/collection/datadir.h"
#include "shared/log_verdict.h"
#include "shared/runtime_names.h"
#include <SDL3/SDL.h>
#include <cctype>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <string_view>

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

    std::string g_playReport; // NotePlayEnded
    int g_playExitCode = 0;

    void WritePlayReport() { std::ofstream(GameLogFolder() / "arkeyan-report.log", std::ios::binary) << g_playReport; }

    // What the report says first, in a public issue: a code block after the player's own words.
    std::string SummaryBlock(const std::string& report)
    {
        const std::string summary = IssueSummary(report);
        return summary.empty() ? summary : "What the report says:\n```text\n" + summary + "```\n";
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
        online = "\n-- Last online room (launcher.log) --\n" + online;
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
    const std::string report = launcher_report::BuildReport(CurrentReportSources(configPath, config, game.id, iso));
    SavedReport saved = SaveProblemReportText(report);
    std::string title = fmt::format("The game stopped unexpectedly (exit code {})", exitCode);
    std::string body = "What I was doing:\n\n\n" +
                       (saved.file.empty() ? std::string("The report file could not be saved; the log is below.\n")
                                           : "The report file is " + saved.file.filename().string() +
                                                 " (on my Desktop or in the logs folder); I attach it here:\n\n") +
                       "\n" + SummaryBlock(report);
    OpenIssue(title, body);
}

std::string EditionIssueUrl(const GameInfo& game, const std::string& summary)
{
    // The ids of the form's fields (.github/ISSUE_TEMPLATE/new_disc_edition.yml); SDL names the systems as it does.
    return Issues +
           "new?template=new_disc_edition.yml&title=" + UrlEncode(std::string("New disc edition: ") + game.name) +
           "&system=" + UrlEncode(SDL_GetPlatform()) + "&details=" + UrlEncode(summary);
}

void OpenProblemIssue(const GameInfo& game, const std::string& reportFile, const std::string& report)
{
    std::string body = fmt::format("Game: {}\n\nWhat happened:\n\n\n", game.name);
    body += reportFile.empty() ? std::string("I attach the problem report here:\n\n")
                               : "The report file is " + reportFile + "; I attach it here:\n\n";
    OpenIssue(fmt::format("{}: ", game.name), body + "\n" + SummaryBlock(report));
}

std::string IssueSummary(const std::string& report, size_t maxEncoded)
{
    static const std::regex Address(R"(\b\d{1,3}(\.\d{1,3}){3}\b)");
    std::istringstream lines(report);
    std::string out;
    size_t encoded = 0;
    // What happened, where it crashed, the system's details, the first errors; not the whole log, which is attached.
    std::string_view part;
    int errors = 0;
    for (std::string line; std::getline(lines, line);)
    {
        if (line.starts_with("-- ") || line.starts_with("---- Arkeyan "))
        {
            part = line.starts_with("---- ")        ? "head"
                   : line == "-- Crash --"          ? "crash"
                   : line == "-- System Details --" ? "head"
                   : line.starts_with("-- Log: ")   ? "log"
                                                    : "";
            continue;
        }
        const bool where = line.starts_with("Fault (") || line.starts_with("[crash] where: ") ||
                           line.starts_with("[crash] guest function: ");
        const bool error = part == "log" && line.find("/ERROR]: ") != std::string::npos && errors++ < 10;
        if (line.empty() || line.find("[netplay") != std::string::npos ||
            !(part == "head" || (part == "crash" && where) || error))
            continue;
        line = std::regex_replace(line, Address, "<address>") + "\n";
        encoded += UrlEncode(line).size();
        if (encoded > maxEncoded)
            break;
        out += line;
    }
    return out;
}

std::string PlayReport(const std::string& gameLogText)
{
    const size_t start = gameLogText.find("\nDescription: ");
    if (start == std::string::npos)
        return gameLogText;
    return gameLogText + gameLogText.substr(start, gameLogText.find('\n', start + 1) - start) + "\n";
}

int CrashExitCode(const std::string& gameLog)
{
    const std::string rule = logtext::Verdicts(gameLog, {})[0].rule;
    return rule == "wrong-file" ? playexit::Files : rule == "no-graphics-card" ? playexit::NoGraphics : playexit::Other;
}

int DiscExitCode(GameSourceStatus status)
{
    return status == GameSourceStatus::Damaged || status == GameSourceStatus::Unreadable ? playexit::DamagedFile
                                                                                         : playexit::Files;
}

void NotePlayRefused(int code) { g_playExitCode = code; }

void NotePlayEnded(bool crashed)
{
    g_playReport = PlayReport(launcher_report::Anonymous(GameLogText(), launcher_report::CurrentIdentity("")));
    std::ifstream log(LastGameLog().file, std::ios::binary);
    g_playExitCode = crashed ? CrashExitCode({ std::istreambuf_iterator<char>(log), {} }) : 0;
    WritePlayReport();
}

int PlayExitCode()
{
    if (!g_playReport.empty())
        WritePlayReport();
    return g_playExitCode;
}
