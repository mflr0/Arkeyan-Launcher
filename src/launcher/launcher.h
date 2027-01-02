#pragma once

#include "shared/art/disc_languages.h"
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <string_view>
#include <vector>

// A disc release a runtime was recompiled from, identified by its default.xex.
struct GameRelease
{
    const char* label;            // shown to the player, e.g. "USA, Europe"
    uint32_t titleId;
    uint32_t mediaId;
    uint32_t version;             // XEX execution info version
    const char* defaultXexSha256; // lowercase hex
    // SHA-256 of its loaded image (the decrypted, decompressed executable), lowercase hex. A disc of another edition with
    // this image runs the same game code: only its XEX header (region, media ID, version) differs.
    const char* imageSha256;
    // The fingerprint of a good copy's files (disccheck::ComputeDigest: the same for every image layout), lowercase hex;
    // nullptr: no good copy of this edition known. "Check the image" compares with it (disc_check.h).
    const char* contentSha256 = nullptr;
};

enum class GamePlatform
{
    Xbox360,
    Wii,
    WiiU,
    Android,
    PS3, // no kit builds a game from this one and the next yet (PlannedConsoles)
    PS4,
    N3DS
};
const char* ConsoleName(GamePlatform platform); // "Xbox 360", "Wii U": as the player reads it, in every language

// The one release of a phone game the kit builds. The player gives an .xapk, which holds both files, or the .apk with the
// data file beside it (android_package.h).
struct AndroidRelease
{
    const char* version; // shown to the player, e.g. "1.3.3"
    const char* package; // the app's id, which the names of its files hold
    const char* apkSha256; // lowercase hex
    const char* data; // the data file's name (.obb)
    const char* dataSha256;
};

// A version of a Wii U game the kit builds, known by its executable. The player gives the base game's .wua or decrypted folder
// and, when they have it, the update's, whose executable then replaces the base's.
struct WiiURelease
{
    const char* version; // shown to the player, e.g. "1.0"
    const char* rpx; // the executable's place in the folders
    const char* rpxSha256; // lowercase hex
};

struct GameInfo
{
    const char* id; // settings file section
    const char* name; // display name
    std::span<const GameRelease> releases;
    const char* runtime; // current executable filename
    const char* legacyRuntime = nullptr; // accepted for existing installs
    GamePlatform platform = GamePlatform::Xbox360;
    const char* discId =
        nullptr; // Wii release supported by the kit; a Wii U game's title ID (16 hex digits); a 3DS game's product code
    const AndroidRelease* android = nullptr; // Android only
    std::span<const WiiURelease> wiiu = {}; // Wii U only: the base game's, then its updates'
    // Another console's edition of that game: the player sees one game and picks the edition (ShownEdition). Each edition
    // keeps its own disc, build, settings and saves.
    const char* editionOf = nullptr;
    // Wii U, 3DS: the three characters its product code has in every region ("BS5"). Another region's title ID is another one.
    const char* product = nullptr;
    const char* ctrCodeSha256 = nullptr; // 3DS only: its program's (.code, decompressed), lowercase hex
};

// Runtime registry (launcher_games.cpp).
extern const std::span<const GameInfo> g_games;
extern const char* const g_launcherName; // folder of the settings file in the user's data directory

const GameInfo* FindGame(std::string_view id);

// The consoles whose version of that game will come: shown, never picked.
std::span<const GamePlatform> PlannedConsoles(std::string_view id);
// A game's version as the player reads it, its console first: "360-0.2.8", "WiiU-0.1.0"; empty for an unknown version.
std::string VersionLabel(const GameInfo& game, const std::string& version);

// A Wii U game that has an update to add.
bool HasUpdate(const GameInfo& game);
// Its texts and voices are in Japanese, whatever the launcher's language: said before the player installs it. The disc of
// the game's Wii edition adds its own languages (docs/install.md, "More languages").
bool JapaneseOnly(const GameInfo& game);
enum class LanguagesDisc
{
    Right,
    Other, // another game's, or another console's
    Unreadable
};
LanguagesDisc CheckLanguagesDisc(const std::string& path);
// What the game holds with the languages added to it (disc/languages.h), English first.
art::DiscLanguages WithAddedLanguages(const GameInfo& game, art::DiscLanguages own);
// Its achievements have the Xbox 360 edition's numbers, so its points and pictures too (Spyro's Adventure's are its titles).
bool SharesAchievements(const GameInfo& game);

// The text for what the player gives for that game, translated: `disc` for a console game, `file` for a phone, a Wii U
// (its .wua, or its folder) or a 3DS game. They are marked N_ by the caller.
const char* SourceText(const GameInfo& game, const char* disc, const char* file);

enum class GameSourceStatus
{
    Ok,
    NotFound,
    Unreadable,
    Folder, // extracted game folder: the disc reader only reads images for now
    NotXboxDisc, // no XDVDFS volume, or the image is cut short before it
    NotXbox360Game, // XDVDFS volume without default.xex (original Xbox or data disc)
    Damaged, // default.xex missing bytes or not an XEX2 executable
    WrongGame, // another title ID
    WrongVersion, // this title, but a default.xex no runtime was recompiled from
};

struct GameSourceCheck
{
    GameSourceStatus status{};
    std::string message; // why the source can't be used, for the player
    std::string
        xexSha256; // install identity (Ok only): default.xex SHA-256 on Xbox, "rvz-<disc id>" on Wii, "apk-<SHA-256>" on Android,
    // "wiiu-<SHA-256 of the executable>" on Wii U: another one with and without the update; "ctr-<SHA-256 of the program>" on 3DS
    std::string
        otherGame; // WrongGame, when the disc is another supported game: its id ("This disc is Spyro's Adventure")
    art::DiscLanguages languages; // the text and voice languages the disc holds (empty lists: not known)
    // WrongVersion or `untested`: how a "New disc edition" issue starts, before what edition_file.h reads (the game, its ids,
    // region and languages, default.xex's size and SHA-256, the image's size, the launcher's version; nothing else).
    std::string discDetails;
    std::string version; // Wii U (Ok only): WiiURelease::version
    // Wii U and 3DS (Ok only): a version or a region no kit was made with. Its hooks go by name, so it is tried; the builder refuses
    // the one that lacks some.
    bool untested = false;
    std::string updateBeside; // Wii U, without an update: the folder of one found beside the game's, only ever proposed
};

std::string Sha256Hex(std::span<const uint8_t> data); // lowercase hex
// Reads only the RVZ header and its uncompressed copy of the Wii disc header; empty if incomplete or invalid.
std::string ReadRvzDiscId(std::span<const uint8_t> header);

// Checks that `path` is a disc image of one of `game`'s known releases, or the folder of the copied game data
// (shared/collection/game_data.h). `progress`, when set, receives
// a 0..1 fraction and a short description of the current step; it may be called from a worker thread.
using GameSourceProgress = std::function<void(float, std::string_view)>;
// `update`: a Wii U game's update folder, empty without one.
GameSourceCheck CheckGameSource(const std::string& path, const GameInfo& game, const GameSourceProgress& progress = {},
    const std::string& update = {});
// The Wii U game whose .wua or decrypted folder this is, or whose update's (`update` set), whatever its region; nullptr:
// none we know.
const GameInfo* WiiUGameOfFolder(const std::string& path, bool* update = nullptr);
bool UpdateAddsLevels(const GameInfo& game); // Wii U: what the player misses without the update
// The 3DS game whose file this is, whatever its region; nullptr: none we know, or one that can't be read (`problem`, translated,
// says why when it is a 3DS game's file).
const GameInfo* CtrGameOfFile(const std::string& path, std::string* problem = nullptr);
// "Version 1.0", "Version 1.0 with update 97", "Version 1.0, never tested": a checked Wii U game's. A 3DS game's is its
// region: "Europe", "North America, never tested".
std::string VersionText(const GameInfo& game, const GameSourceCheck& check);

// The games' files (.iso, .rvz, .wua, .3ds, .cci, .cia, .cxi, .xapk, .apk) and Wii U games' folders directly in `folder` (no links), each with the game it holds: the
// first by name for each game. Files that hold no known game are left out. Reads each image's default.xex: a worker's job.
struct FoundDisc
{
    std::string game; // GameInfo::id
    std::string path;
};
std::vector<FoundDisc> FindDiscs(const std::string& folder);

// Name and icon from the XDBF resource of a verified default.xex. Game content: keep it in memory only.
struct TitleMetadata
{
    std::string name;
    std::vector<uint8_t> iconPng;
    uint32_t titleId = 0;
};
TitleMetadata ReadTitleMetadata(const std::vector<uint8_t>& xex);

// Settings file: "[section]" lines, "key=value" lines, '#' comment lines. Keys before any section go to "".
using LauncherConfig = std::map<std::string, std::map<std::string, std::string>>;
std::string LauncherConfigPath();
// The game of that id unless the player hid it (`[launcher] hidden_games=giants,racing`); a list hiding every game hides none.
const GameInfo* FindEnabledGame(std::string_view id, const LauncherConfig& config);
// Every edition of that game shown to the player, the game itself alone when it has no other.
std::vector<const GameInfo*> Editions(const GameInfo& game, const LauncherConfig& config);
// The id of its first edition, the one the settings and the hidden games name: its own when it has no other.
std::string_view FirstEdition(const GameInfo& game);
std::string_view FirstEdition(std::string_view id); // of a game's id; any other id is its own
// The one the launcher opens: the last picked ("[<game>] edition=", the first edition's section), else the one the player
// gave a disc or a folder of.
const GameInfo& ShownEdition(const GameInfo& game, const LauncherConfig& config);
// The game shown when the one asked for is not: Spyro's Adventure, else the first game not hidden.
const GameInfo* DefaultGame(const LauncherConfig& config);
// The name its own pages open with: the short one and the console, "SuperChargers (Xbox 360)".
std::string GameTitle(const GameInfo& game);
// The hidden_games list with `id` hidden or shown, the other games as they are.
std::string HiddenGamesWith(const LauncherConfig& config, std::string_view id, bool hidden);
LauncherConfig LoadLauncherConfig(const std::string& path);
bool SaveLauncherConfig(const std::string& path, const LauncherConfig& config);
// What a game changed in the settings file it was given (`after` against `before`, what it was given) put into `config`;
// the rest of `config` stays as the launcher has it now (an install finished meanwhile, another game's settings).
void MergeGameChanges(LauncherConfig& config, const LauncherConfig& before, const LauncherConfig& after);
// After "Uninstall everything" has removed the settings file: SaveLauncherConfig writes nothing any more.
void FreezeLauncherConfig();

// The environment a game or a builder is started with: the launcher's own, and every variable of the ARKEYAN_ family set under one of
// its names also under the others (SKY_X, SSA_X; SKY_LAUNCHER_X, SKYLAUNCHER_X, SSA_LAUNCHER_X), without replacing one already set. A
// game built by an older kit reads only the SSA_ names, a newer one the SKY_ names (shared/env.h). The launcher's own environment is
// not changed. The caller passes it as SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER and destroys it (SDL_DestroyEnvironment).
// `set`: variables given on top (a game's settings: GameLaunch), each under all its names, replacing what they held.
// Linux: a launcher started by Steam (a non-Steam game in Game Mode) carries Steam's own libraries in LD_LIBRARY_PATH,
// which the game's display drivers then load instead of the system's (issue #22). The game gets the library path Steam
// saved before its own (SYSTEM_LD_LIBRARY_PATH), else the path without Steam's runtime folders; empty: unset.
std::string GameLibraryPath(const char* libraryPath, const char* systemLibraryPath);
struct SDL_Environment;
SDL_Environment* CreateGameEnvironment(const std::vector<std::pair<std::string, std::string>>& set = {});
// Sets a variable under all its names, replacing what they held.
void SetGameVariable(const char* currentName, const char* value);
// Removes a variable under all its names ("SKY_LAUNCHER_SHOTS" also removes SKYLAUNCHER_SHOTS and SSA_LAUNCHER_SHOTS).
void UnsetGameVariable(const char* currentName);

// What RecompLauncher's page sets for every game it starts, whatever each game's own settings say, which stay unchanged.
struct RunChoices
{
    // --fullscreen, --windowed, --scale=, --fps-limit=, --vsync=: passed on to the games that take settings.
    std::vector<std::string> options;
    std::string language; // --language=<code>
};

// The command line: `--game <id>` opens that game, `--play` starts it once its disc is checked (the desktop shortcut runs
// `Arkeyan Launcher --game <id> --play`), `--help` shows the options. `--after-update` is what the self-update's restart
// adds: the new launcher waits for the old one to close (single_instance.h). Anything else is listed in `unknown` and ignored.
struct LauncherArguments
{
    std::string game;
    bool play = false;
    bool help = false;
    bool afterUpdate = false;
    std::string toybox; // --toybox <id>: the Toy Box window of that game, while it runs (docs/toybox_window.md)
    // --disc-digest <image>: prints the fingerprint of that disc's files (disc_check.h) and exits, for a release's
    // GameRelease::contentSha256. Not in --help.
    std::string discDigest;
    // --edition-file <image>: prints the file "Ask for this version" makes (edition_file.h) for any disc and exits: a
    // supported disc's, to compare a player's with. Not in --help.
    std::string editionFile;
    // --prepare --disc-<game>=<disc>: builds those games with no window, for RecompLauncher (prepare.h).
    bool prepare = false;
    bool downloadCompiler = false; // --download-compiler: the player allowed the build's compiler download
    bool noPlay = false; // --no-play: --play only opens the game's page (RecompLauncher's "Play Opens")
    RunChoices run;
    std::vector<std::pair<std::string, std::string>> discs;
    // --update-<game>=<update> and --languages-<game>=<disc>: what the player adds to a game of `discs`.
    std::vector<std::pair<std::string, std::string>> updates, languages;
    std::vector<std::string> unknown;
};
LauncherArguments ParseLauncherArguments(int argc, const char* const* argv);
// The system's languages as the launcher's codes, most wanted first ("nb" and "nn" are the disc's "no").
std::vector<std::string> SystemLanguages();
// Started by RecompLauncher (RECOMPLAUNCHER=1, docs/recomplauncher.md): it installs our releases, so nothing updates here.
bool ManagedByRecompLauncher();
// RecompLauncher with its setup skipped starts the launcher without ARKEYAN_DATA: the data goes in RecompLauncher's folder
// (RECOMPLAUNCHER_DATA), the games' too, unless this player already has an Arkeyan folder. Before any thread starts.
void UseRecompLauncherData();
const char* LauncherUsage();

// The languages the game's disc holds, kept in the game's section after each disc check ("disc_text_languages",
// "disc_voice_languages": codes joined by commas) so a restart shows them before the disc is read again. Empty lists remove the keys.
void StoreDiscLanguages(LauncherConfig& config, std::string_view game, const art::DiscLanguages& languages);
art::DiscLanguages StoredDiscLanguages(const LauncherConfig& config, std::string_view game);
// Whether a language list offers `code`: the empty list (not known) offers every code, and the empty code ("Same as text") is always offered.
bool OffersLanguage(const std::vector<std::string>& onDisc, std::string_view code);

// Picks the game's disc image: the command-line path, else the remembered one, else asks with a file dialog
// and remembers the answer. `--select-iso` or holding Option (macOS) at startup asks again.
// Returns an empty string when the program should quit. Never shows UI unless `interactive`.
std::string ResolveGameSource(int argc, char** argv, const GameInfo& game, bool interactive);
