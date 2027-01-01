#pragma once

// "Report a problem" as a file (docs/support.md): the launcher's report (report.h) written to the Desktop, or to the logs folder
// when the Desktop cannot be written, and shown in the file manager. The Support page and the crash dialog both make it, and the
// game's own F3 menu writes the same sections.
#include "launcher/launcher.h"
#include <filesystem>
#include <string>

namespace launcher_report
{
    struct Sources;
}

// The sources of a report for the game in `config`: the logs folders, `configPath`, the kit, the disc image, the player's names.
launcher_report::Sources CurrentReportSources(
    const std::string& configPath, const LauncherConfig& config, const std::string& gameId, const std::string& iso);

// Copies the last run's log (GameLogText) without the player's names. False, the clipboard left as it was, when there is
// none or it can't be read.
bool CopyGameLog();

struct SavedReport
{
    std::filesystem::path file; // empty: not saved
    std::string error;
};

// Builds the report and saves it as ArkeyanLauncher-report-<time>.txt; the folder is shown in the file manager when `show`.
SavedReport SaveProblemReport(const std::string& configPath, const LauncherConfig& config, const std::string& gameId,
    const std::string& iso, bool show = true);

// Saves a report already built (the Support page shows it before it is saved), or an edition file under its own `name`.
SavedReport SaveProblemReportText(const std::string& text, bool show = true, const std::string& name = {});

// Opens a new GitHub issue about the game, for the player to attach the report to; only a button calls it. `reportFile` is
// the saved report's name without its folder (empty: not saved yet), `report` its text, whose summary goes in the issue.
void OpenProblemIssue(const GameInfo& game, const std::string& reportFile, const std::string& report);

// What a report (already without the player's names) says in the text of a public issue: what happened, where it crashed,
// the system's details and the first errors, whole lines, at most `maxEncoded` characters once in an address, without the
// online game's lines and any address.
std::string IssueSummary(const std::string& report, size_t maxEncoded = 5000);

// The launcher's exit codes under RecompLauncher (docs/recomplauncher.md), whose player reads the sentence of its
// "exit_codes" in recomplauncher.json, or a crash report for Other, which has none.
namespace playexit
{
    inline constexpr int Files = 20, NoGraphics = 21, NotSetUp = 22, DamagedFile = 23, AlreadyRunning = 24, Other = 70;
    inline constexpr int Explained[] = { Files, NoGraphics, NotSetUp, DamagedFile, AlreadyRunning };
}
int DiscExitCode(GameSourceStatus status); // of a file --play can't use
void NotePlayRefused(int code); // --play started no game: PlayExitCode is this

// A game RecompLauncher started ended (docs/recomplauncher.md): its report goes in the logs folder as
// arkeyan-report.log, the file RecompLauncher shows after a crash.
void NotePlayEnded(bool crashed);
// The launcher's own exit code after it: 0, or one of playexit. Writes the report again, so that it stays the newest
// log there.
int PlayExitCode();
// The two of them without the files: the report with its description again at the end, and the code of a crash's log.
std::string PlayReport(const std::string& gameLogText);
int CrashExitCode(const std::string& gameLog);

// The "New disc edition" form, filled in with EditionFile::summary: the player only adds the file.
std::string EditionIssueUrl(const GameInfo& game, const std::string& summary);

// The crash dialog's Report: writes the same report file as Settings > Support, shows it in the file manager and opens a
// GitHub issue to attach it to.
void ReportGameStopped(const GameInfo& game, int exitCode, const std::string& configPath, const LauncherConfig& config,
    const std::string& iso);

// "The game stopped unexpectedly" as a system message box: Report, Copy log (the box stays), Close. For a game started from
// its shortcut without the launcher's window; the window shows its own dialog (launcher_ui, DrawGameStopped).
struct SDL_Window;
void ShowGameStopped(const GameInfo& game, int exitCode, const std::string& configPath, const LauncherConfig& config,
    const std::string& iso, SDL_Window* parent = nullptr);
