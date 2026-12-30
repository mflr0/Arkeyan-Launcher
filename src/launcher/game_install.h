#pragma once

// Installing the game: the player kit's Arkeyan-Builder recompiles and builds the game from the player's own disc, on their
// machine (docs/install.md). The launcher finds the kit, starts Arkeyan-Builder, follows its "@" events on stdout and remembers
// the built game per disc, by the SHA-256 of its default.xex.
#include "launcher/launcher.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

struct SDL_Process;

struct InstallKit
{
    std::filesystem::path folder;
    std::filesystem::path builder; // the kit's builder: Arkeyan-Builder (SkyBuild, SSABuild in older kits)
    std::string release;            // "version=" in kit.txt: the release it came from, "" when it has none
    std::string version; // "build=" (else "version=") in the kit's kit.txt, else a fingerprint of Arkeyan-Builder
    std::vector<std::string>
        games; // "games=" in kit.txt: what the kit builds ("ssa", "giants", "swapforce", "trapteam"); a kit before 0.5.0 has none: SSA only
    std::map<std::string, std::string>
        gameVersions; // "game_version.<id>=" in kit.txt: the version of each game the kit builds ("0.8.2"); a kit before 0.5.2 has none
    std::string tag; // the release it was downloaded from (its kit/<tag>/ folder), "" for any other kit
    bool chosen = false; // ARKEYAN_LAUNCHER_KIT or "[launcher] kit=": the player's own, never replaced by the launcher
    bool hdTextures =
        false; // the builder knows --hd-textures (0.9.1 on): its file holds the option's name; an older kit does not
    bool languages = false; // the builder knows --languages (0.10.2 on)
    bool gamesFolder = false; // the builder and the games it builds read ARKEYAN_GAMES_DIR (0.9.9 on): the Games folder

    bool Builds(std::string_view gameId) const;
    std::string GameVersion(std::string_view gameId) const; // "" when the kit does not say
};

// The kit comes from an older release than the launcher's version: its kit/<tag>/ folder, else "version=" in its kit.txt.
// False for a kit that says nothing about it, and for the player's own (`chosen`).
bool KitOlderThanLauncher(const InstallKit& kit, std::string_view launcherVersion);

// Where Arkeyan Launcher keeps what it makes: the "Arkeyan" data folder shared with the games (datadir.h: ARKEYAN_DATA, else
// %APPDATA%\Arkeyan on Windows, ~/Library/Application Support/Arkeyan on macOS, ~/.local/share/Arkeyan on Linux), or
// ARKEYAN_LAUNCHER_DATA (tests). The built games are in <game>/ (SSA/), the downloaded kits in kit/, the compiler in toolchains/.
std::filesystem::path LauncherDataFolder();
std::filesystem::path DownloadedKitsFolder(); // kit/<release tag>/ folders, each holding Arkeyan-Builder

// The kit in `folder`: empty when it holds no Arkeyan-Builder (nor SkyBuild or SSABuild, from older kits).
std::optional<InstallKit> InstallKitIn(const std::filesystem::path& folder);

// The kit: ARKEYAN_LAUNCHER_KIT, else "[launcher] kit=", else a folder next to the launcher (or its macOS app bundle) named
// skylanders-kit, ssa-kit, kit, or starting with skylanders-kit or ssa-kit (an unzipped "skylanders-kit-windows-x64") unless a downloaded kit comes from a newer
// release (or when it cannot build `gameId`, if one is given and the downloaded kit can), else the newest downloaded kit.
// A requested releaseTag prefers its downloaded kit even when another downloaded kit is newer; chosen kits still win.
// Empty when none holds Arkeyan-Builder, SkyBuild or SSABuild.
std::optional<InstallKit> FindInstallKit(
    const LauncherConfig& config, std::string_view gameId = {}, std::string_view releaseTag = {});

// A runtime the player set up themselves: ARKEYAN_LAUNCHER_RUNTIME, else "[launcher] runtime=" in the settings file, else
// the game's runtime executable next to the launcher (or inside its macOS app bundle). Empty when none exists.
// `overrideOnly` keeps only ARKEYAN_LAUNCHER_RUNTIME, which wins over an installed game.
// Searches current and legacy filenames, including executable and bundle layouts.
std::string FindRuntimeInFolder(const GameInfo& game, const std::filesystem::path& directory);
std::string FindRuntime(const GameInfo& game, const LauncherConfig& config, bool overrideOnly = false);

// The game the launcher is showing ("ssa", "giants", "swapforce": GameInfo::id). Set by main() before a game's window opens; the
// functions below that take no game (GameInstallFolder, the log folders) answer for it. "ssa" until set.
void SetActiveGame(std::string_view id);
std::string_view ActiveGame();

// The Games folder (Settings > Launcher; docs/install.md, "Games folder"): "[launcher] games=", where each game's built game,
// HD textures (textures-hd/) and copied game data (gamedata/) go, in <games folder>/<Game>. Empty, and always in portable
// mode: the data folder, as before. Everything else of a game stays in the data folder (GameDataFolder).
std::filesystem::path ChosenGamesFolder(const LauncherConfig& config);
// Makes the setting the launcher's own: ARKEYAN_GAMES_DIR (datadir::GameFiles), which the builder and the games it starts
// inherit, set to the chosen folder, or removed.
void ApplyGamesFolder(const LauncherConfig& config);
// The games folder in use (ARKEYAN_GAMES_DIR); empty: the data folder.
std::filesystem::path GamesFolder();
// It is chosen but not there (an unplugged drive, a deleted folder): nothing is built or started anywhere else.
bool GamesFolderMissing();
const char* GamesFolderMissingMessage(); // what to tell the player then, in the launcher's language
// <data>/<Game>: the saves, settings, figures, portraits, logs, install logs, layout.txt, textures/ and textures-dump/.
std::filesystem::path GameDataFolder(std::string_view gameId);
// <games folder>/<Game>, else GameDataFolder: the built game, textures-hd/ and gamedata/.
std::filesystem::path GameFilesFolder(std::string_view gameId);
// A game's textures-hd or gamedata: in GameFilesFolder, else in the data folder when only that one holds it (a build from
// before the games folder keeps them there).
std::filesystem::path GameFileOf(std::string_view gameId, std::string_view name);
// The game built for this disc came from a kit that knows the games folder ([install.<sha256>] games_folder=1, kits from
// 0.9.9 on). An older build reads textures-hd/ and gamedata/ in the data folder only.
bool BuildKnowsGamesFolder(const LauncherConfig& config, const std::string& xexSha256);

// Where the active game is built: GameFilesFolder of the active game (<data>/SSA, <data>/Giants, or <games folder>/SSA).
// Never next to the ISO. The argument is unused (one folder per game, whatever its release).
std::filesystem::path GameInstallFolder(const std::string& xexSha256);

// The game built for a disc, from "[install.<sha256>] runtime= kit= version=". Empty runtime when none was built or it is gone.
struct InstalledGame
{
    std::string runtime;
    std::string kitVersion;
    std::string
        gameVersion; // "version=": the game's version when it was built ("0.8.2"); empty for a build from before versions
};
InstalledGame FindInstalledGame(const LauncherConfig& config, const std::string& xexSha256);
// A game's folder holds one build: the record of another disc's (a Wii U game's with or without its update) at the same
// place goes.
void RecordInstalledGame(LauncherConfig& config, const std::string& xexSha256, const std::string& runtime,
    const std::string& kitVersion, const std::string& gameVersion = {});

// After a successful install (docs/install.md, "Housekeeping"): the build's work folder (2-3 GB) goes but its logs stay in
// <logFolder>/install-logs (the game's data folder; empty: gameFolder), and compiler archives that are already extracted go.
void CleanAfterInstall(const std::filesystem::path& gameFolder, const std::filesystem::path& logFolder = {});
// The kits older than `kitFolder` (a downloaded kit, kit/<release tag>/). Never touches a kit that is not under
// DownloadedKitsFolder(). Only once no other build runs: one may be using an older kit.
void RemoveOlderKits(const std::filesystem::path& kitFolder);

// A game built by a kit up to 0.3.0 still uses the older folders (SSARecomp/...). Installs from 0.3.1 on leave
// "layout.txt" in the game folder; a runtime under `gameFolder` without it is such an older build, and the launcher
// then points it at the new places through the variables it already reads (docs/install.md, "Older builds").
// MarkGameLayout writes layout.txt into the folder it is given: the game's data folder. IsOlderLayoutBuild looks for the
// runtime under gameFolder and for layout.txt in `dataFolder` (empty: gameFolder).
void MarkGameLayout(const std::filesystem::path& gameFolder);
bool IsOlderLayoutBuild(const std::filesystem::path& runtime, const std::filesystem::path& gameFolder,
    const std::filesystem::path& dataFolder = {});

// Rough figures shown before installing.
// Kit 0.5.0 on an M1 Pro: SSA 193 s, Giants 563 s (4443 shaders instead of 1118); slower PCs take longer.
inline constexpr int InstallMinutes = 10;
inline constexpr int GiantsInstallMinutes = 15;
inline bool IsPhoneGame(std::string_view gameId)
{
    return gameId == "battlegrounds" || gameId == "lostislands" || gameId == "cloudpatrol";
}
inline bool IsCtrGame(std::string_view gameId) { return gameId.ends_with("_3ds"); }
inline int InstallMinutesFor(std::string_view gameId)
{
    return gameId == "giants" ? GiantsInstallMinutes : IsPhoneGame(gameId) ? 4 : IsCtrGame(gameId) ? 5 : InstallMinutes;
}
// A 3DS game's build takes 0.3 GB, beside the compiler.
inline int InstallGigabytesFor(std::string_view gameId) { return IsPhoneGame(gameId) ? 2 : IsCtrGame(gameId) ? 1 : 6; }

// What Arkeyan-Builder has said so far.
struct InstallProgress
{
    enum class State
    {
        Idle,
        Running,
        Failed,
        Cancelled,
        Done,
        Interrupted
    }; // Interrupted: read back from install.log
    struct Step
    {
        std::string id, title;
        uint64_t startedAt = 0, endedAt = 0; // SDL ticks (ms); endedAt is 0 while it runs
    };

    State state = State::Idle;
    std::vector<Step> steps;
    uint64_t done = 0, total = 0; // the current step's @progress
    std::string error; // @error, or why Arkeyan-Builder stopped
    bool startFailed =
        false; // the installer never started (the kit, the folder): `error` is in the launcher's language
    std::string runtime; // @done
    // "@warn movies-incomplete": built, but the movie pass ended short (some movies or a loading screen may be black)
    int apkSession = -1; // Android's final install session, before the finished APK is confirmed
    std::string pendingApk;
    bool moviesIncomplete = false;
    std::string action; // the current step's last @log line
    bool hdTextures = false; // the build was asked for the HD textures: their step is expected after the others
    bool languages = false; // the same for another disc's languages
    unsigned threads = 0, jobs = 0; // this machine's threads and compilers, for the time left; 0: the table's machine
    bool rebuild =
        false; // the game folder holds an earlier build, whose steps may be up to date: no time from the table
    std::vector<std::string> log; // every line, @log text and anything else Arkeyan-Builder printed
    size_t logLines = 0; // lines in the full log (the copy may hold only the last ones)

    bool WaitingForApk() const { return state == State::Running && apkSession >= 0; }

    // Applies one stdout line at time `now`.
    void Apply(std::string_view line, uint64_t now);
};

// Replays install.log without step times. Idle if missing, Done if the runtime is ready, Failed if an error was
// recorded, and Interrupted otherwise. A pending Android session is kept for the caller to reconcile.
InstallProgress ReadInstallLog(const std::filesystem::path& gameFolder);

// What this machine can do at once: each build takes most of it, so the others wait their turn, and so may the game
// (docs/install.md, "Builds at once"). Settings > General > Installs says otherwise.
struct MachinePower
{
    int builds; // together
    bool play; // a game beside them
};
MachinePower PowerOf(unsigned threads, int memoryGb);
MachinePower ThisMachine();
constexpr int NoBuildLimit = 1000;
int BuildsAtOnce(const std::string& setting, const MachinePower& machine); // [launcher] builds_at_once: auto, 1..., all
bool PlayBesideBuilds(const std::string& setting, const MachinePower& machine); // [launcher] play_beside_builds
// Room for one more build beside `running`: each wants about 6 GB while it works. A first one is never held back.
inline bool RoomForBuild(uint64_t freeBytes, int running)
{
    return running == 0 || freeBytes >= uint64_t(running + 1) * (6ull << 30);
}
// The processor's threads (a bit each) a build keeps while a game runs: the last quarter, two at least. A lower priority
// alone is not enough: the compilers still take the caches and the memory from the game.
uint64_t ThreadsBesideGame(uint64_t threads);
inline int ThreadsKeptForGame(int threads) { return std::max(threads - std::max(threads / 4, 2), 0); }
// The compilers of a build started beside `others` (builds and a game): its share of Arkeyan-Builder's default.
inline unsigned SharedBuildJobs(unsigned jobs, int others) { return std::max(1u, jobs / unsigned(others + 1)); }

// Runs Arkeyan-Builder for one disc. Its stdout (and stderr) is read on a thread; the window polls Snapshot().
class GameInstaller
{
public:
    ~GameInstaller();
    // Starts Arkeyan-Builder; false (and Failed with the reason) when there is no kit or it can't start. False too, and nothing
    // touched, while a build runs: it is stopped with Cancel, never waited for here (this is called on the window's thread).
    // `hdTextures`: also make the game's HD texture pack at the end (--hd-textures auto, docs/tools/hd_textures.md).
    // `logFolder`: where install.log, install-logs/ and layout.txt go (the game's data folder); empty: `out`.
    // Refused, with nothing created, while the games folder is missing (GamesFolderMissing).
    // `others`: what runs beside this build, for SharedBuildJobs (unless ARKEYAN_LAUNCHER_BUILD_JOBS says); 0: nothing.
    // `update`: a Wii U game's update folder (--update), empty without one. `languages`: a disc whose languages are added
    // at the end (--languages), empty without one.
    bool Start(const std::optional<InstallKit>& kit, const std::string& iso, const std::filesystem::path& out,
        bool hdTextures = false, const std::filesystem::path& logFolder = {}, int others = 0,
        const std::string& update = {}, const std::string& languages = {});
    // The HD texture step alone, for a game already built (no --out): `on` makes the pack, else removes it. Its log is
    // logFolder/hd-textures.log (the game's data folder), never the install's. Fails to start with a reason when the kit is
    // too old for it. `olderBuild`: a game built before the games folder, whose pack stays in the data folder. `others`, `update`:
    // as Start's.
    bool StartHdTextures(const std::optional<InstallKit>& kit, const std::string& iso,
        const std::filesystem::path& logFolder, bool on, bool olderBuild = false, int others = 0,
        const std::string& update = {});
    // The languages step alone, for a game already built: adds those of `disc`, or removes the added ones when it is empty.
    // Its log is logFolder/languages.log. The rest as StartHdTextures.
    bool StartLanguages(const std::optional<InstallKit>& kit, const std::string& iso,
        const std::filesystem::path& logFolder, const std::string& disc, int others = 0,
        const std::string& update = {});
    // Stops Arkeyan-Builder, the process this installer started, and on Windows the processes it started in turn. Returns at
    // once; the state becomes Cancelled when Arkeyan-Builder has exited.
    void Cancel();
    // A copy of the progress with at most `logTail` log lines (the last ones).
    InstallProgress Snapshot(size_t logTail = 0);
    std::string FullLog();
    bool Running() const { return m_running; }
    uint32_t ProcessId() const { return m_pid; } // Arkeyan-Builder's, while it runs
    // While a game runs beside it, the build keeps to a few of the processor's threads (ThreadsBesideGame), then has them
    // all again. Called every frame.
    void MakeRoom(bool forGame);
    const std::filesystem::path& KitFolder() const { return m_kitFolder; } // the kit of the last start

private:
    bool Launch(const std::optional<InstallKit>& kit, const std::string& iso, const std::filesystem::path& out,
        const char* hdTextures, bool stepOnly, const std::filesystem::path& logFolder, bool olderBuild, int others,
        const std::string& update, const std::string& languages);
    void Read();
    void Join();
    // Arkeyan-Builder's process: SDL's, or on Android (where SDL has none) the launcher's own (android_app.h).
    bool WaitBuilder(bool block, int* exitCode);
    void KillBuilder(bool force);
    size_t ReadBuilder(char* buffer, size_t size, bool* ended); // what its output holds now; `ended`: closed

    std::mutex m_mutex;
    InstallProgress m_progress;
    std::thread m_thread;
    std::atomic<bool> m_running{ false }, m_cancelled{ false };
    bool m_stepOnly = false; // the HD textures or the languages alone: none of an install's housekeeping applies
    std::atomic<uint64_t> m_cancelledAt{ 0 };
    SDL_Process* m_process = nullptr;
    std::mutex m_processMutex; // WaitBuilder() and KillBuilder()
    std::atomic<uint32_t> m_pid{ 0 };
    bool m_roomMade = false;
    void* m_job = nullptr; // Windows job object holding Arkeyan-Builder and its compilers
    int m_output = -1; // Android: Arkeyan-Builder's output, the read end of its pipe
    std::filesystem::path m_logFile;
    std::filesystem::path m_out, m_kitFolder; // the game folder being built and the kit building it
    std::filesystem::path m_logFolder; // the game's data folder: the install's logs and layout.txt
};
