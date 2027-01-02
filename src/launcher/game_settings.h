#pragma once

// Per-game settings and a game's data (docs/launcher_ui.md, "Settings", and docs/install.md, "Delete data and uninstall").
// No UI and no SDL: ArkeyanLauncherTest runs these on scratch folders.
//
// Video settings are per game. The runtime reads one [video] section of launcher.ini, so each game keeps its own copy in
// [<game>.video]: the game's settings page edits that copy, PLAY puts it in [video] for the runtime, and when the game
// ends whatever the runtime changed in [video] (its own Settings menu) is kept back in the copy. Input, the portal and the
// launcher's own keys are shared by both games and stay where they were.
#include "launcher/launcher.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// The [video] keys that belong to a game (docs/settings.md).
std::span<const char* const> GameVideoKeys();
std::string GameVideoSection(std::string_view gameId); // "giants.video"
// Starts a game's copy from the shared [video] the first time (nothing happens when the copy exists).
void SeedGameVideo(LauncherConfig& config, std::string_view gameId);
// The frame rate a game gets when the player has saved none ("30" or "60"): the page shows it and PLAY writes it. The one place a
// game's default is decided.
const char* DefaultFrameRate(std::string_view gameId);
bool MadeForSixty(std::string_view gameId); // its console shows it at 60, not 30
// Whether the game reads fps_limit: SuperChargers Racing and Battlegrounds run at their own rate.
bool FrameRateOffered(std::string_view gameId);
// Whether the page offers FSR 3 frame generation for a game: the games' own rule (docs/settings.md): every game, not on
// Windows (D3D12 is not proven yet). The game greys it in F3 for the same reason.
bool FrameGenerationOffered(std::string_view gameId);
// Whether the Game tab offers "Nightmare from the start" ([<game>] nightmare_from_start): the games whose Nightmare is locked
// until the story is beaten (Swap Force, Trap Team, Imaginators). SuperChargers offers it at once; Spyro's Adventure and Giants
// have none.
bool NightmareFromStartOffered(std::string_view gameId);

// Whether the Extras tab offers "Shared pickups" ([<game>] share_pickups, on by default): Spyro's Adventure, whose gold,
// experience and food go to the player who picks them up only; the later games share them.
bool SharePickupsOffered(std::string_view gameId);
// Whether the Extras tab offers "Players 3 and 4" ([<game>] four_players, off by default): Spyro's Adventure and Trap
// Team, whose games have two players; the game adds two more.
bool FourPlayersOffered(std::string_view gameId);
// Whether the Extras tab offers "HUD position" ([<game>] hud_edge, 0-100, 0 by default): Spyro's Adventure, whose players'
// panels the game moves toward the screen's corners.
bool HudEdgeOffered(std::string_view gameId);
// The cheats the Game tab offers for a game ([<game>] cheats, shared/cheats.h bits): those its hooks know (the game's
// adapter, game::Adapter::cheats in the forge). The game ignores any other.
uint32_t CheatsOffered(std::string_view gameId);
// What `key` ("cheat_xp" or "cheat_gold") multiplies a game's gains by: until chosen, 0.10.3's "cheat_multiplier" for both.
uint32_t CheatFactor(const LauncherConfig& config, const std::string& gameId, const std::string& key);
// A saved resolution_scale as the game takes it: 1 to 10, else 0 (Auto: missing, "auto", or any value outside the list the page
// offers). The page shows it and PLAY passes it on, so they agree.
int ResolutionScaleOf(std::string_view value);
// [<game>.video] window_size, "<width>x<height>": the game's window at start (windowed); empty or missing: the size it had
// when the game last closed. A smaller size than the game's minimum is raised to it, as the game does.
inline constexpr int MinWindowWidth = 640, MinWindowHeight = 360;
bool WindowSizeOf(std::string_view value, int& width, int& height);
// PLAY: the game's copy replaces [video]; a resolution_scale the page does not offer is dropped (the game picks Auto); custom
// texture packs and the dump are off (texture_packs=0, texture_dump=0: greyed on the page until they come).
void ApplyGameVideo(LauncherConfig& config, std::string_view gameId);
// The game ended: [video] (what the runtime may have changed) is the game's copy again.
void StoreGameVideo(LauncherConfig& config, std::string_view gameId);

// Once per settings file ([launcher] frame_rates=1 says it was done): the frame rates 0, 120, 144 and 240, which older versions
// accepted and ran as 60, become 60 in [video] and [<game>.video], so an update does not change what a player had. Once more for
// 0.9.4, which offers 30 and 60 only (frame_rates_cap=1): the same values and "display" become 60.
void MigrateFrameRates(LauncherConfig& config);

// The highest frame rate a game is offered: 60 for every game (0.9.4: the pages list 30 and 60 only; the runtime reads a higher
// value as 60). Giants was first: its summon cutscene lasts 10 % less above 60.
unsigned MaxFrameRate(std::string_view gameId);

// What a game keeps in its folder (<data>/SSA, <data>/Giants), told apart for the delete and uninstall buttons.
struct GameFolders
{
    std::filesystem::path game;  // the game's folder
    std::filesystem::path saves; // its saves (ARKEYAN_SAVE_DIR, else <game>/saves); the backups are <saves>-backup
    // The player's portal.txt, achievements.txt and playtime.txt: the active profile's folder for the game; empty: `game`.
    std::filesystem::path player;
    // Its built game, textures-hd and gamedata when the Games folder is set (<games folder>/<Game>); empty or `game`: none.
    std::filesystem::path files;
};
GameFolders FoldersOf(std::string_view gameId);

// Sizes shown before anything is deleted.
struct GameDataSizes
{
    uint64_t saves = 0; // the saves, their backups and the seats of the next session (portal.txt)
    uint64_t caches = 0; // the shader cache, the art cache, the portraits, the logs: rebuilt by the game
    uint64_t installed = 0; // the built game and the rest of the folder, what uninstalling frees
};
GameDataSizes MeasureGameData(const GameFolders& folders);

struct DataResult
{
    bool ok = true;
    uint64_t freed = 0;
    std::string error; // why nothing happened (the game runs), or the first thing that could not go
};

// Caches only: nothing the player made. Refused while the game runs.
DataResult ClearGameCaches(const GameFolders& folders);
// The saves, their backups, the seats of the next session and the caches. Kept: the built game, the disc, the settings,
// the textures folder, and the shared figure collection (it is not in the game's folder).
DataResult DeleteGameData(const GameFolders& folders);
// The built game and its install logs go, in both folders (`game` and `files`); the saves, backups, seats, textures, the
// copied game data, the art cache and any disc image (or a folder holding one) stay, so installing again brings the player
// back to where they were. Also forgets what the settings file knows of the build ([install.<sha>]).
DataResult UninstallGame(const GameFolders& folders, LauncherConfig& config);
// A disc image: any .iso, .xiso, .rvz, .wua or .xapk, or one of `images` (the settings' iso= paths). No uninstall deletes one.
bool IsDiscImage(const std::filesystem::path& path, const std::vector<std::filesystem::path>& images);

bool GameIsRunning(const GameFolders& folders);
