// Arkeyan Launcher: shows the launcher; PLAY starts the game runtime from the window, which stays open (game_run.h, GameSession).
#include "shared/collection/datadir.h"
#include "launcher/android_app.h"
#include "launcher/disc_check.h"
#include "launcher/edition_file.h"
#include "launcher/game_install.h"
#include "launcher/game_run.h"
#include "launcher/game_settings.h"
#include "launcher/gpu_check.h"
#include "launcher/launcher.h"
#include "launcher/launcher_log.h"
#include "launcher/portal_driver.h"
#include "launcher/portal_toys_client.h"
#include "launcher/prepare.h"
#include "launcher/problem_report.h"
#include "launcher/shortcut.h"
#include "launcher/single_instance.h"
#include "launcher/updater.h"
#include "launcher/ui/launcher_ui.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <string>

int main(int argc, char** argv)
{
    // The launcher started again by itself for a real portal's toys while no game runs (App::UpdatePortalToys).
    if (argc == 2 && std::string(argv[1]) == "--portal-toys")
        return PortalToysMain();
    // ... and for what this device's graphics card can do (App::GpuWarningFirst).
    if (argc == 2 && std::string(argv[1]) == "--gpu-check")
        return gpucheck::Main();
    // ... and, as administrator, for an Xbox 360 portal's driver (App::DrawPortalResult).
    if (argc == 2 && std::string(argv[1]) == "--portal-driver")
        return portaldriver::Main();
    LauncherArguments arguments = ParseLauncherArguments(argc, argv);
    if (arguments.help)
    {
        fprintf(stderr, "%s\n", LauncherUsage());
#ifdef _WIN32
        SDL_ShowSimpleMessageBox(
            SDL_MESSAGEBOX_INFORMATION, "Arkeyan Launcher", LauncherUsage(), nullptr); // a Windows app has no console
#endif
        return 0;
    }
    for (const std::string& unknown : arguments.unknown)
        fprintf(stderr, "launcher: ignoring the option %s (--help lists them)\n", unknown.c_str());
    if (!arguments.discDigest.empty())
    {
        const disccheck::Digest digest = disccheck::ComputeDigest(arguments.discDigest);
        if (digest.outcome != disccheck::Digest::Outcome::Done)
        {
            fprintf(stderr, "launcher: --disc-digest: can't read %s%s%s\n", arguments.discDigest.c_str(),
                digest.file.empty() ? "" : ": ", digest.file.c_str());
            return 1;
        }
        printf("%s  %llu files, %llu bytes\n", digest.sha256.c_str(), (unsigned long long)digest.files,
            (unsigned long long)digest.bytes);
        return 0;
    }
    if (!arguments.editionFile.empty())
    {
        const std::string text = MakeEditionFile(arguments.editionFile, {}).text;
        fwrite(text.data(), 1, text.size(), stdout);
        return 0;
    }
    if (arguments.prepare)
        return RunPrepare(arguments);
    SetRunChoices(arguments.run);
    UseRecompLauncherData();
    datadir::ApplyPortable(); // portable.txt beside the launcher: its data folder, the games' too
    // The Toy Box window: the launcher started again by itself for the game running, beside the one launcher (it holds no
    // lock, starts no game and checks no update; docs/toybox_window.md).
    if (!arguments.toybox.empty())
    {
        const GameInfo* toyboxGame = FindGame(arguments.toybox);
        if (toyboxGame == nullptr)
        {
            fprintf(stderr, "launcher: --toybox: no game called \"%s\"\n", arguments.toybox.c_str());
            return 1;
        }
        std::string toyboxConfigPath = LauncherConfigPath();
        LauncherConfig toyboxConfig = LoadLauncherConfig(toyboxConfigPath);
        LauncherOptions toyboxOptions;
        toyboxOptions.toybox = toyboxGame->id;
        RunLauncherWindow(*toyboxGame, toyboxConfigPath, toyboxConfig, {}, nullptr, nullptr, toyboxOptions);
        SDL_Quit();
        return 0;
    }
    // One launcher per data folder, decided before any window, update check or file write: a second start hands its
    // request (come to the front; a shortcut's game to play) to the one running and exits (single_instance.h).
#if !defined(__ANDROID__) // Android runs one process per app, and its shared storage has no flock
    single_instance::Lock instance;
    if (!instance.Acquire(datadir::Root(), arguments.afterUpdate ? 10000 : 0))
    {
        single_instance::Request request;
        request.kind = single_instance::Request::Kind::Focus;
        if (arguments.play && FindGame(arguments.game) != nullptr)
            request = { single_instance::Request::Kind::Play, arguments.game };
        if (single_instance::HandOver(instance, datadir::Root(), request))
        {
            fprintf(stderr, "launcher: already running for %s: handed it the request\n",
                datadir::Text(datadir::Root()).c_str());
            return 0;
        }
    }
#endif
    fprintf(stderr, "launcher: Arkeyan Launcher %s\n", LauncherVersion().c_str()); // which build a report came from
    datadir::MigrateOnce(); // the older folders into <data root> (docs/install.md), before any path is used
    launcherlog::Start(GameLogFolder());
    SDL_Log("launcher: Arkeyan Launcher %s", LauncherVersion().c_str());
#if defined(__ANDROID__)
    androidapp::LogDevice();
#endif
    std::string configPath = LauncherConfigPath();
    LauncherConfig config = LoadLauncherConfig(configPath);
    MigrateFrameRates(config);
    ApplyGamesFolder(config); // [launcher] games=: the builder and the games find their files there too

    // Shortcuts made by a launcher called Skylauncher start this one and carry its name. Under RecompLauncher nothing is
    // written outside its folders, and shortcuts go through it.
    if (!ManagedByRecompLauncher())
    {
        std::vector<std::pair<std::string, std::string>> shortcutGames;
        for (const GameInfo& info : g_games)
            if (FindEnabledGame(info.id, config) != nullptr)
                shortcutGames.emplace_back(info.id, info.name);
        RefreshShortcuts(DesktopFolder(), shortcutGames, SelfExecutable());
    }

    // RecompLauncher has a tile for a game hidden here too: played there, it is shown again.
    if (arguments.play && ManagedByRecompLauncher() && FindGame(arguments.game) != nullptr &&
        FindEnabledGame(arguments.game, config) == nullptr)
        config["launcher"]["hidden_games"] = HiddenGamesWith(config, arguments.game, false);

    // The game last shown ([launcher] game=), else DefaultGame. Picking another game in the sidebar switches the
    // window to it in place; the game that was shown when PLAY was pressed is the one that runs.
    const GameInfo* game = arguments.game.empty() ? FindEnabledGame(config["launcher"]["game"], config)
                                                  : FindEnabledGame(arguments.game, config);
    if (!arguments.game.empty() && game == nullptr)
        fprintf(stderr, "launcher: no game called \"%s\" (see --help)\n", arguments.game.c_str());
    if (game == nullptr)
        game = FindEnabledGame(config["launcher"]["game"], config);
    if (game == nullptr)
        game = DefaultGame(config);
    if (game == nullptr)
        return 1;
    std::string installed;
    LauncherOptions options;
    options.openGame = !arguments.game.empty() && FindEnabledGame(arguments.game, config) != nullptr;
    options.play = arguments.play && (arguments.game.empty() || FindEnabledGame(arguments.game, config) != nullptr);
    options.startGames = true;
    options.requests = true;
    std::string chosen =
        RunLauncherWindow(*game, configPath, config, config[game->id]["iso"], &installed, &game, options);
    if (chosen.empty())
        return PlayExitCode();

    // A screenshot script that plays (ARKEYAN_LAUNCHER_TEST_PLAY) returns its choice: the game runs here, the window closed. PLAY
    // itself starts the game from the window, which stays (GameSession).
    GameLaunch launch = PrepareGameLaunch(*game, config, configPath, installed);
    if (launch.runtime.empty())
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, game->name, launch.error.c_str(), nullptr);
        return 1;
    }
    for (const auto& [name, value] : launch.variables)
        SetGameVariable(name.c_str(), value.c_str());
    GameRunResult run = RunGame(launch.runtime, game->platform == GamePlatform::Xbox360 ? chosen : std::string());
    // The game's own menu (F3) writes [<game>.video] and [<game>.audio] itself, and they win over [video]: nothing is copied back.
    if (!run.started)
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, game->name, run.error.c_str(), nullptr);
        return 1;
    }
    if (run.exitCode != 0)
        ShowGameStopped(*game, run.exitCode, configPath, LoadLauncherConfig(configPath), chosen);
    SDL_Quit();
    return 0;
}
