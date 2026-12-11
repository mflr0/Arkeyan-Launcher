#pragma once
#include "launcher/game_run.h"

// "Report a problem" (docs/support.md): one text file with the logs, the settings and what the game runs on, cleaned
// of the player's own details before it is shown, saved or copied. Nothing is uploaded.
#include <filesystem>
#include <string>
#include <vector>

namespace launcher_report
{
    // What identifies the player in a report, and must not leave their computer.
    struct Identity
    {
        std::string userName;     // the account name ("alice"); empty when unknown
        std::string computerName; // the machine's name ("MacBook-Pro.local"); empty when unknown
        std::string homeFolder;   // the account's home path (/Users/alice, C:\Users\alice, /home/alice)
        std::string isoFolder;    // the folder holding the chosen disc image
        std::vector<std::string>
            otherFolders; // the other folders launcher.ini names (each game's disc, the Games folder)
        std::string gamesFolder; // the Games folder ([launcher] games=, another drive's path); empty: the data folder
    };

    // Replaces the home paths (/Users/<name>, C:\Users\<name>, C:/Users/<name>, /home/<name>), the disc image's folder,
    // the Games folder, the account name and the computer name with ~, <iso folder>, <games folder>, <user> and <computer>. Everything else is kept
    // byte for byte. Case-insensitive (Windows paths), whole names only for the account and the computer.
    std::string Redact(const std::string& text, const Identity& identity);

    // This machine's identity, with the disc image the launcher was given (empty: none).
    Identity CurrentIdentity(const std::string& iso);
    // A text to paste in public (a game's log): redacted, the folders of the disc images it quotes included, and every
    // folder of an external drive (its name is often the player's).
    std::string Anonymous(const std::string& text, Identity identity);
    // The folders launcher.ini names (each game's disc, the Games folder, a kit elsewhere), added to what is redacted.
    void AddSettingsFolders(Identity& identity, const std::filesystem::path& settingsFile);
    // Rewrites a log as Anonymous gives it, its time kept. True when it changed; a log that can't be rewritten stays whole.
    bool AnonymiseFile(const std::filesystem::path& file, const Identity& identity);

    struct Versions
    {
        std::string launcher;
        std::string kit; // the kit that built the game, else the one that would
        std::string gameBuild; // the [version] line of the last game log, without its tag
        std::string os; // the game log's first [system] line (version, machine), else the platform
        std::string gpu; // the [gpu] adapter line of the last game log
        std::string graphics; // the [gpu] "<backend> on <device>, <output> output" line: the backend the game used
        std::string cpu; // the [system] CPU line of the last game log
    };

    // The version numbers, the OS and the GPU as the game itself logged them.
    Versions ReadVersions(
        const std::string& launcherVersion, const std::string& kitVersion, const std::filesystem::path& runtimeFolder);

    // The files the report is made of. Missing files are named in the report, not skipped silently.
    struct Sources
    {
        std::filesystem::path
            runtimeFolder; // <data>/SSA: Arkeyan.log (SSARecomp.log from older kits), install.log, install-logs/
        std::filesystem::path logFolder; // <data>/logs: arkeyan-game.log, migration.log
        std::filesystem::path settingsFile; // <data>/launcher.ini
        GameLog lastRun; // the run's log (only a game: it has none); empty: the newest in the two folders above
        Versions versions;
        std::string iso;
        std::string userName, computerName, homeFolder; // for the redaction
    };

    // The fault block of a game log: from its last "Fault (" line to the end (the runtime's "[crash]" lines: the guest thread,
    // lr and ctr, the guest function, the host stack). Empty when the log has none.
    std::string CrashDetails(const std::string& log);

    // The whole report, already redacted: the header, the last crash (this run's log, else the previous run's), then the files.
    // The game's own "Report a problem" (F3 menu) writes the same sections.
    std::string BuildReport(const Sources& sources);

    // Writes `text` as `name` in the first of `folders` that takes it (the Desktop, then the logs folder). Returns the file, or an
    // empty path when none did.
    std::filesystem::path SaveToFirstFolder(
        const std::string& text, const std::string& name, const std::vector<std::filesystem::path>& folders);

    // "ArkeyanLauncher-report-<yyyymmdd-hhmmss>.txt".
    std::string FileName();
}
