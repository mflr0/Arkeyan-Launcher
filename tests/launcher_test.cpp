// Checks the launcher's disc verification and settings file without showing any UI.
// usage: ArkeyanRuntimeLauncherTest <game disc .iso> <scratch dir> [<damaged copy of the image>...]
#include "test_env.h"
#include "launcher/console_file.h"
#include "launcher/disc_check.h"
#include "launcher/edition_file.h"
#include "atomic_write_checks.h"
#include "launcher/portal_status.h"
#include "launcher/env.h"
#include "launcher/game_install.h"
#include "launcher/game_keys.h"
#include "launcher/install_checklist.h"
#include "launcher/game_run.h"
#include "launcher/shortcut.h"
#include "launcher/game_progress.h"
#include "launcher/launcher.h"
#include "launcher/prepare.h"
#include "launcher/problem_report.h"
#include "shared/log_text.h"
#include "launcher/save_transfer.h"
#include "shared/art/stfs.h"
#include "shared/collection/datadir.h"
#include "launcher/updater.h"
#include "assets/launcher_assets.h"
#include "shared/art/game_art.h"
#include "shared/collection/icons.h"
#include "shared/collection/save_backup.h"
#include "shared/collection/upgrades.h"
#include "shared/collection/json.h"
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/launcher_ui.h"
#include "launcher/ui/collection_model.h"
#include "launcher/ui/collection_page.h"
#include "launcher/ui/hold_confirm.h"
#include "shared/figures/figure_icons.h"
#include "shared/vfs.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <random>
#include <tuple>
#include <set>
#include <fmt/format.h>
#include <SDL3/SDL.h>
#include <stb_image_write.h>
#include "fake_game.h"
#if defined(_WIN32)
#include <process.h>
#define getpid _getpid
#else
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{
    int g_failures = 0;

#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    const char* StatusName(GameSourceStatus status)
    {
        switch (status)
        {
        case GameSourceStatus::Ok: return "Ok";
        case GameSourceStatus::NotFound: return "NotFound";
        case GameSourceStatus::Unreadable: return "Unreadable";
        case GameSourceStatus::Folder: return "Folder";
        case GameSourceStatus::NotXboxDisc: return "NotXboxDisc";
        case GameSourceStatus::NotXbox360Game: return "NotXbox360Game";
        case GameSourceStatus::Damaged: return "Damaged";
        case GameSourceStatus::WrongGame: return "WrongGame";
        case GameSourceStatus::WrongVersion: return "WrongVersion";
        }
        return "?";
    }

    GameSourceStatus Check(const std::filesystem::path& path)
    {
        GameSourceCheck check = CheckGameSource(path.string(), *FindGame("ssa"));
        EXPECT(check.status == GameSourceStatus::Ok || !check.message.empty());
        printf("  %-14s %s\n", StatusName(check.status), path.filename().string().c_str());
        if (!check.message.empty())
            printf("    -> %s\n", check.message.c_str());
        return check.status;
    }

    void Put32LE(uint8_t* p, uint32_t v)
    {
        p[0] = uint8_t(v);
        p[1] = uint8_t(v >> 8);
        p[2] = uint8_t(v >> 16);
        p[3] = uint8_t(v >> 24);
    }
    void Put32BE(uint8_t* p, uint32_t v)
    {
        p[0] = uint8_t(v >> 24);
        p[1] = uint8_t(v >> 16);
        p[2] = uint8_t(v >> 8);
        p[3] = uint8_t(v);
    }

    void WriteFile(const std::filesystem::path& path, const std::vector<uint8_t>& data)
    {
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), data.size());
    }

    // Minimal XDVDFS image (plain layout: volume descriptor at sector 32) whose root holds one file.
    void WriteDiscImage(const std::filesystem::path& path, const std::string& name, const std::vector<uint8_t>& file,
        uint32_t extraDeclaredSize = 0)
    {
        constexpr uint32_t Sector = 2048;
        std::vector<uint8_t> image(34 * Sector + file.size());
        memcpy(&image[32 * Sector], "MICROSOFT*XBOX*MEDIA", 20);
        Put32LE(&image[32 * Sector + 20], 33);
        Put32LE(&image[32 * Sector + 24], Sector);

        uint8_t* entry = &image[33 * Sector]; // no left/right subtrees
        Put32LE(entry + 4, 34);
        Put32LE(entry + 8, uint32_t(file.size()) + extraDeclaredSize);
        entry[12] = 0x80;
        entry[13] = uint8_t(name.size());
        memcpy(entry + 14, name.data(), name.size());

        memcpy(&image[34 * Sector], file.data(), file.size());
        WriteFile(path, image);
    }

    // XEX2 header carrying only the execution info.
    std::vector<uint8_t> FakeXex(uint32_t titleId, uint32_t mediaId, uint32_t version)
    {
        std::vector<uint8_t> xex(0x100);
        Put32BE(&xex[0x00], 0x58455832);
        Put32BE(&xex[0x14], 1);
        Put32BE(&xex[0x18], 0x00040006);
        Put32BE(&xex[0x1C], 0x40);
        Put32BE(&xex[0x40], mediaId);
        Put32BE(&xex[0x44], version);
        Put32BE(&xex[0x4C], titleId);
        return xex;
    }

    std::vector<uint8_t> RandomBytes(size_t size)
    {
        std::mt19937 random(1234);
        std::vector<uint8_t> data(size);
        for (uint8_t& byte : data)
            byte = uint8_t(random());
        return data;
    }

    std::string ResolveHeadless(std::vector<std::string> arguments)
    {
        arguments.insert(arguments.begin(), "SSARecomp");
        std::vector<char*> argv;
        for (std::string& argument : arguments)
            argv.push_back(argument.data());
        return ResolveGameSource(int(argv.size()), argv.data(), *FindGame("ssa"), false);
    }

    // The builder's events, then the fake kit (tests/fake_arkeyan_builder.c) run through the launcher's installer: a failure, then a success.
    void InstallChecks(const std::filesystem::path& scratch, const std::string& iso)
    {
        printf("Install:\n");
        InstallProgress progress;
        progress.Apply("@step disc Reading the disc", 100);
        progress.Apply("@progress 3 10", 150);
        progress.Apply("@log reading default.xex", 160);
        progress.Apply("@step compile Compiling the game", 200);
        progress.Apply("warning: not an event", 210);
        progress.Apply("@error compile failed\r", 300);
        EXPECT(progress.steps.size() == 2 && progress.steps[0].id == "disc" &&
               progress.steps[0].title == "Reading the disc");
        EXPECT(
            progress.steps[0].startedAt == 100 && progress.steps[0].endedAt == 200 && progress.steps[1].endedAt == 0);
        EXPECT(progress.done == 0 && progress.total == 0); // reset by the new step
        EXPECT(progress.error == "compile failed");
        EXPECT(progress.log.size() == 5);
        progress.Apply("@progress 7 9", 310);
        progress.Apply("@done /games/x/SSARecomp.exe", 400);
        EXPECT(progress.done == 7 && progress.total == 9 && progress.runtime == "/games/x/SSARecomp.exe" &&
               progress.steps[1].endedAt == 400);
        // A short movie pass that still installed the game: the launcher says so in its own words.
        InstallProgress warned;
        warned.Apply("@warn only 900 MB free on the game drive; about 5 GB are needed", 100);
        EXPECT(!warned.moviesIncomplete && warned.log.size() == 1);
        warned.Apply(
            "@warn movies-incomplete the movie pass (timed out) collected 6 of 7 required run-time shaders", 200);
        warned.Apply("@done /games/x/SSARecomp.exe", 300);
        EXPECT(warned.moviesIncomplete && warned.runtime == "/games/x/SSARecomp.exe" && warned.log.size() == 2);
        InstallProgress lookalike;
        lookalike.Apply("@warn movies-incompleteness", 100);
        EXPECT(!lookalike.moviesIncomplete);
        ui::Toasts toasts;
        toasts.Push("installed, with a warning", ui::ToastKind::Warning);
        toasts.Push("installed", ui::ToastKind::Success);
        EXPECT(toasts.Items().size() == 2 && toasts.Items()[0].until == 0 && toasts.Items()[1].until != 0);

        const auto replay = scratch / "android-install-replay";
        std::filesystem::create_directories(replay);
        auto replayInstall = [&](std::string_view events) {
            std::ofstream(replay / "install.log") << events;
            return ReadInstallLog(replay);
        };
        EXPECT(replayInstall("@done /games/x/finished game.apk\n").state == InstallProgress::State::Interrupted);
        const auto pending = replayInstall("@run-game /games/x/movies/run.txt\n"
                                           "@done /games/x/finished game.apk\n"
                                           "@apk-install 42 /games/x/finished game.apk\n");
        EXPECT(pending.state == InstallProgress::State::Interrupted && pending.runtime.empty() &&
               pending.apkSession == 42 && pending.pendingApk == "/games/x/finished game.apk");
        EXPECT(replayInstall("@apk-install 42 /games/x/finished game.apk\n"
                             "@apk-installed /games/x/movie pass.apk\n")
                .runtime.empty());
        EXPECT(replayInstall("@apk-install 42 /games/x/finished game.apk\n"
                             "@error Android refused the APK\n")
                   .state == InstallProgress::State::Failed);
        const auto installed = replayInstall("@apk-install 42 /games/x/finished game.apk\n"
                                             "@apk-installed /games/x/finished game.apk\n");
        EXPECT(installed.state == InstallProgress::State::Done && installed.runtime == "/games/x/finished game.apk" &&
               installed.apkSession < 0 && installed.pendingApk.empty());

        LauncherConfig config;
        RecordInstalledGame(config, "abc", (scratch / "missing").string(), "1");
        EXPECT(FindInstalledGame(config, "abc").runtime.empty()); // the built game is gone
        EXPECT(FindInstalledGame(config, "abc").kitVersion == "1");
        EXPECT(GameInstallFolder("abc").filename() == "SSA" && GameInstallFolder("abc") == GameInstallFolder("def"));
        SetActiveGame("giants"); // one folder per game, side by side in the data folder
        EXPECT(GameInstallFolder("abc").filename() == "Giants");
        EXPECT(GameInstallFolder("abc") != GameInstallFolder("def").parent_path() / "SSA");
        SetActiveGame("ssa");
        EXPECT(GameInstallFolder("abc").filename() == "SSA");

        config["launcher"]["kit"] = LAUNCHER_FAKE_KIT;
        std::optional<InstallKit> kit = FindInstallKit(config);
        EXPECT(kit && kit->version == "fake-1");
        auto run = [&](const char* fail) {
            if (fail != nullptr)
                SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL", fail, true);
            else
                SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
            GameInstaller installer;
            installer.Start(kit, iso, scratch / "game");
            while (installer.Running())
                SDL_Delay(20);
            return installer.Snapshot(1000);
        };
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY", "0", true);
        InstallProgress failed = run("shaders");
        EXPECT(
            failed.state == InstallProgress::State::Failed && failed.error.find("didn't compile") != std::string::npos);
        EXPECT(failed.steps.size() == 4 && failed.runtime.empty());
        // The housekeeping after a successful build: the work folder goes (arkeyan-work, or ssabuild-work left by a kit up to
        // 0.7.2), its logs stay, the log before is kept.
        std::filesystem::create_directories(scratch / "game" / "ssabuild-work" / "obj");
        {
            std::ofstream(scratch / "game" / "ssabuild-work" / "obj" / "big.o") << "object";
        }
        std::filesystem::create_directories(scratch / "game" / "arkeyan-work" / "logs");
        {
            std::ofstream(scratch / "game" / "arkeyan-work" / "logs" / "link.log") << "link ok";
        }
        InstallProgress done = run(nullptr);
        EXPECT(!std::filesystem::exists(scratch / "game" / "ssabuild-work") &&
               !std::filesystem::exists(scratch / "game" / "arkeyan-work"));
        EXPECT(std::filesystem::exists(scratch / "game" / "install.prev.log"));
        EXPECT(std::filesystem::exists(scratch / "game" / "install-logs" / "link.log"));
        EXPECT(done.state == InstallProgress::State::Done && done.steps.size() == 10);
        // The progress the install page reads carries every field: the movies warning, this machine's threads.
        EXPECT(!done.moviesIncomplete && done.threads > 0 && done.jobs > 0);
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_MOVIES_SHORT", "1", true);
        EXPECT(run(nullptr).moviesIncomplete);
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_MOVIES_SHORT");
        EXPECT(std::filesystem::path(done.runtime).filename().string().starts_with("SSARecomp"));
        EXPECT(std::filesystem::exists(scratch / "game" / "install.log"));
        // A game built by this launcher is marked; one without the mark is an older build (kit 0.3.0 or before).
        EXPECT(std::filesystem::exists(scratch / "game" / "layout.txt") &&
               !IsOlderLayoutBuild(done.runtime, scratch / "game"));
        std::filesystem::remove(scratch / "game" / "layout.txt");
        EXPECT(IsOlderLayoutBuild(done.runtime, scratch / "game"));
        EXPECT(!IsOlderLayoutBuild(scratch / "elsewhere" / "SSARecomp", scratch / "game")); // the player's own runtime
        MarkGameLayout(scratch / "game");
        printf("  fake kit: failure at step %zu, then built %s\n", failed.steps.size(), done.runtime.c_str());

        // After a failed build nothing is cleaned.
        std::filesystem::create_directories(scratch / "game" / "ssabuild-work");
        run("shaders");
        EXPECT(std::filesystem::exists(scratch / "game" / "ssabuild-work"));
        std::filesystem::remove_all(scratch / "game" / "ssabuild-work");

        // Older kits and extracted compiler archives, in a scratch data folder.
        {
            namespace fs = std::filesystem;
            fs::path data = scratch / "data";
            SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_DATA", data.string().c_str(), true);
            for (const char* tag : { "v0.2.0", "v0.3.0", "v0.10.0", "notes", ".download" })
            {
                fs::create_directories(data / "kit" / tag);
                std::ofstream(data / "kit" / tag / "SSABuild") << tag;
            }
            fs::create_directories(data / "toolchains" / "llvm-mingw-x");
            std::ofstream(data / "toolchains" / "llvm-mingw-x" / "ssabuild-ready.txt") << "ok";
            std::ofstream(data / "toolchains" / "llvm-mingw-x.zip") << "zip";
            std::ofstream(data / "toolchains" / "other.zip") << "not extracted";
            CleanAfterInstall(data / "SSA");
            EXPECT(fs::exists(data / "kit" / "v0.2.0")); // another game may be building with it: RemoveOlderKits, later
            RemoveOlderKits(data / "kit" / "v0.3.0");
            EXPECT(!fs::exists(data / "kit" / "v0.2.0") && fs::exists(data / "kit" / "v0.3.0") &&
                   fs::exists(data / "kit" / "v0.10.0"));
            EXPECT(
                fs::exists(data / "kit" / "notes") && fs::exists(data / "kit" / ".download")); // not release tags: kept
            EXPECT(
                !fs::exists(data / "toolchains" / "llvm-mingw-x.zip") && fs::exists(data / "toolchains" / "other.zip"));
            // A kit that is not a downloaded one (next to the launcher) leaves them all alone.
            RemoveOlderKits(scratch / "elsewhere" / "v9.0.0");
            EXPECT(fs::exists(data / "kit" / "v0.3.0") && fs::exists(data / "kit" / "v0.10.0"));
            SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_DATA");
        }

        // Cancel stops the fake Arkeyan-Builder, slowed down so it is still running.
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY", "0.2", true);
        GameInstaller installer;
        installer.Start(kit, iso, scratch / "game");
        SDL_Delay(500);
        installer.Cancel();
        auto start = std::chrono::steady_clock::now();
        while (installer.Running())
            SDL_Delay(20);
        EXPECT(installer.Snapshot().state == InstallProgress::State::Cancelled);
        EXPECT(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
        EXPECT(!FindInstallKit({ { "launcher", { { "kit", (scratch / "nowhere").string() } } } }));
    }

    // The synced picture rule, without discs or player data: the same art on every page and at every icon size, the
    // figure's original game first, and the player's choices (every figure, one card, an own picture).
    void PictureChecks(const std::filesystem::path& scratch)
    {
        namespace fs = std::filesystem;
        std::map<std::string, std::string> saved;
        for (const char* name : { "ARKEYAN_DATA", "SKY_PORTRAITS", "SSA_PORTRAITS", "ARKEYAN_COLLECTION" })
            if (const char* value = getenv(name))
                saved[name] = value;
        TestSetEnv("ARKEYAN_DATA", (scratch / "picture-data").string().c_str());
        TestSetEnv("ARKEYAN_COLLECTION", (scratch / "picture-collection").string().c_str());
        TestUnsetEnv("ARKEYAN_PORTRAITS");
        TestUnsetEnv("SSA_PORTRAITS");
        collection::ForgetPictureFolders();
        const auto& catalogue = collection::Catalogue::Get();
        const auto* eruptor = catalogue.Find(9);
        const auto* top = catalogue.Find(2004);
        const auto* bottom = catalogue.Find(1004);
        EXPECT(eruptor != nullptr && top != nullptr && bottom != nullptr);
        // Compared as paths: Windows joins with '\\' where a test name holds '/' ("artworks/eruptor").
        auto same = [](const std::string& a, const std::string& b) {
            return fs::path(a).lexically_normal() == fs::path(b).lexically_normal();
        };
        auto write = [&](const char* game, const std::string& name, uint32_t color) {
            fs::path file = datadir::Game(game) / "portraits" / (name + ".png");
            fs::create_directories(file.parent_path());
            EXPECT(collection::SavePng({ 8, 8, std::vector<uint32_t>(64, color) }, file.string()));
            return file.string();
        };
        if (eruptor != nullptr && top != nullptr && bottom != nullptr)
        {
            std::string origin = write("ssa", "toy_eruptor_hud", 0xFF0000FFu);
            std::string artwork = write("giants", "artworks/eruptor", 0xFF00FF00u);
            std::string newest = write("trapteam", "9_0_eruptor", 0xFFFF0000u);
            // The hats' icons (#299): a game's portraits/hats, as the discs name them, the newest game's first; none for
            // a hat no disc has an icon of.
            EXPECT(collection::HatIconPath(6).empty() && collection::HatIconPath(47).empty());
            std::string olderHat = write("swapforce", "hats/haticon_pirate_materials", 0xFF0000FFu);
            collection::ForgetPictureFolders();
            EXPECT(same(collection::HatIconPath(6), olderHat));
            std::string newerHat = write("superchargers", "hats/haticon_pirate_materials", 0xFF00FF00u);
            collection::ForgetPictureFolders();
            EXPECT(same(collection::HatIconPath(6), newerHat) && collection::HatIconPath(266).empty());
            auto everywhere = [&](const std::string& expected, uint32_t color) {
                for (const char* game : { "ssa", "giants", "swapforce", "trapteam" })
                {
                    for (bool large : { false, true })
                        EXPECT(same(collection::PortraitPath(game, *eruptor, 0, large), expected));
                    EXPECT(same(collection::BestPicturePath(game, *eruptor), expected));
                }
                EXPECT(same(collection::DiscImagePath(*eruptor), expected));
                for (int size : { 32, 128, 256 })
                {
                    bool fromDisc = false;
                    auto icon = collection::Icon(eruptor, collection::VariantKind::Base, size, &fromDisc);
                    EXPECT(fromDisc && icon.width == size && icon.rgba[size * size / 2] == color);
                }
            };
            everywhere(origin, 0xFF0000FFu); // Eruptor came with Spyro's Adventure
            uint64_t generation = collection::PictureGeneration();
            EXPECT(collection::SetPicturesDefault(collection::PicturesNewest));
            EXPECT(collection::PicturesDefault() == collection::PicturesNewest);
            EXPECT(collection::PictureGeneration() != generation); // the pages read their pictures again
            everywhere(newest, 0xFFFF0000u);
            EXPECT(collection::SetPicturesDefault(collection::PicturesOrigin));
            // One card's game, read back; Giants has only an artwork of it.
            EXPECT(collection::SetPictureChoice(9, 0, "giants") && collection::PictureChoice(9, 0) == "giants");
            everywhere(artwork, 0xFF00FF00u);
            EXPECT((collection::PictureGames(*eruptor, 0) == std::vector<std::string>{ "ssa", "giants", "trapteam" }));
            // The player's own picture, from a file as the sheet's "Choose a picture..." reads it.
            const fs::path mine = scratch / "my eruptor.png";
            EXPECT(collection::SavePng({ 30, 20, std::vector<uint32_t>(600, 0xFFFFFF00u) }, mine.string()));
            EXPECT(collection::SetOwnPicture(9, 0, launcher_ui::ReadPicture(mine.string())));
            EXPECT(collection::PictureChoice(9, 0) == collection::PictureOwn);
            everywhere(collection::OwnPicturePath(9, 0), 0xFFFFFF00u);
            EXPECT(launcher_ui::ReadPicture((scratch / "not-a-picture.png").string()).Empty());
            EXPECT(collection::RemoveOwnPicture(9, 0) && collection::PictureChoice(9, 0).empty());
            everywhere(origin, 0xFF0000FFu);
            std::string variant = write("giants", "eruptor_lightcore", 0xFF00FFFFu);
            EXPECT(same(collection::PortraitPath("ssa", *eruptor, 0x1206), variant));
            EXPECT(same(collection::BestPicturePath("trapteam", *eruptor, 0x1206), variant));
            std::string upper = write("swapforce", "artworks/fireknightbody_wii_material", 0xFF0000FFu);
            std::string lower = write("swapforce", "artworks/fireknightlegs_wii_material", 0xFF00FF00u);
            EXPECT(!collection::SwapperPicture(*top, 0, *bottom, 0).Empty());
            EXPECT(same(collection::HalfPicturePath(*top), upper) && same(collection::HalfPicturePath(*bottom), lower));
            std::string darkWhole = write("swapforce", "collection_fireknight_dark", 0xFF00FFFFu);
            EXPECT(same(collection::HalfPicturePath(*top, 0x2402), darkWhole));
            EXPECT(collection::SwapperPicture(*top, 0x2402, *bottom, 0x2402).Empty());
            fs::remove(darkWhole);
            std::string whole = write("trapteam", "2004_8192_blastzone", 0xFFFF0000u);
            fs::remove(lower);
            EXPECT(same(collection::HalfPicturePath(*bottom), whole) &&
                   same(collection::PortraitPath("ssa", *bottom), whole));
            EXPECT(collection::SwapperPicture(*top, 0, *bottom, 0).Empty());
            fs::remove(upper);
            lower = write("swapforce", "artworks/fireknightlegs_wii_material", 0xFF00FF00u);
            EXPECT(same(collection::HalfPicturePath(*top), whole) && same(collection::HalfPicturePath(*bottom), lower));
            EXPECT(collection::SwapperPicture(*top, 0, *bottom, 0).Empty());
            fs::remove(lower);
            EXPECT(same(collection::HalfPicturePath(*top), whole) && same(collection::HalfPicturePath(*bottom), whole));
            fs::remove(whole);
            // Not a swapper: the large picture is Swap Force's complete collection icon, not the half-length face-off
            // portrait an older version left in the cache.
            if (const auto* zook = catalogue.Find(25); zook != nullptr)
            {
                std::string faceOff = write("swapforce", "artworks/zook_fullscreen_materials", 0xFF0000FFu);
                EXPECT(collection::BestPicturePath("swapforce", *zook).empty());
                std::string icon = write("swapforce", "collection_zook_normal", 0xFF00FF00u);
                EXPECT(same(collection::BestPicturePath("swapforce", *zook), icon));
                fs::remove(icon);
                fs::remove(faceOff);
            }
            else
                EXPECT(!"no Zook in the catalogue");
            // A Magic Trap holding Chompy Mage: the trap's picture with the villain's at its bottom, centred.
            if (const auto* trap = catalogue.Find(210); trap != nullptr)
            {
                std::string trapPicture = write("trapteam", "210_12290", 0xFFFF0000u);
                EXPECT(collection::TrapPicture(*trap, 0x3002, 1, trapPicture).Empty()); // no villain picture yet
                write("trapteam", "1001_villaincaptured", 0xFF00FF00u);
                collection::ForgetPictureFolders();
                EXPECT(collection::TrapPicture(*trap, 0x3002, 0, trapPicture).Empty());
                auto held = collection::TrapPicture(*trap, 0x3002, 1, trapPicture);
                EXPECT(held.width == 8 && held.rgba.size() == 64 && held.rgba[5 * 8 + 3] == 0xFF00FF00u &&
                       held.rgba[6 * 8 + 4] == 0xFF00FF00u && held.rgba[0] == 0xFFFF0000u);
            }
            else
                EXPECT(!"no Magic Trap in the catalogue");
            for (const auto* toy : { top, bottom, catalogue.Find(100) })
            {
                bool fromDisc = true;
                auto icon = collection::Portrait("ssa", toy, collection::VariantKind::Base, 64, 0, &fromDisc);
                EXPECT(!fromDisc && !icon.Empty() &&
                       std::any_of(icon.rgba.begin(), icon.rgba.end(), [](uint32_t pixel) { return pixel >> 24; }));
                EXPECT(!figures::GenerateIcon(toy, collection::VariantKind::Base, 64).empty());
            }
        }
        for (const char* name : { "ARKEYAN_DATA", "SKY_PORTRAITS", "SSA_PORTRAITS", "ARKEYAN_COLLECTION" })
            if (auto it = saved.find(name); it != saved.end())
                TestSetEnv(name, it->second.c_str());
            else
                TestUnsetEnv(name);
        collection::ForgetPictureFolders();
    }

    // The collection: ArkeyanRuntime's library (src/shared/collection) and the launcher's model over it, in a scratch folder
    // (ARKEYAN_COLLECTION, ARKEYAN_SAVE_DIR, ARKEYAN_MIGRATE_FROM): never the player's own.
    // Copies off, a real portal's swapper halves: Wash Zone then Blast Buckler, each bottom read before its top, stay as
    // built (not as the sold Wash Buckler and Blast Zone); a link holds while its halves stay.
    void SwapperPairChecks()
    {
        auto half = [](uint16_t type, const char* file) {
            collection::Figure f = collection::FigureOf(figures::CreateFigure(type, 0));
            f.file = file;
            return f;
        };
        collection::Figure zone = half(1015, "z"), wash = half(2004, "w"), buckler = half(1004, "k"),
                           blast = half(2015, "b");
        EXPECT(wash.IsSwapTop() && zone.IsSwapBottom());
        launcher_ui::CollectionPage::PairHalvesBySlot({ { 0, &zone }, { 1, &wash }, { 2, &buckler } });
        EXPECT(wash.partner == "z" && zone.partner == "w" && buckler.partner.empty());
        launcher_ui::CollectionPage::PairHalvesBySlot({ { 0, &zone }, { 1, &wash }, { 2, &buckler }, { 3, &blast } });
        EXPECT(wash.partner == "z" && zone.partner == "w" && blast.partner == "k" && buckler.partner == "b");
        // Its top lifted: the bottom is on its own again.
        launcher_ui::CollectionPage::PairHalvesBySlot({ { 2, &buckler } });
        EXPECT(buckler.partner.empty());
    }

    void CollectionChecks(const std::filesystem::path& scratch)
    {
        namespace fs = std::filesystem;
        fs::path folder = scratch / "collection", legacy = scratch / "legacy", save = scratch / "save";
        fs::create_directories(legacy);
        fs::create_directories(save);
        TestSetEnv("ARKEYAN_COLLECTION", folder.string().c_str());
        TestSetEnv("ARKEYAN_SAVE_DIR", save.string().c_str());
        TestSetEnv("ARKEYAN_MIGRATE_FROM", legacy.string().c_str());
        TestSetEnv("ARKEYAN_LAUNCHER_INI", "");
        auto dump = [&](const fs::path& at, uint16_t type) {
            FigureData data = figures::CreateFigure(type, 0);
            WriteFile(at, std::vector<uint8_t>(data.begin(), data.end()));
            return at;
        };
#ifdef _WIN32
        long long otherPid = 0; // no parent process to borrow: the lock checks are skipped
#else
        long long otherPid = getppid(); // a live process that is not this one
#endif
        auto bytesOf = [](const fs::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::vector<char>(std::istreambuf_iterator<char>(in), {});
        };

        EXPECT(fs::path(collection::Folder()) == folder);
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        EXPECT(catalogue.Games().size() == 20 && catalogue.Accepts("battlegrounds", 2012) &&
               !catalogue.Accepts("battlegrounds", 200) && catalogue.Accepts("lostislands", 450) &&
               !catalogue.Accepts("lostislands", 200) && catalogue.Accepts("cloudpatrol", 200) &&
               !catalogue.Accepts("cloudpatrol", 450) && catalogue.Accepts("ssa", 14) &&
               catalogue.FindGame("ssa")->seats.size() == 4);
        // What Add a figure offers: Trap Team lists Dark Wildfire among Wildfire's versions; SuperChargers' racing villains
        // and their vehicles work in SuperChargers and Imaginators only.
        {
            const collection::Toy* wildfire = catalogue.Find(458);
            bool dark = false;
            for (const collection::Variant* version :
                wildfire ? catalogue.VersionsFor("trapteam", *wildfire) : std::vector<const collection::Variant*>())
                dark = dark || (version->id == 0x3402 && version->name == "Dark Wildfire");
            EXPECT(dark);
            EXPECT(catalogue.Find(3440) && catalogue.Find(3440)->category == collection::Category::Villain &&
                   catalogue.Accepts("superchargers", 3440) && catalogue.Accepts("imaginators", 3470) &&
                   !catalogue.Accepts("trapteam", 3440));
        }
        // Sorted by game, Spyro's Adventure's four minis are in its section, Giants' own (Barkley) in Giants'.
        for (const auto& [type, game] : { std::pair(505, "ssa"), std::pair(514, "ssa"), std::pair(519, "ssa"),
                 std::pair(526, "ssa"), std::pair(540, "giants") })
        {
            const collection::Toy* mini = catalogue.Find(uint16_t(type));
            const collection::Game* origin = mini ? catalogue.Origin(*mini, 0) : nullptr;
            EXPECT(origin != nullptr && origin->id == game);
        }

        // SuperChargers and Imaginators take a trap on its own seat, and refuse the Wii-only toys: Clown Cruiser, Barrel
        // Blaster and their drivers.
        for (const char* id : { "superchargers", "imaginators" })
        {
            const collection::Game* game = catalogue.FindGame(id);
            bool trapSeat = false;
            for (const collection::Seat& seat : game ? game->seats : std::vector<collection::Seat>())
            {
                collection::Figure trap;
                trap.type = 210;
                trap.toy = catalogue.Find(trap.type);
                trapSeat = trapSeat || (seat.id == "trap" && launcher_ui::SeatAccepts(seat, trap));
            }
            EXPECT(trapSeat && catalogue.Accepts(id, 210));
            // Add a figure from Player 1's +: every family the seat takes, nothing else.
            const collection::Seat* p1 = nullptr;
            for (size_t i = 0; game != nullptr && i < game->seats.size(); i++)
                if (game->seats[i].id == "p1")
                    p1 = &game->seats[i];
            const collection::Toy* core = catalogue.Find(16);
            const collection::Toy* giant = nullptr;
            for (const collection::Toy& toy : catalogue.Toys())
                if (toy.category == collection::Category::Giant && giant == nullptr)
                    giant = &toy;
            EXPECT(p1 != nullptr && core != nullptr && giant != nullptr && catalogue.Find(210) != nullptr);
            if (p1 != nullptr && core != nullptr && giant != nullptr && catalogue.Find(210) != nullptr)
                EXPECT(launcher_ui::SeatTakes(*p1, *core) && launcher_ui::SeatTakes(*p1, *giant) &&
                       !launcher_ui::SeatTakes(*p1, *catalogue.Find(210)));
            // Vehicle 1 takes Shark Tank, never a racing villain's vehicle (Toaster Bomber): the game crashes once one
            // arrives outside a race.
            const collection::Seat* v1 = nullptr;
            for (size_t i = 0; game != nullptr && i < game->seats.size(); i++)
                if (game->seats[i].id == "vehicle1")
                    v1 = &game->seats[i];
            const collection::Toy* tank = catalogue.Find(3225);
            const collection::Toy* bomber = catalogue.Find(3470);
            EXPECT(v1 != nullptr && tank != nullptr && bomber != nullptr);
            if (v1 != nullptr && tank != nullptr && bomber != nullptr)
                EXPECT(launcher_ui::SeatTakes(*v1, *tank) && !launcher_ui::SeatTakes(*v1, *bomber));
            EXPECT(!catalogue.Accepts(id, 3233) && !catalogue.Accepts(id, 3240));
            EXPECT(!catalogue.Accepts(id, 3423) && !catalogue.Accepts(id, 3424));
        }

        // Migration: copied, never moved; a second pass copies nothing.
        dump(legacy / "014 Gill Grunt.sky", 14);
        dump(legacy / "016 Spyro.sky", 16);
        dump(legacy / "200 Anvil Rain.sky", 200);
        std::vector<char> before = bytesOf(legacy / "014 Gill Grunt.sky");
        collection::Migration migration = collection::Migrate(collection::LegacyFolder());
        EXPECT(migration.copied == 3 && migration.failed == 0);
        EXPECT(fs::exists(legacy / "014 Gill Grunt.sky") && bytesOf(legacy / "014 Gill Grunt.sky") == before);
        EXPECT(bytesOf(folder / "014 Gill Grunt.sky") == before);
        EXPECT(collection::Migrate(collection::LegacyFolder()).copied == 0);

        // A figure: stats, level, the nickname, backups, restore.
        std::string gill = collection::PathOf("014 Gill Grunt.sky");
        collection::Figure figure;
        EXPECT(collection::Read(gill, figure) && figure.toy != nullptr && figure.toy->name == "Gill Grunt" &&
               figure.state == figures::AreaState::Blank);
        EXPECT(collection::UntouchedStarter(figure));
        figure.stats.experience = 2500;
        figure.stats.gold = 1234;
        figures::SetNicknameUtf8(figure.stats, "Splash");
        std::string error;
        EXPECT(collection::WriteStats(gill, figure.stats, &error));
        EXPECT(collection::Read(gill, figure) && figure.state == figures::AreaState::Valid && figure.level == 3 &&
               figure.stats.gold == 1234 && figures::NicknameUtf8(figure.stats) == "Splash");
        {
            // The gold bank: gold leaves the figure for collection.json, the Collection page reads the balance.
            EXPECT(collection::DepositGold(gill, 234) && collection::BankGold() == 234 &&
                   collection::Read(gill, figure) && figure.stats.gold == 1000);
            launcher_ui::CollectionModel banked;
            banked.Load();
            EXPECT(banked.bankGold == 234);
            EXPECT(collection::WithdrawGold(gill, 234) && collection::BankGold() == 0 &&
                   collection::Read(gill, figure) && figure.stats.gold == 1234);
        }
        {
            // A made creation crystal reads, and sorts, by its creation's name first.
            std::string made = collection::Create(682, 0x5202);
            figures::CrystalStats creation;
            creation.name = "ZAPPER";
            creation.battleClass = 7;
            collection::Figure crystal;
            EXPECT(collection::WriteCrystal(made, creation) && collection::Read(made, crystal) &&
                   collection::CardName({ &crystal, nullptr }) == "ZAPPER (Air Angel Crystal)");
            // Edit like a Skylander: level, gold and upgrades saved, the creation kept.
            figures::CrystalStats edit;
            EXPECT(collection::ReadCrystal(made, edit) == figures::AreaState::Valid);
            edit.experience = figures::CrystalLevelExperience(30);
            edit.gold = 4321;
            edit.upgrades = 0x0801; // the first elemental upgrade and the Soul Gem
            figures::CrystalStats back;
            EXPECT(collection::WriteCrystal(made, edit) &&
                   collection::ReadCrystal(made, back) == figures::AreaState::Valid &&
                   figures::CrystalLevel(back.experience) == 30 && back.gold == 4321 && back.upgrades == 0x0801 &&
                   back.battleClass == 7 && back.name == "ZAPPER");
            EXPECT(collection::Delete(made) && collection::Trash().size() == 1 &&
                   collection::DeleteForGood(collection::Trash().front().id));
        }
        {
            // A trap's villain set to None: every villain goes, the hidden ones too, and the backup brings them back.
            const std::string trap = collection::Create(211, 0x3002);
            collection::Figure held;
            EXPECT(collection::SetTrapVillain(trap, 19, true) && !collection::HoldsHiddenVillains(trap));
            EXPECT(collection::SetTrapVillain(trap, 9, false) && collection::HoldsHiddenVillains(trap));
            EXPECT(collection::SetTrapVillain(trap, 0, false) && collection::Read(trap, held) &&
                   held.state == figures::AreaState::Blank && held.stats.villain == 0 && held.type == 211 &&
                   held.variant == 0x3002 && !collection::HoldsHiddenVillains(trap));
            EXPECT(collection::Restore(trap, collection::Backups(trap).front()) && collection::Read(trap, held) &&
                   held.stats.villain == 9 && collection::HoldsHiddenVillains(trap));
            EXPECT(collection::SetTrapVillain(trap, 0, false) && collection::SetTrapVillain(trap, 19, false) &&
                   collection::Read(trap, held) && held.stats.villain == 19 && !held.stats.villainEvolved);
            EXPECT(collection::Delete(trap) && collection::DeleteForGood(collection::Trash().front().id));
        }
        EXPECT(!collection::Backups(gill).empty());
        std::string backup = collection::Backup(gill);
        EXPECT(!backup.empty() && collection::Backups(gill).size() >= 2);
        figure.stats.gold = 9;
        EXPECT(collection::WriteStats(gill, figure.stats));
        EXPECT(collection::Restore(gill, backup) && collection::Read(gill, figure) && figure.stats.gold == 1234);
        EXPECT(collection::ResetToNew(gill) && collection::Read(gill, figure) &&
               figure.state == figures::AreaState::Blank);

        // The folder's other jobs: label, favorite, duplicate, trash, import.
        EXPECT(collection::SetLabel(gill, "Splash's") && collection::SetFavourite(gill, true));
        EXPECT(collection::Read(gill, figure) && figure.label == "Splash's" && figure.favourite &&
               figure.DisplayName() == "Splash's");
        std::string copy = collection::Duplicate(gill);
        EXPECT(!copy.empty() && fs::exists(copy));
        EXPECT(collection::Delete(copy) && !fs::exists(copy) && collection::Trash().size() == 1);
        EXPECT(!collection::Undelete(collection::Trash().front().id).empty() && collection::Trash().empty());
        fs::path outside = dump(scratch / "dump.bin", 416);
        collection::ImportReport imported = collection::Import({ outside.string() });
        EXPECT(imported.added == 1 && imported.duplicates == 0);
        EXPECT(collection::Import({ outside.string() }).duplicates == 1);
        WriteFile(scratch / "junk.sky", std::vector<uint8_t>(100, 1));
        EXPECT(collection::Import({ (scratch / "junk.sky").string() }).invalid == 1);

        // A real toy's copy (the game's [portal] keep_real_copies) is marked by its "real" entry; its progress stays
        // editable (the next placement writes it to the toy).
        {
            const std::string index = collection::PathOf("collection.json");
            std::ifstream input(index);
            const std::string before{ std::istreambuf_iterator<char>(input), {} };
            input.close();
            collection::Json json, figures, entry, real = collection::Json::Object();
            std::string why;
            EXPECT(collection::Json::Parse(before, json, why));
            figures = json["figures"];
            entry = figures["014 Gill Grunt.sky"];
            real.Set("type", collection::Json("14"));
            entry.Set("real", real);
            figures.Set("014 Gill Grunt.sky", entry);
            json.Set("figures", figures);
            std::ofstream(index, std::ios::trunc) << json.Dump();
            collection::Figure marked, plain;
            EXPECT(collection::Read(gill, marked) && marked.realCopy);
            EXPECT(collection::Read(collection::PathOf("016 Spyro.sky"), plain) && !plain.realCopy);
            marked.stats.gold = 77;
            EXPECT(collection::WriteStats(gill, marked.stats) && collection::Read(gill, marked) &&
                   marked.stats.gold == 77);
            std::ofstream(index, std::ios::trunc) << before;
        }

        // The Custom sort (collection.json "order"): a card moved before another goes there, the others keep their places.
        {
            auto customOrder = [] {
                std::vector<collection::Figure> list = collection::List();
                std::vector<std::string> files;
                for (const collection::Section& section : collection::Shelf(list, collection::Sort::Custom, "ssa"))
                    for (size_t i : section.items)
                        files.push_back(list[i].file);
                return files;
            };
            std::vector<std::string> order = customOrder();
            EXPECT(order.size() >= 2 && collection::MoveBefore(order.back(), order.front(), "ssa"));
            const std::vector<std::string> moved = customOrder();
            std::rotate(order.begin(), order.end() - 1, order.end());
            EXPECT(moved == order);
            EXPECT(collection::MoveBefore(moved.front(), "", "ssa") && customOrder().back() == moved.front());
        }

        // Locks: the game's JSON. Another live process holds the figure: nothing writes it. A dead one does not.
        std::string spyro = collection::PathOf("016 Spyro.sky");
        collection::Figure spyroFigure;
        EXPECT(collection::Read(spyro, spyroFigure));
        spyroFigure.stats.experience = 500;
        EXPECT(collection::SetFavourite(spyro, true)); // metadata is not the dump
        if (otherPid > 0)
        {
            std::ofstream(spyro + ".lock")
                << fmt::format("{{ \"game\": \"ssa\", \"pid\": {}, \"since\": \"2026-10-24T10:15:00Z\" }}", otherPid);
            EXPECT(collection::GetLock(spyro).Busy() && collection::GetLock(spyro).game == "ssa");
            EXPECT(!collection::WriteStats(spyro, spyroFigure.stats, &error) && !error.empty());
            EXPECT(!collection::Delete(spyro));
        }
        std::ofstream(spyro + ".lock") << fmt::format("{{ \"game\": \"ssa\", \"pid\": {} }}", 99999999);
        EXPECT(collection::GetLock(spyro).stale && !collection::GetLock(spyro).Busy());
        EXPECT(collection::WriteStats(spyro, spyroFigure.stats));
        collection::BreakLock(spyro);

        // Seats: the session file the game reads (portal.txt), a figure to a seat it fits.
        const collection::Game& ssa = *catalogue.FindGame("ssa");
        std::string anvil = collection::PathOf("200 Anvil Rain.sky");
        std::string session = launcher_ui::SessionFile(ssa);
        EXPECT(fs::path(session) ==
               save / "portal.txt"); // as paths: the override joins with "/", which Windows reads the same
        EXPECT(launcher_ui::WriteSeats(ssa, session, { gill, "", anvil, "" }));
        std::vector<std::string> seats = launcher_ui::ReadSeats(ssa, session);
        EXPECT(seats.size() == 4 && seats[0] == gill && seats[1].empty() && seats[2] == anvil && seats[3].empty());
        // The game numbers slots by hardware, not seats: a figure goes to the first seat that takes it.
        {
            std::ofstream(session) << "5 " << spyro << "\n7 " << anvil << "\n";
        }
        seats = launcher_ui::ReadSeats(ssa, session);
        EXPECT(seats[0] == spyro && seats[2] == anvil);
        // In the first three games a mini is a sidekick: the item seat takes it, never a player's.
        for (const char* id : { "ssa", "giants", "swapforce" })
        {
            const std::vector<collection::Seat>& gameSeats = catalogue.FindGame(id)->seats;
            collection::Toy mini;
            mini.category = collection::Category::Mini;
            EXPECT(!gameSeats[0].Takes(mini) && !gameSeats[1].Takes(mini) && gameSeats[2].Takes(mini));
        }
        EXPECT(launcher_ui::ShortGameName("ssa") == "Spyro's Adventure");
        // Add a figure's versions say the game each came with (issue #196): Eruptor's Series 2 is Giants', its Volcanic
        // deco Swap Force's; Crystal Clear Wham-Shell, a same-tag edition, is Spyro's Adventure's.
        {
            const collection::Toy& eruptor = *catalogue.Find(9);
            const collection::Toy& whamShell = *catalogue.Find(13);
            EXPECT(launcher_ui::VersionSubtitle(eruptor, 0) == "Standard · Spyro's Adventure");
            EXPECT(launcher_ui::VersionSubtitle(eruptor, 1) == "Series · Giants");
            EXPECT(launcher_ui::VersionSubtitle(eruptor, 3) == "Alternate deco · Swap Force");
            EXPECT(launcher_ui::VersionSubtitle(whamShell, 2) == "Crystal Clear · Spyro's Adventure");
        }

        launcher_ui::CollectionModel model;
        model.Load();
        EXPECT(model.figures.size() == 5 && model.SeatOf(spyro) == 0 && model.OnPortal().size() == 2);
        EXPECT(model.CanEditSeats() && model.SetSeat(1, gill) && model.SeatOf(gill) == 1);
        {
            // The link's last seats outlive the game: a real toy it had on Player 1 is not on the seat once it quits.
            launcher_ui::CollectionModel ended;
            ended.liveSeats.resize(1);
            ended.liveSeats[0].kind = toyboxlink::Seat::Kind::Real;
            EXPECT(!ended.RealSeat(0));
        }
        EXPECT(launcher_ui::ReadSeats(ssa, session)[1] == gill);
        EXPECT(model.SetSeat(1, "") && model.seats[1].empty());
        // Every kind of seat can be emptied, the others stay (issue #9): player, magic item, adventure pack.
        EXPECT(model.SetSeat(2, anvil) && model.seats[2] == anvil && model.seats[0] == spyro);
        std::vector<std::string> names(4);
        std::vector<collection::PortalEntry> overview = collection::PortalOverview(ssa, model.seats, names);
        EXPECT(overview.size() == 2 && overview[0].tag == "P1" && overview[1].tag == "Item" &&
               overview[1].name == "200 Anvil Rain.sky");
        EXPECT(collection::PortalOverviewLine(overview, "none") == "P1 016 Spyro.sky \xC2\xB7 Item 200 Anvil Rain.sky");
        EXPECT(model.SetSeat(2, "") && model.seats[2].empty() && launcher_ui::ReadSeats(ssa, session)[2].empty());
        EXPECT(model.seats[0] == spyro && launcher_ui::ReadSeats(ssa, session)[0] == spyro);
        EXPECT(model.SetSeat(0, "") && model.OnPortal().empty() &&
               collection::PortalOverviewLine(collection::PortalOverview(ssa, model.seats, names), "none") == "none");
        EXPECT(launcher_ui::ReadSeats(ssa, session) == std::vector<std::string>(4)); // the file names nothing
        EXPECT(model.SetSeat(0, spyro) && model.SetSeat(2, anvil)); // as before, for the checks below
        // Two players change places, in the session file too; an item never goes on a player's seat (issue #181).
        EXPECT(model.SetSeat(1, gill) && model.SwapSeats(0, 1) && model.seats[0] == gill && model.seats[1] == spyro);
        EXPECT(launcher_ui::ReadSeats(ssa, session)[0] == gill && launcher_ui::ReadSeats(ssa, session)[1] == spyro);
        EXPECT(!model.SwapSeats(0, 2) && model.seats[0] == gill && model.seats[2] == anvil && !model.SwapSeats(1, 1));
        EXPECT(model.SwapSeats(1, 0) && model.seats[0] == spyro && model.SetSeat(1, ""));
        // A failed write leaves both the on-disk seats and the displayed seats intact.
        {
            const auto beforeSeats = model.seats;
            const auto beforeFile = bytesOf(session);
            fs::create_directories(session + ".tmp");
            {
                std::ofstream(fs::path(session + ".tmp") / "keep") << "blocked";
            }
            const auto blocker = bytesOf(fs::path(session + ".tmp") / "keep");
            bool seated = true;
            EXPECT(WithBlockedFileWrite(session, [&] { seated = model.SetSeat(1, gill); }));
            EXPECT(
                !seated && model.seats == beforeSeats && bytesOf(session) == beforeFile && NoAtomicTemporary(session));
            EXPECT(model.SetSeat(1, gill) && launcher_ui::ReadSeats(ssa, session)[1] == gill);
            EXPECT(bytesOf(fs::path(session + ".tmp") / "keep") == blocker);
            fs::remove_all(session + ".tmp");
            EXPECT(model.SetSeat(1, ""));
        }
        EXPECT(model.Poll(1000000, 0) == false); // nothing changed since Load (SetSeat's own write is not a change)
        {
            fs::path protectedFile = scratch / "protected-session.txt";
            std::ofstream(protectedFile) << "keep";
            std::error_code error;
            fs::create_symlink(protectedFile, session + ".tmp", error);
            if (!error)
            {
                EXPECT(launcher_ui::WriteSeats(ssa, session, model.seats));
                std::ifstream in(protectedFile);
                EXPECT(std::string(std::istreambuf_iterator<char>(in), {}) == "keep");
                fs::remove(session + ".tmp");
                fs::remove(session);
                EXPECT(launcher_ui::WriteSeats(ssa, session, model.seats));
            }
            else
                printf("SKIP session temporary symlink: %s\n", error.message().c_str());
        }
        {
            const auto before = model.seats;
            fs::rename(session, session + ".kept");
            fs::create_directory(session);
            std::ofstream(fs::path(session) / "keep") << "keep"; // replacement must fail
            EXPECT(!model.SetSeat(1, gill));
            EXPECT(model.seats == before && launcher_ui::ReadSeats(ssa, session + ".kept") == before);
            EXPECT(fs::exists(fs::path(session) / "keep"));
            fs::remove_all(session);
            fs::rename(session + ".kept", session);
            model.Load();
            savebackup::SetGameRunning(true, save);
            EXPECT(!model.CanEditSeats() && !model.SetSeat(1, gill));
            EXPECT(launcher_ui::ReadSeats(ssa, session) == before);
            savebackup::SetGameRunning(false, save);
            model.Load();
        }
        // Edit stats' gold: digits only, never above the game's limit (issue #9).
        EXPECT(launcher_ui::GoldFromText("1234") == 1234 && launcher_ui::GoldFromText("99999999") == figures::MaxGold &&
               launcher_ui::GoldFromText("") == 0 && launcher_ui::GoldFromText("5+5") == 5 &&
               launcher_ui::GoldFromText("abc") == 0 && launcher_ui::GoldFromText("-7") == 0 &&
               launcher_ui::GoldFromText("65000") == 65000 && launcher_ui::GoldFromText("65001") == figures::MaxGold);
        // A seat line spelled another way still names the figure: "//" or backslashes, the same file twice (issue #9).
        {
            std::string folderPath = collection::Folder();
            std::string odd = folderPath + "//" + std::filesystem::path(gill).filename().string();
            {
                std::ofstream(session) << "0 " << odd << "\n1 " << gill << "\n2 " << anvil << "\n";
            }
            seats = launcher_ui::ReadSeats(ssa, session);
            EXPECT(seats[0] == gill && seats[1].empty() && seats[2] == anvil); // once, in the collection's spelling
            model.Load();
            EXPECT(model.SeatOf(odd) == 0 && model.Find(odd) != nullptr && model.Find(odd)->path == gill);
            // Two files with one serial are one toy: the second leaves the first's seat. No temp file stays beside the seats.
            std::string twin = collection::PathOf("901 Gill Twin.sky");
            std::filesystem::copy_file(gill, twin, std::filesystem::copy_options::overwrite_existing);
            model.Load();
            EXPECT(
                model.SetSeat(0, gill) && model.SetSeat(1, twin) && model.seats[0].empty() && model.seats[1] == twin);
            EXPECT(!std::filesystem::exists(session + ".tmp"));
            EXPECT(model.SetSeat(1, "") && model.SetSeat(0, spyro) && model.SetSeat(2, anvil));
            std::filesystem::remove(twin);
            model.Load();
        }
        // Refused seating must leave the portal file and the model unchanged.
        {
            const auto before = model.seats;
            EXPECT(!model.SetSeat(0, anvil) && model.seats == before); // an item is not a player
            EXPECT(!model.SetSeat(0, collection::PathOf("missing.sky")) && model.seats == before);
            const auto beforeFile = bytesOf(session);
            bool seated = true;
            EXPECT(WithBlockedFileWrite(session, [&] { seated = model.SetSeat(1, gill); }));
            EXPECT(!seated && model.seats == before && bytesOf(session) == beforeFile);
            model.Load();
            EXPECT(model.seats == before);
            // Block only the portal replacement: deleting the dump and updating its index must remain possible.
            fs::rename(session, session + ".kept");
            fs::create_directory(session);
            {
                std::ofstream(fs::path(session) / "keep") << "keep";
            }
            const auto beforeIndex = bytesOf(folder / "collection.json");
            const auto beforeTrash = collection::Trash().size();
            std::string why;
            EXPECT(!model.Delete(spyro, &why) && why == i18n::Tr("Couldn't write the seats for the next start") &&
                   fs::exists(spyro) && model.seats == before && bytesOf(session + ".kept") == beforeFile);
            EXPECT(fs::exists(fs::path(session) / "keep") && bytesOf(folder / "collection.json") == beforeIndex &&
                   collection::Trash().size() == beforeTrash);
            fs::remove_all(session);
            fs::rename(session + ".kept", session);
            EXPECT(bytesOf(session) == beforeFile);
            EXPECT(NoAtomicTemporary(session));
            model.Load();
            EXPECT(model.seats == before);
            collection::Figure unknown;
            unknown.type = 65500;
            EXPECT(!launcher_ui::SeatAccepts(ssa.seats[0], unknown));
            EXPECT(launcher_ui::WriteSeats(ssa, session, before));
            const std::string vanished = collection::PathOf("902 Gone.sky");
            fs::copy_file(gill, vanished, fs::copy_options::overwrite_existing);
            model.Load();
            fs::remove(vanished); // chosen card disappeared before the next poll
            EXPECT(!model.SetSeat(1, vanished));
            model.Load();
        }
        // A seated file disappeared: keep its place visible until Remove is persisted.
        {
            const auto before = model.seats;
            const std::string missing = collection::PathOf("missing.sky");
            {
                std::ofstream(session) << "0 " << missing << "\n";
            }
            model.Load();
            EXPECT(model.seats[0] == missing && model.Find(missing) == nullptr);
            EXPECT(model.SetSeat(0, "") && launcher_ui::ReadSeats(ssa, session)[0].empty());
            EXPECT(launcher_ui::WriteSeats(ssa, session, before));
            model.Load();
        }
        // An existing unknown toy remains visible and removable, but cannot be newly assigned without a type.
        {
            const auto before = model.seats;
            const std::string unknown = collection::Create(65500);
            EXPECT(!unknown.empty());
            {
                std::ofstream(session) << "0 " << unknown << "\n";
            }
            model.Load();
            EXPECT(model.seats[0] == unknown && model.Find(unknown) != nullptr);
            EXPECT(!model.SetSeat(1, unknown));
            EXPECT(model.SetSeat(0, "") && launcher_ui::ReadSeats(ssa, session)[0].empty());
            fs::remove(unknown);
            EXPECT(launcher_ui::WriteSeats(ssa, session, before));
            model.Load();
        }
#ifndef _WIN32
        // A link to an individual dump outside the collection still identifies its card and seat.
        {
            const auto before = model.seats;
            const fs::path link = scratch / "figure-link.sky";
            fs::create_symlink(gill, link);
            {
                std::ofstream(session) << "0 " << link.string() << "\n";
            }
            model.Load();
            EXPECT(model.seats[0] == gill && model.Find(link.string()) == model.Find(gill));
            EXPECT(model.SetSeat(1, link.string()) && model.seats[0].empty() && model.seats[1] == gill);
            fs::remove(link);
            EXPECT(launcher_ui::WriteSeats(ssa, session, before));
            model.Load();
        }
#endif
        // While a game holds a figure: the seats are read-only. When its dump changes the model reloads.
        if (otherPid > 0)
        {
            std::ofstream(spyro + ".lock") << fmt::format("{{ \"game\": \"ssa\", \"pid\": {} }}", otherPid);
            SDL_Delay(30);
            // A live process that is not the game (a number taken over after a crash) holds nothing: the seats stay editable, and
            // Manage can clear the lock (issue #9, S-05). When the game's own marker says it runs, the seats are read-only.
            EXPECT(model.Poll(2000000, 0) && model.RunningGame().empty() && model.CanEditSeats());
            EXPECT(model.LeftoverLocks() == std::vector<std::string>{ spyro } && model.SetSeat(1, gill) &&
                   model.SetSeat(1, ""));
            savebackup::SetGameRunning(true, save);
            EXPECT(model.RunningGame() == "ssa" && !model.CanEditSeats() && model.LeftoverLocks().empty());
            savebackup::SetGameRunning(false, save);
            EXPECT(model.CanEditSeats());
            collection::BreakLock(spyro);
            SDL_Delay(30);
            EXPECT(model.Poll(3000000, 0) && model.CanEditSeats() && model.LeftoverLocks().empty());
        }
        collection::Figure again;
        collection::Read(gill, again);
        again.stats.experience = 40000;
        collection::WriteStats(gill, again.stats);
        SDL_Delay(30);
        EXPECT(model.Poll(4000000, 0) && model.Find(gill)->level == 10);

        // The shelf (docs/collection_ui.md): every figure once, the favorites first; choosing for a seat shows only what
        // goes there and the game reads; the bar's filters and search. The card's level is the Toy Box's.
        {
            std::vector<collection::Figure> shown;
            int hidden = -1;
            std::vector<collection::Section> shelf = model.Shelf({}, shown, &hidden);
            std::set<std::string> paths;
            size_t total = 0;
            for (const collection::Section& section : shelf)
            {
                total += section.items.size();
                for (size_t i : section.items)
                    paths.insert(shown[i].path);
            }
            EXPECT(!shelf.empty() && shelf[0].kind == collection::Section::Kind::Game && hidden >= 0); // by game
            EXPECT(total == shown.size() && paths.size() == shown.size() &&
                   shown.size() + size_t(hidden) == model.figures.size());
            EXPECT(!shelf[0].items.empty() && shown[shelf[0].items[0]].favourite);
            launcher_ui::ShelfFilter forItem;
            forItem.seat = 2; // Magic item
            model.Shelf(forItem, shown);
            EXPECT(shown.size() == 1 && shown[0].path == anvil);
            launcher_ui::ShelfFilter forPlayer;
            forPlayer.seat = 0;
            model.Shelf(forPlayer, shown);
            EXPECT(!shown.empty() && std::all_of(shown.begin(), shown.end(),
                                         [](const collection::Figure& f) { return collection::HasProgress(f); }));
            launcher_ui::ShelfFilter fits;
            fits.fitsGame = true;
            model.Shelf(fits, shown);
            EXPECT(std::none_of(
                shown.begin(), shown.end(), [&](const collection::Figure& f) { return model.Incompatible(f); }));
            launcher_ui::ShelfFilter water;
            water.element = int(collection::Element::Water);
            model.Shelf(water, shown);
            EXPECT(std::any_of(shown.begin(), shown.end(), [&](const collection::Figure& f) {
                return f.path == gill;
            }) && std::all_of(shown.begin(), shown.end(), [](const collection::Figure& f) {
                return f.toy != nullptr && f.toy->element == collection::Element::Water;
            }));
            launcher_ui::ShelfFilter text;
            text.text = "  SPLASH ";
            model.Shelf(text, shown);
            EXPECT(
                std::any_of(shown.begin(), shown.end(), [&](const collection::Figure& f) { return f.path == gill; }) &&
                std::none_of(shown.begin(), shown.end(),
                    [&](const collection::Figure& f) { return f.path == spyro || f.path == anvil; }));
            // The smart search (collection::SearchMatches): elements and toy types in both languages, a typo, a level, the sort.
            auto has = [&](const std::string& query, const std::string& path,
                           collection::Sort sort = collection::Sort::Recent) {
                launcher_ui::ShelfFilter filter;
                filter.text = query;
                filter.sort = sort;
                model.Shelf(filter, shown);
                return std::any_of(
                    shown.begin(), shown.end(), [&](const collection::Figure& f) { return f.path == path; });
            };
            EXPECT(
                has("water", gill) && has("eau", gill) && has("EAU", gill) && !has("fire", gill) && !has("feu", gill));
            EXPECT(has("level 10", gill) && has("niveau 10", gill) && !has("niveau 9", gill) &&
                   has("niveau 10 eau", gill) && !has("niveau 10 feu", gill));
            EXPECT(has("objet", anvil) && has("item", anvil) && !has("objet", gill) && has("spyro", gill) &&
                   has("splsh", gill)); // a typo in a 5-letter word
            EXPECT(has("ssa", gill) && !has("giants", gill));
            {
                launcher_ui::ShelfFilter byName;
                byName.sort = collection::Sort::Name;
                model.Shelf(byName, shown);
                std::vector<std::string> names;
                for (const collection::Section& section : model.Shelf(byName, shown))
                    if (section.kind == collection::Section::Kind::Shelf)
                        for (size_t i : section.items)
                            names.push_back(collection::Fold(collection::CardName(collection::CardOf(shown, i))));
                EXPECT(names.size() > 2 && std::is_sorted(names.begin(), names.end()));
            }
            // "Works in": Giants reads every toy of the Spyro's Adventure shelf, so its filter drops none of them.
            launcher_ui::ShelfFilter later;
            model.Shelf(later, shown);
            const size_t everything = shown.size();
            later.game = "giants";
            model.Shelf(later, shown);
            EXPECT(everything > 0 && shown.size() == everything);
            EXPECT(collection::LevelText(*model.Find(gill), "ssa") == "Level 10" &&
                   collection::LevelText(*model.Find(anvil), "ssa").empty());
            // Giants starts with prepared seats too, and every game of the table has its portal file.
            EXPECT(!launcher_ui::SessionFile(*catalogue.FindGame("giants")).empty() &&
                   fs::path(launcher_ui::SessionFile(*catalogue.FindGame("swapforce"))) == save / "portal.txt" &&
                   fs::path(launcher_ui::SessionFile(*catalogue.FindGame("superchargers"))) == save / "portal.txt" &&
                   fs::path(launcher_ui::SessionFile(*catalogue.FindGame("imaginators"))) == save / "portal.txt");
            // Trap Team is the launcher's id for the game, and it reads the toys of the games before it (Gill Grunt).
            EXPECT(catalogue.FindGame("trapteam") != nullptr && catalogue.Accepts("trapteam", 14));
        }

        // Incompatible figures stay in their normal places for every sort; the selected game's dates still order Recent.
        {
            launcher_ui::CollectionModel mixed;
            mixed.gameId = "trapteam";
            for (const std::string game : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
                for (const collection::Toy& toy : catalogue.Toys())
                    if (toy.game == game && (toy.category == collection::Category::Core ||
                                                toy.category == collection::Category::SuperCharger ||
                                                toy.category == collection::Category::Sensei))
                    {
                        collection::Figure f;
                        f.toy = &toy;
                        f.type = toy.type;
                        f.path = f.file = game + ".sky";
                        f.origin = "created";
                        f.level = 7 - int(mixed.figures.size());
                        mixed.figures.push_back(f);
                        break;
                    }
            EXPECT(mixed.figures.size() == 6);
            mixed.figures[0].uses = { { "trapteam", "2026-10-28", 1 } };
            mixed.figures[1].uses = { { "trapteam", "2026-10-29", 1 } };
            mixed.figures[2].uses = { { "giants", "2026-10-30", 1 } };
            mixed.figures.back().favourite = true;
            for (size_t i = 0; i < mixed.figures.size(); ++i)
                EXPECT(mixed.Incompatible(mixed.figures[i]) == (i >= 4));
            std::vector<collection::Figure> shown;
            for (bool folded : { false, true })
            {
                collection::View view = collection::GetView("trapteam", "launcher");
                view.foldForeign = folded;
                EXPECT(collection::SetView("trapteam", "launcher", view));
                for (int sort = 0; sort < int(collection::Sort::Count); ++sort)
                {
                    launcher_ui::ShelfFilter filter;
                    filter.sort = collection::Sort(sort);
                    auto sections = mixed.Shelf(filter, shown);
                    if (sections.empty())
                    {
                        EXPECT(!sections.empty());
                        continue;
                    }
                    const std::string id = collection::SortId(filter.sort);
                    const bool titled = id == "game" || id == "element" || id == "category";
                    std::vector<size_t> items;
                    for (const collection::Section& section : sections)
                    {
                        EXPECT((section.kind != collection::Section::Kind::Shelf) == titled);
                        EXPECT(section.kind != collection::Section::Kind::Foreign); // greyed in its own section
                        items.insert(items.end(), section.items.begin(), section.items.end());
                    }
                    EXPECT(items.size() == 6 && std::set<size_t>(items.begin(), items.end()).size() == 6);
                    EXPECT(shown[0].LastUsedIn("trapteam") == "2026-10-28" && shown[0].LastUsedIn("").empty());
                    if (filter.sort == collection::Sort::Recent ||
                        filter.sort == collection::Sort::Custom) // no place yet
                        EXPECT(items[0] == 5 && items[1] == 1 && items[2] == 0);
                    if (filter.sort == collection::Sort::Name)
                    {
                        std::vector<std::string> names;
                        for (size_t i : items)
                            names.push_back(collection::Fold(shown[i].DisplayName()));
                        EXPECT(std::is_sorted(names.begin(), names.end()));
                    }
                    if (filter.sort == collection::Sort::Level)
                        EXPECT(items == std::vector<size_t>({ 0, 1, 2, 3, 4, 5 }));
                    if (filter.sort == collection::Sort::Game)
                    {
                        // Works in > All games: newest to oldest, each with its title.
                        EXPECT(sections.size() == 6 && sections[0].game == "imaginators");
                        EXPECT(items == std::vector<size_t>({ 5, 4, 3, 2, 1, 0 }));
                    }
                    if (id == "category")
                        EXPECT(sections.size() == 1 && sections[0].value == int(collection::Category::Core) &&
                               items[0] == 5); // one family: favorites first
                }
            }
            EXPECT(collection::ParseSort("category") != collection::ParseSort("recent")); // the new sort
            launcher_ui::ShelfFilter filter;
            EXPECT(filter.sort == collection::Sort::Game); // the default
            // A game in Works in, or the shown one: that game first, then the older ones, newest to oldest.
            auto gamesOf = [](const std::vector<collection::Section>& sections) {
                std::vector<std::string> ids;
                for (const collection::Section& section : sections)
                    ids.push_back(section.game);
                return ids;
            };
            filter.game = "giants";
            EXPECT(gamesOf(mixed.Shelf(filter, shown)) == std::vector<std::string>({ "giants", "ssa" }));
            filter.game.clear();
            filter.fitsGame = true;
            EXPECT(gamesOf(mixed.Shelf(filter, shown)) ==
                   std::vector<std::string>({ "trapteam", "swapforce", "giants", "ssa" }));
            filter.fitsGame = false;
            filter.game = "trapteam";
            EXPECT(gamesOf(mixed.Shelf(filter, shown)) ==
                   std::vector<std::string>({ "trapteam", "swapforce", "giants", "ssa" }));
            EXPECT(shown.size() == 4 &&
                   std::none_of(shown.begin(), shown.end(), [&](const auto& f) { return mixed.Incompatible(f); }));
            filter.game.clear();
            filter.seat = 0;
            mixed.Shelf(filter, shown);
            EXPECT(shown.size() == 4);
            mixed.gameId = "imaginators";
            EXPECT(std::none_of(
                mixed.figures.begin(), mixed.figures.end(), [&](const auto& f) { return mixed.Incompatible(f); }));
            mixed.gameId = "ssa";
            EXPECT(mixed.Incompatible(mixed.figures[1]) && !mixed.Incompatible(mixed.figures[0]));
            // Refusing a later figure must leave the current seats and portal.txt unchanged.
            mixed.seats = model.seats;
            const auto seatsBefore = mixed.seats;
            const auto sessionBefore = bytesOf(session);
            EXPECT(!mixed.SetSeat(0, mixed.figures[1].path) && mixed.seats == seatsBefore &&
                   bytesOf(session) == sessionBefore);
            collection::Figure unknown;
            EXPECT(!mixed.Incompatible(unknown));
        }

        // The launcher's own earlier state moves over: favorites and "starts on the portal", by name.
        fs::remove(session);
        std::vector<std::string> moved = launcher_ui::MoveLauncherSettings(
            ssa, legacy.string(), { "016 Spyro.sky" }, { "200 Anvil Rain.sky", "014 Gill Grunt.sky", "new:5" });
        EXPECT(moved.size() == 4 && moved[0] == gill && moved[2] == anvil);
        EXPECT(launcher_ui::WriteSeats(ssa, session, { spyro, "", "", "" }));
        const auto existingSession = bytesOf(session);
        EXPECT(launcher_ui::MoveLauncherSettings(ssa, legacy.string(), {}, { "014 Gill Grunt.sky" }).empty());
        EXPECT(bytesOf(session) == existingSession && bytesOf(legacy / "014 Gill Grunt.sky") == before);
        collection::Read(spyro, again);
        EXPECT(again.favourite);

        // An edit of a figure's progress leaves the mark a running game looks at (a RecompLauncher session turns Casual);
        // a name or a hat does not.
        {
            const std::string path = collection::Create(4);
            const fs::path mark = folder / "last_edit";
            const auto edited = [&] { return fs::remove(mark); }; // since the last call
            collection::Figure opened;
            EXPECT(collection::Read(path, opened));
            edited();
            auto change = opened.stats;
            change.giantsHat = 5;
            EXPECT(launcher_ui::SaveEditedStats(path, opened.stats, change, "Ace", nullptr) && !edited());
            change.gold = 65000;
            EXPECT(launcher_ui::SaveEditedStats(path, opened.stats, change, "Ace", nullptr));
            EXPECT(collection::LastProgressEdit() != 0 && edited() && collection::LastProgressEdit() == 0);
            launcher_ui::CollectionModel shelf;
            shelf.gameId = "ssa";
            shelf.Load();
            EXPECT(shelf.ResetCards({ path }).done == 1 && edited());
            EXPECT(collection::Delete(path) && collection::DeleteForGood(collection::Trash().front().id));
        }

        // The figure became unreadable after Edit opened: refuse instead of writing the editor's old snapshot.
        {
            const std::string path = collection::Create(4);
            collection::Figure opened;
            EXPECT(collection::Read(path, opened));
            const std::string broken = "not a figure";
            {
                std::ofstream(path, std::ios::binary) << broken;
            }
            auto edited = opened.stats;
            edited.gold = 5;
            std::string why;
            EXPECT(!launcher_ui::SaveEditedStats(path, opened.stats, edited, "", &why) && !why.empty());
            std::ifstream input(path, std::ios::binary);
            EXPECT(std::string(std::istreambuf_iterator<char>(input), {}) == broken);
            input.close();
            fs::remove(path);
        }
        // A bad custom catalogue must survive a refused naming operation byte for byte.
        {
            fs::path custom = folder / "catalogue.json";
            const std::string bad = "{\"toys\":[";
            {
                std::ofstream(custom) << bad;
            }
            EXPECT(!launcher_ui::NameUnknownToy(3502, "Mystery", collection::Category::Core, "ssa"));
            std::ifstream input(custom);
            EXPECT(std::string(std::istreambuf_iterator<char>(input), {}) == bad);
            input.close();
            fs::remove(custom);
        }
        // Unknown toys can be named (collection's catalogue.json), icons exist for every category.
        EXPECT(launcher_ui::NameUnknownToy(3502, "Mystery", collection::Category::Core, "ssa"));
        EXPECT(launcher_ui::NameUnknownToy(3503, "  Unknown item  ", collection::Category::MagicItem, "ssa"));
        {
            std::ifstream input(folder / "catalogue.json");
            collection::Json custom;
            std::string why;
            EXPECT(collection::Json::Parse(std::string(std::istreambuf_iterator<char>(input), {}), custom, why));
            EXPECT(custom["toys"].Items().size() == 2);
            EXPECT(custom["toys"].Items().back()["name"].AsString() == "Unknown item");
            EXPECT(custom["toys"].Items().back()["category"].AsString() ==
                   collection::CategoryId(collection::Category::MagicItem));
            EXPECT(!fs::exists(folder / "catalogue.json.tmp"));
        }
        EXPECT(!launcher_ui::NameUnknownToy(3504, "  ", collection::Category::Core, "ssa"));
        EXPECT(fs::exists(folder / "catalogue.json"));
        for (const collection::Toy& toy : catalogue.Toys())
        {
            std::vector<uint8_t> icon = figures::GenerateIcon(&toy, collection::VariantKind::Legendary, 32);
            EXPECT(icon.size() == 32 * 32 * 4 && icon[(16 * 32 + 16) * 4 + 3] > 0);
        }
        EXPECT(figures::GenerateIcon(nullptr, collection::VariantKind::Base, 32).size() == 32 * 32 * 4);
        // Magic items, adventure packs and sidekicks carry the family's mark (the Toy Box's): a light centre on the shape.
        for (uint16_t type : { uint16_t(200), uint16_t(300) })
        {
            std::vector<uint8_t> marked =
                figures::GenerateIcon(catalogue.Find(type), collection::VariantKind::Base, 64);
            const uint8_t* centre = &marked[(size_t(type == 200 ? 36 : 32) * 64 + 32) * 4];
            EXPECT(centre[0] > 200 && centre[1] > 200 && centre[2] > 200);
        }
        // Deleting a figure (issue #13): it leaves the seat and the list, lands in trash/ with its metadata, the index is
        // rewritten in one go, and Undelete brings it all back. A collection.json that does not load refuses it, with a
        // reason, and moves nothing.
        std::string victim = collection::Create(4);
        EXPECT(!victim.empty() && collection::SetLabel(victim, "Doomed") && collection::SetFavourite(victim, true));
        model.Load();
        EXPECT(model.SetSeat(1, victim) && model.SeatOf(victim) == 1);
        size_t listed = model.figures.size(), trashed = collection::Trash().size();
        std::string why;
        EXPECT(model.Delete(victim, &why) && why.empty());
        EXPECT(!fs::exists(victim) && model.Find(victim) == nullptr && model.figures.size() == listed - 1);
        EXPECT(model.SeatOf(victim) < 0 && launcher_ui::ReadSeats(ssa, session)[1].empty());
        EXPECT(
            collection::Trash().size() == trashed + 1 && fs::exists(folder / "trash" / collection::Trash().front().id));
        std::vector<char> indexBytes = bytesOf(folder / "collection.json");
        std::string indexText(indexBytes.begin(), indexBytes.end());
        EXPECT(indexText.find("Doomed") != std::string::npos && indexText.find("\"figures\"") != std::string::npos);
        collection::Figure gone;
        EXPECT(!collection::Read(victim, gone));
        std::string back = collection::Undelete(collection::Trash().front().id);
        EXPECT(!back.empty() && collection::Read(back, gone) && gone.label == "Doomed" && gone.favourite);
        // A bad collection.json: refused once, with the reason, and the figure stays where it is.
        std::vector<char> goodIndex = bytesOf(folder / "collection.json");
        {
            std::ofstream(folder / "collection.json", std::ios::binary) << "{ \"format\": 1, \"figures\": {";
        }
        trashed = collection::Trash().size();
        why.clear();
        EXPECT(!model.Delete(back, &why) && !why.empty() && fs::exists(back) && collection::Trash().size() == trashed);
        {
            std::ofstream(folder / "collection.json", std::ios::binary)
                .write(goodIndex.data(), std::streamsize(goodIndex.size()));
        }
        EXPECT(model.Delete(back, &why) && !fs::exists(back));

        // Swap Force: a swapper is one card, one seat, two portal slots (src/shared/collection "Swappers", docs/collection_ui.md).
        {
            const collection::Game& sf = *catalogue.FindGame("swapforce");
            EXPECT(sf.seats.size() == 4 && launcher_ui::SeatFirstSlot(sf, 0) == 0 &&
                   launcher_ui::SeatFirstSlot(sf, 1) == 2 && launcher_ui::SeatFirstSlot(sf, 2) == 4 &&
                   launcher_ui::SeatFirstSlot(sf, 3) == 5);
            EXPECT(launcher_ui::SlotSeat(sf, 1) == 0 && launcher_ui::SlotSeat(sf, 3) == 1 &&
                   launcher_ui::SlotSeat(sf, 4) == 2 && launcher_ui::SlotSeat(sf, 5) == 3);
            // Every game whose seats take swappers: the runtime's layout, player 2 on slot 2 (an online guest's
            // figure on slot 1 showed as player 1's: issue #537).
            EXPECT(launcher_ui::SeatFirstSlot(ssa, 1) == 2 && launcher_ui::SeatFirstSlot(ssa, 3) == 5 &&
                   launcher_ui::SlotSeat(ssa, 1) == 0 && launcher_ui::SlotSeat(ssa, 2) == 1 &&
                   launcher_ui::SlotSeat(ssa, 4) == 2);
            collection::SwapperPaths doom = collection::CreateSwapper(2003, 1003),
                                     blast = collection::CreateSwapper(2004, 1004);
            EXPECT(!doom.top.empty() && !doom.bottom.empty() && !blast.top.empty() && !blast.bottom.empty());
            collection::Figure top, bottom;
            EXPECT(collection::Read(doom.top, top) && collection::Read(doom.bottom, bottom) && top.IsSwapTop() &&
                   bottom.IsSwapBottom() && top.partner == bottom.file && bottom.partner == top.file);
            // A version of a swapper (Add a figure's "Dark Blast Zone"): both halves of that version, linked.
            collection::SwapperPaths dark = collection::CreateSwapper(2004, 1004, 0x2402, 0x2402);
            collection::Figure darkTop, darkBottom;
            EXPECT(!dark.top.empty() && collection::Read(dark.top, darkTop) &&
                   collection::Read(dark.bottom, darkBottom) && darkTop.variant == 0x2402 &&
                   darkBottom.variant == 0x2402 && darkTop.partner == darkBottom.file);
            EXPECT(collection::Delete(dark.top) && collection::Delete(dark.bottom));
            std::string lone = collection::Create(1007), item, adventure;
            for (const collection::Toy& toy : catalogue.Toys())
            {
                if (!catalogue.Accepts("swapforce", toy.type))
                    continue;
                if (item.empty() && toy.category == collection::Category::MagicItem)
                    item = collection::Create(toy.type);
                if (adventure.empty() && toy.category == collection::Category::Adventure)
                    adventure = collection::Create(toy.type);
            }
            EXPECT(!lone.empty() && !item.empty() && !adventure.empty());

            launcher_ui::CollectionModel swap;
            swap.gameId = "swapforce";
            swap.Load();
            const size_t halves = swap.figures.size();
            // The shelf shows each swapper once: the sections hold the top only, whichever half a filter or the search matched.
            std::vector<collection::Figure> shown;
            std::vector<collection::Section> shelf = swap.Shelf({}, shown);
            size_t cards = 0;
            for (const collection::Section& section : shelf)
                cards += section.items.size();
            EXPECT(collection::Cards(shown).size() == cards && cards < halves);
            std::vector<collection::Figure> kept; // the cards point into it
            auto cardsOf = [&](launcher_ui::ShelfFilter filter) {
                swap.Shelf(filter, kept);
                return collection::Cards(kept);
            };
            launcher_ui::ShelfFilter search;
            search.text = "doom";
            std::vector<collection::Card> found = cardsOf(search);
            EXPECT(found.size() == 1 && found[0].Swapper() && found[0].first->path == doom.top &&
                   found[0].second->path == doom.bottom);
            launcher_ui::ShelfFilter bottomsOnly; // the type of one half only: the card still comes with both
            bottomsOnly.category = int(collection::Category::SwapBottom);
            found = cardsOf(bottomsOnly);
            EXPECT(std::any_of(found.begin(), found.end(),
                [&](const collection::Card& c) { return c.Swapper() && c.first->path == doom.top; }));
            EXPECT(collection::CardName(collection::CardOf(swap.figures, 0)).size() > 0);

            // Put on a seat: the top's path is the seat, the file has both tags (player 1: slots 0 and 1, player 2: 2 and 3).
            const std::string session = launcher_ui::SessionFile(sf);
            auto lines = [&] {
                std::ifstream in(session);
                std::vector<std::string> out;
                for (std::string line; std::getline(in, line);)
                    out.push_back(line);
                return out;
            };
            EXPECT(swap.SetSeat(0, doom.top) && swap.SetSeat(1, blast.top) && swap.SetSeat(2, item) &&
                   swap.SetSeat(3, adventure));
            EXPECT((lines() == std::vector<std::string>{ "0 " + doom.top, "1 " + doom.bottom, "2 " + blast.top,
                                   "3 " + blast.bottom, "4 " + item, "5 " + adventure }));
            std::vector<std::string> seats = launcher_ui::ReadSeats(sf, session);
            EXPECT((seats == std::vector<std::string>{
                                 doom.top, blast.top, item, adventure })); // a bottom is no seat of its own
            swap.Load();
            EXPECT(swap.SeatOf(doom.top) == 0 && swap.SeatOf(doom.bottom) < 0 && swap.OnPortal().size() == 4);
            // A half on its own sits in the first slot of its seat; a file in the game's own order comes back as it was written.
            EXPECT(swap.SetSeat(0, lone) && lines()[0] == "0 " + lone && lines()[1] == "2 " + blast.top);
            EXPECT(launcher_ui::ReadSeats(sf, session)[0] == lone);
            EXPECT(swap.SetSeat(0, doom.top) && launcher_ui::ReadSeats(sf, session)[0] == doom.top);
            // Bottom first in the file, the order the game itself writes them in: still one seat.
            {
                std::ofstream(session) << "1 " << doom.bottom << "\n0 " << doom.top << "\n";
            }
            seats = launcher_ui::ReadSeats(sf, session);
            EXPECT(seats[0] == doom.top && seats[1].empty());
            EXPECT(swap.SetSeat(0, doom.top));

            // Change a half: each offered half shows its own name and the swapper it is part of now.
            {
                collection::Figure doomTop, doomBottom, blastTop, blastBottom, loneBottom, nitroTop, nitroBottom;
                collection::SwapperPaths nitro = collection::CreateSwapper(2010, 1010, 0x2402, 0x2402);
                EXPECT(collection::Read(doom.top, doomTop) && collection::Read(doom.bottom, doomBottom) &&
                       collection::Read(blast.top, blastTop) && collection::Read(blast.bottom, blastBottom) &&
                       collection::Read(lone, loneBottom) && collection::Read(nitro.top, nitroTop) &&
                       collection::Read(nitro.bottom, nitroBottom));
                EXPECT(launcher_ui::HalfName(blastTop) == "Blast" && launcher_ui::HalfName(blastBottom) == "Zone");
                EXPECT(
                    launcher_ui::HalfName(nitroTop) == "Nitro Magna" && launcher_ui::HalfName(nitroBottom) == "Charge");
                // The swapper the half is part of now, named as its card is.
                EXPECT(launcher_ui::ChangeHalfNote({ &blastTop, &doomBottom }) == "Now with Blast Stone");
                EXPECT(launcher_ui::ChangeHalfNote({ &doomTop, &doomBottom }) == "Now with Doom Stone");
                collection::Figure named = blastTop;
                named.label = "Bob";
                EXPECT(launcher_ui::ChangeHalfNote({ &named, &blastBottom }) == "Now with Bob");
                EXPECT(launcher_ui::ChangeHalfNote({ &loneBottom, nullptr }) == "On its own");
                EXPECT(collection::Delete(nitro.top) && collection::Delete(nitro.bottom));
            }

            // The swap carousel's Confirm (issue #572): the pair it opened on, then the two halves picked.
            {
                using launcher_ui::ApplySwap;
                const auto partnerOf = [](const std::string& path) {
                    collection::Figure figure;
                    return collection::Read(path, figure) ? figure.partner : std::string("?");
                };
                const auto file = [](const std::string& path) { return fs::path(path).filename().string(); };
                collection::SwapperPaths a = collection::CreateSwapper(2005, 1005),
                                         b = collection::CreateSwapper(2006, 1006);
                std::string error;
                // Nothing changed: nothing written.
                EXPECT(ApplySwap(a.top, a.bottom, { a.top }, { a.bottom }, &error) == a.top &&
                       partnerOf(a.top) == file(a.bottom));
                // One half new: the card keeps its top and takes a new bottom (the standard one); the old bottom is
                // left on its own.
                EXPECT(ApplySwap(a.top, a.bottom, { a.top }, { "", 1007, 0 }, &error) == a.top &&
                       partnerOf(a.bottom).empty());
                const std::string made = collection::PathOf(partnerOf(a.top));
                collection::Figure madeBottom;
                EXPECT(collection::Read(made, madeBottom) && madeBottom.type == 1007 &&
                       madeBottom.variant == collection::StandardVariant(*catalogue.Find(1007)));
                // One half taken from another swapper: that one gets the old half.
                EXPECT(ApplySwap(a.top, made, { a.top }, { b.bottom }, &error) == a.top &&
                       partnerOf(a.top) == file(b.bottom) && partnerOf(b.top) == file(made));
                // Both changed: a new swapper; the old one stays whole, the donor keeps its other half on its own.
                EXPECT(ApplySwap(a.top, b.bottom, { b.top }, { a.bottom }, &error) == b.top &&
                       partnerOf(b.top) == file(a.bottom) && partnerOf(a.top) == file(b.bottom) &&
                       partnerOf(made).empty());
                // Both new: a new swapper in the versions picked.
                const std::string fresh =
                    ApplySwap(a.top, b.bottom, { "", 2010, 0x2402 }, { "", 1014, 0x2402 }, &error);
                collection::Figure freshTop, freshBottom;
                EXPECT(!fresh.empty() && collection::Read(fresh, freshTop) && freshTop.type == 2010 &&
                       freshTop.variant == 0x2402 &&
                       collection::Read(collection::PathOf(freshTop.partner), freshBottom) &&
                       freshBottom.type == 1014 && freshBottom.variant == 0x2402 && partnerOf(a.top) == file(b.bottom));
                // Refused (two bottoms): the half made for it goes to the trash, nothing stray is left.
                const size_t trashed = collection::Trash().size(), listed = collection::List().size();
                error.clear();
                EXPECT(ApplySwap("", "", { made }, { "", 1003, 0 }, &error).empty() && !error.empty() &&
                       collection::Trash().size() == trashed + 1 && collection::List().size() == listed);
                for (const std::string& path :
                    { a.top, a.bottom, b.top, b.bottom, made, fresh, collection::PathOf(freshTop.partner) })
                    EXPECT(collection::Delete(path));
            }

            // Change the bottom: the card keeps the top and takes the other swapper's bottom; that one gets the old half back.
            std::string error2;
            EXPECT(collection::ChangeHalf(doom.top, blast.bottom, &error2) && collection::Read(doom.top, top) &&
                   top.partner == fs::path(blast.bottom).filename().string());
            EXPECT(collection::Read(doom.bottom, bottom) && bottom.partner == fs::path(blast.top).filename().string());
            // The seat is still the top's, its portal file is written again for the new bottom (the page does it after a change).
            swap.Load();
            EXPECT(swap.SeatOf(doom.top) == 0 && swap.SetSeat(0, doom.top) && lines()[1] == "1 " + blast.bottom);
            EXPECT(collection::CardName(collection::CardOf(
                       swap.figures, size_t(std::find_if(swap.figures.begin(), swap.figures.end(),
                                                [&](const collection::Figure& f) { return f.path == doom.top; }) -
                                            swap.figures.begin()))) ==
                   "Doom Zone"); // a top and a bottom of two swappers: named as the game does

            // Delete: both halves go, the seat empties; the trash holds two, and both come back.
            size_t listedBefore = swap.figures.size(), trashBefore = collection::Trash().size();
            EXPECT(swap.DeleteCard(doom.top, &error2) && swap.Find(doom.top) == nullptr &&
                   swap.Find(blast.bottom) == nullptr);
            EXPECT(swap.figures.size() == listedBefore - 2 && collection::Trash().size() == trashBefore + 2 &&
                   swap.SeatOf(doom.top) < 0);
            EXPECT(launcher_ui::ReadSeats(sf, session)[0].empty() && lines().size() == 4);
            std::vector<collection::TrashEntry> trash = collection::Trash();
            int undeleted = 0;
            for (const collection::TrashEntry& entry : trash)
                if (entry.file == fs::path(doom.top).filename().string() ||
                    entry.file == fs::path(blast.bottom).filename().string())
                    undeleted += !collection::Undelete(entry.id).empty();
            EXPECT(undeleted == 2);
            swap.Load();
            EXPECT(swap.figures.size() == listedBefore && swap.Find(doom.top) != nullptr &&
                   swap.Find(blast.bottom) != nullptr);
            // Deleting a half on its own deletes only it.
            EXPECT(swap.Delete(lone, &error2) && swap.Find(lone) == nullptr && swap.Find(blast.top) != nullptr);

            // Select mode (issue #187): one Reset or Delete over the picked cards. What a game uses, or an item with
            // nothing to reset, is skipped and counted; a swapper goes whole and leaves its seat.
            const collection::SwapperPaths picked = collection::CreateSwapper(2005, 1005);
            const std::string hero = collection::Create(14), anvil = collection::Create(200),
                              held = collection::Create(19), crystal = collection::Create(682);
            swap.Load();
            EXPECT(swap.SetSeat(0, picked.top) && swap.SeatOf(picked.top) == 0);
            if (otherPid > 0)
                std::ofstream(held + ".lock") << fmt::format("{{ \"game\": \"ssa\", \"pid\": {} }}", otherPid);
            swap.Load();
            launcher_ui::BatchResult reset = swap.ResetCards({ hero, anvil, held, crystal });
            EXPECT(reset.done == 2 + (otherPid > 0 ? 0 : 1) && reset.unchanged == 1 &&
                   reset.inUse == (otherPid > 0 ? 1 : 0) && reset.failed == 0);
            trashBefore = collection::Trash().size();
            launcher_ui::BatchResult removed = swap.DeleteCards({ picked.bottom, hero, held, "missing.sky" });
            const int heldGone = otherPid > 0 ? 0 : 1;
            EXPECT(removed.done == 2 + heldGone && removed.inUse == 1 - heldGone && removed.failed == 0);
            EXPECT(swap.Find(picked.top) == nullptr && swap.Find(picked.bottom) == nullptr &&
                   swap.Find(hero) == nullptr && (swap.Find(held) != nullptr) == (otherPid > 0));
            EXPECT(collection::Trash().size() == trashBefore + 3 + size_t(heldGone) && swap.SeatOf(picked.top) < 0 &&
                   launcher_ui::ReadSeats(sf, session)[0].empty());
            collection::BreakLock(held);
            EXPECT(swap.DeleteCards({ anvil }).done == 1 && swap.Find(anvil) == nullptr);
        }
        printf("Collection: library, migration, locks, seats, live refresh and icons checked\n");
    }
}

// The starter pack (issue #247): each game's own box, and the banner while the player has no character of the game.
// Runs after SweepChecks, in its collection folder; the figures it makes go to the trash.
static void StarterPackChecks()
{
    const collection::Catalogue& catalogue = collection::Catalogue::Get();
    for (const collection::Game& game : catalogue.Games())
    {
        if (game.id == "racing" || game.id == "battlegrounds" || game.id == "lostislands" || game.id == "cloudpatrol" ||
            IsCtrGame(game.id))
            continue; // no starter pack of their own
        EXPECT(!game.starter.empty());
        for (const collection::StarterFigure& starter : game.starter)
        {
            const collection::Toy* toy = catalogue.Find(starter.type);
            const collection::Game* origin =
                toy != nullptr ? catalogue.Origin(*toy, collection::StarterVariant(starter)) : nullptr;
            // Not Spyro's Adventure's box in every game.
            EXPECT(origin != nullptr && origin->id == (game.editionOf.empty() ? game.id : game.editionOf));
        }
    }

    launcher_ui::CollectionModel model;
    model.gameId = "swapforce";
    EXPECT(!model.ShowsStarterBanner(false, false)); // an empty collection: the empty state's button
    collection::Figure giant, swapper;
    const std::string giantPath = collection::Create(112);
    EXPECT(collection::Read(giantPath, giant));
    model.figures = { giant };
    EXPECT(model.ShowsStarterBanner(false, false)); // a Giant is no Swap Force character
    EXPECT(!model.ShowsStarterBanner(true, false)); // a real portal
    EXPECT(!model.ShowsStarterBanner(false, true)); // choosing for a seat
    const collection::SwapperPaths made = collection::CreateSwapper(2015, 1015);
    EXPECT(collection::Read(made.top, swapper));
    model.figures = { giant, swapper };
    EXPECT(!model.ShowsStarterBanner(false, false));
    model.gameId = "imaginators";
    EXPECT(model.ShowsStarterBanner(false, false)); // the game chosen decides

    // A swapper has two elements, one per half: the sheet names both, the Element filter finds it under either.
    const collection::SwapperPaths mixed = collection::CreateSwapper(2004, 1014); // Blast Zone top, Freeze Blade bottom
    collection::Figure mixedTop, mixedBottom, washBottom;
    EXPECT(collection::Read(mixed.top, mixedTop) && collection::Read(mixed.bottom, mixedBottom) &&
           collection::Read(made.bottom, washBottom));
    EXPECT(launcher_ui::CardElementName({ &mixedTop, &mixedBottom }) == "Fire / Water");
    EXPECT(launcher_ui::CardElementName({ &swapper, &washBottom }) == "Water");
    EXPECT(launcher_ui::CardElementName({ &giant, nullptr }) == launcher_ui::ElementName(giant.toy->element));
    // A dragged card stays under the pointer where it was grabbed, kept inside its picture (#851).
    {
        const ImVec2 inside = launcher_ui::GrabOffset(ImVec2(130, 75), ImVec2(100, 50), 80);
        const ImVec2 below = launcher_ui::GrabOffset(ImVec2(90, 200), ImVec2(100, 50), 80);
        EXPECT(inside.x == 30 && inside.y == 25);
        EXPECT(below.x == 0 && below.y == 80);
    }
    // The sheet's badges, each with its mark and colour: one element badge cut in two for a swapper of two elements, the
    // bottom's movement by its Swap Zone name ("Speed"), Kaos' own mark and name, an item family's mark in its colour, a version's mark.
    {
        using Mark = launcher_ui::SheetBadge::Mark;
        const auto mixedBadges = launcher_ui::SheetBadges({ &mixedTop, &mixedBottom });
        EXPECT(mixedBadges.size() == 2);
        if (mixedBadges.size() == 2)
        {
            EXPECT(mixedBadges[0].text == "Fire / Water" && mixedBadges[0].mark == Mark::Element &&
                   mixedBadges[0].toy == mixedTop.toy && mixedBadges[0].lower == mixedBottom.toy &&
                   mixedBadges[0].color == collection::ElementRgb(collection::Element::Fire) &&
                   mixedBadges[0].lowerColor == collection::ElementRgb(collection::Element::Water));
            EXPECT(mixedBadges[1].text == "Speed" && mixedBadges[1].mark == Mark::Type &&
                   mixedBadges[1].toy == mixedBottom.toy && !mixedBadges[1].color);
        }
        const auto washBadges = launcher_ui::SheetBadges({ &swapper, &washBottom });
        EXPECT(washBadges.size() == 2 && washBadges[0].text == "Water" && washBadges[0].lower == nullptr &&
               !washBadges[0].lowerColor);
        const auto giantBadges = launcher_ui::SheetBadges({ &giant, nullptr });
        EXPECT(giantBadges.size() == 2 && giantBadges[0].mark == Mark::Element && giantBadges[0].toy == giant.toy &&
               giantBadges[1].text == launcher_ui::CategoryLabel(collection::Category::Giant) &&
               giantBadges[1].mark == Mark::Type && giantBadges[1].toy == giant.toy && !giantBadges[1].color);
        collection::Figure kaos, item, legendary;
        EXPECT(collection::Read(collection::Create(627), kaos) && collection::Read(collection::Create(200), item));
        const auto kaosBadges = launcher_ui::SheetBadges({ &kaos, nullptr });
        EXPECT(kaosBadges.size() == 2 && kaosBadges[0].text == "Kaos" && kaosBadges[0].mark == Mark::Element &&
               kaosBadges[0].toy == kaos.toy && kaosBadges[1].mark == Mark::Type);
        const auto itemBadges = launcher_ui::SheetBadges({ &item, nullptr });
        EXPECT(itemBadges.size() == 1 && itemBadges[0].text == launcher_ui::CategoryLabel(item.toy->category) &&
               itemBadges[0].mark == Mark::Element && itemBadges[0].color == 0x1E8F82u);
        for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
            for (const collection::Variant& variant : toy.variants)
                if (variant.kind == collection::VariantKind::Legendary && legendary.toy == nullptr)
                    EXPECT(collection::Read(collection::Create(toy.type, variant.id), legendary));
        const auto legendaryBadges = launcher_ui::SheetBadges({ &legendary, nullptr });
        EXPECT(legendaryBadges.size() == 3 && legendaryBadges[0].mark == Mark::Version &&
               legendaryBadges[0].text == launcher_ui::KindLabel(collection::VariantKind::Legendary) &&
               legendaryBadges[0].color == collection::VariantKindRgb(collection::VariantKind::Legendary));
        // The version's mark alone: white, centred, on a clear square; nothing for Base.
        EXPECT(collection::VariantKindMark(collection::VariantKind::Base, 32).Empty());
        for (collection::VariantKind kind : { collection::VariantKind::Legendary, collection::VariantKind::Dark,
                 collection::VariantKind::Series, collection::VariantKind::Shape })
        {
            const collection::Image mark = collection::VariantKindMark(kind, 32);
            size_t white = 0;
            for (uint32_t pixel : mark.rgba)
                white += (pixel >> 24) == 0xFF && (pixel & 0xFFFFFF) == 0xFFFFFF;
            EXPECT(mark.width == 32 && mark.height == 32 && white >= 40 && (mark.rgba.front() >> 24) == 0 &&
                   (mark.rgba.back() >> 24) == 0);
            // A full centre, except where the mark has a hole there (Series' two dots, Dark's crescent).
            const bool centre = (mark.rgba[16 * 32 + 16] >> 24) == 0xFF;
            EXPECT(centre == (kind != collection::VariantKind::Series && kind != collection::VariantKind::Dark));
        }
    }
    model.gameId = "swapforce";
    model.figures = { giant, mixedTop, mixedBottom };
    for (collection::Element element : { collection::Element::Fire, collection::Element::Water })
    {
        launcher_ui::ShelfFilter filter;
        filter.element = int(element);
        std::vector<collection::Figure> shown;
        model.Shelf(filter, shown);
        EXPECT(shown.size() == 2 && collection::Cards(shown).size() == 1);
    }
    for (const std::string& path : { giantPath, made.top, made.bottom, mixed.top, mixed.bottom })
        EXPECT(collection::Delete(path));
    printf("Collection: starter packs checked\n");
}

// The Collection bug sweep (issue #9) on the shared library: backups that follow the figure, atomic writes, names, imports,
// exports, labels, nicknames, locks and the seats of Tidy. Runs after CollectionChecks, in its collection folder.
static void SweepChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    const fs::path folder = collection::Folder();
    auto bytesOf = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    auto put = [](const fs::path& path, const std::string& bytes) { std::ofstream(path, std::ios::binary) << bytes; };
    std::string error;
    auto trashOf = [](const std::string& file) {
        for (const collection::TrashEntry& entry : collection::Trash())
            if (entry.file == file)
                return entry.id;
        return std::string();
    };

    // S-09: the backups follow the figure, not its file name.
    {
        const std::string first = collection::Create(14, 0, "950 Sweep A.sky");
        collection::Figure figure;
        EXPECT(!first.empty() && collection::Read(first, figure));
        figure.stats.gold = 77;
        EXPECT(collection::WriteStats(first, figure.stats) && collection::Backups(first).size() == 1);
        const std::string oldBackup =
            collection::Backups(first).empty() ? std::string("none") : collection::Backups(first).front();
        EXPECT(collection::Delete(first) && !fs::exists(folder / "backups" / "950 Sweep A.sky"));
        const std::string second = collection::Create(14, 0, "950 Sweep A.sky"); // the freed name, another figure
        EXPECT(second == first && collection::Backups(second).empty());
        // Restore refuses a backup of another figure (its serial), and of another toy type.
        const std::string id = trashOf("950 Sweep A.sky");
        const fs::path trashed = folder / "trash" / (id + ".backups") / fs::path(oldBackup).filename();
        EXPECT(fs::exists(trashed));
        EXPECT(!collection::Restore(second, trashed.string(), &error) && !error.empty());
        const std::string other = collection::Create(16, 0, "950 Sweep B.sky");
        EXPECT(!collection::Restore(other, trashed.string(), &error));
        fs::create_directories(folder / "backups" / "950 Sweep B.sky");
        std::error_code copied;
        fs::copy_file(trashed, folder / "backups" / "950 Sweep B.sky" / "2026-01-01T000000Z.sky", copied);
        EXPECT(collection::Backups(other).empty() &&
               !collection::Restore(
                   other, (folder / "backups" / "950 Sweep B.sky" / "2026-01-01T000000Z.sky").string(), &error));
        // Undelete brings the backups back, and Restore from them works; Delete for good takes them away.
        const std::string renamed = collection::Undelete(id); // its name is taken by `second`: it comes back as "(2)"
        EXPECT(!renamed.empty() && renamed != first && collection::Backups(renamed).size() == 1);
        const std::vector<std::string> kept = collection::Backups(renamed);
        EXPECT(!kept.empty() && collection::Restore(renamed, kept.front()));
        EXPECT(collection::Delete(renamed));
        const std::string latest = trashOf(fs::path(renamed).filename().string());
        if (latest.empty())
            return;
        EXPECT(fs::exists(folder / "trash" / (latest + ".backups")));
        EXPECT(collection::DeleteForGood(latest) && !fs::exists(folder / "trash" / (latest + ".backups")));
        EXPECT(collection::Delete(second) && collection::Delete(other));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
        fs::remove_all(folder / "backups" / "950 Sweep B.sky");
    }

    // S-09 / S-20: Rename moves the backups (also onto a name that already has a folder), refuses what cannot move.
    {
        const std::string a = collection::Create(14, 0, "951 Rename.sky");
        collection::Figure figure;
        collection::Read(a, figure);
        figure.stats.gold = 5;
        EXPECT(collection::WriteStats(a, figure.stats) && collection::Backups(a).size() == 1);
        fs::create_directories(folder / "backups" / "951 Moved.sky");
        put(folder / "backups" / "951 Moved.sky" / "orphan.sky", "x"); // a stray file in the target's folder
        EXPECT(collection::Rename(a, "951 Moved", &error));
        const std::string moved = collection::PathOf("951 Moved.sky");
        EXPECT(fs::exists(moved) && !fs::exists(a) && collection::Backups(moved).size() == 1 &&
               !fs::exists(folder / "backups" / "951 Rename.sky"));
        // A name differing in case only (the same file on a case-insensitive disk).
        EXPECT(collection::Rename(moved, "951 MOVED.sky", &error));
        bool listed = false;
        for (const auto& entry : fs::directory_iterator(folder))
            listed = listed || entry.path().filename() == "951 MOVED.sky";
        EXPECT(listed && collection::Backups(collection::PathOf("951 MOVED.sky")).size() == 1);
        // Names no file system or Windows accepts: reserved, trailing dot, over-long.
        const std::string current = collection::PathOf("951 MOVED.sky");
        EXPECT(collection::Rename(current, "CON", &error) && fs::exists(collection::PathOf("_CON.sky")));
        EXPECT(collection::Rename(collection::PathOf("_CON.sky"), "dotted. ", &error) &&
               fs::exists(collection::PathOf("dotted.sky")));
        EXPECT(collection::Rename(collection::PathOf("dotted.sky"), std::string(300, 'n'), &error));
        std::string longName;
        for (const auto& entry : fs::directory_iterator(folder))
            if (entry.path().filename().string().rfind("nnnn", 0) == 0)
                longName = entry.path().filename().string();
        EXPECT(longName.size() == 80 && longName.substr(76) == ".sky");
        EXPECT(collection::Delete(collection::PathOf(longName)));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
        fs::remove_all(folder / "backups");
    }

    // S-22: the backups of one second sort by their number, newest first, and Prune removes the oldest.
    {
        const std::string a = collection::Create(14, 0, "952 Order.sky");
        const std::string dump = bytesOf(a);
        fs::create_directories(folder / "backups" / "952 Order.sky");
        for (const char* name : { "2026-10-24T101500Z.sky", "2026-10-24T101500Z-2.sky", "2026-10-24T101500Z-10.sky",
                 "2026-10-24T101459Z-3.sky" })
            put(folder / "backups" / "952 Order.sky" / name, dump);
        std::vector<std::string> names;
        for (const std::string& backup : collection::Backups(a))
            names.push_back(fs::path(backup).filename().string());
        EXPECT((names == std::vector<std::string>{ "2026-10-24T101500Z-10.sky", "2026-10-24T101500Z-2.sky",
                             "2026-10-24T101500Z.sky", "2026-10-24T101459Z-3.sky" }));
        EXPECT(collection::PruneBackups(a, 2) == 2 &&
               fs::exists(folder / "backups" / "952 Order.sky" / "2026-10-24T101500Z-10.sky") &&
               !fs::exists(folder / "backups" / "952 Order.sky" / "2026-10-24T101500Z.sky"));
        fs::remove_all(folder / "backups");
        EXPECT(collection::Delete(a));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
    }

    // S-10: Restore, stats and Import write a new file and rename it over: a second name for the old one keeps the old bytes.
    {
        const std::string a = collection::Create(14, 0, "953 Atomic.sky");
        const std::string before = bytesOf(a);
        const fs::path link = folder / "953 Atomic.link";
        std::error_code linked;
        fs::create_hard_link(a, link, linked);
        if (linked)
            printf("SKIP atomic writes: no hard links (%s)\n", linked.message().c_str());
        else
        {
            collection::Figure figure;
            collection::Read(a, figure);
            figure.stats.gold = 321;
            const std::string backup = collection::Backup(a);
            EXPECT(collection::WriteStats(a, figure.stats) && bytesOf(a) != before && bytesOf(link) == before);
            fs::remove(link);
            fs::create_hard_link(a, link);
            const std::string played = bytesOf(a);
            EXPECT(collection::Restore(a, backup) && bytesOf(a) == before && bytesOf(link) == played);
            fs::remove(link);
            fs::create_hard_link(a, link);
            EXPECT(collection::ResetToNew(a) && bytesOf(link) == before);
            fs::remove(link);
        }
        EXPECT(collection::Delete(a));
        fs::remove_all(folder / "backups");
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
    }

    // S-21: Import takes a plain file of a dump's size, and a copy that fails leaves nothing in the collection.
    {
        FigureData tag = figures::CreateFigure(14, 0);
        const std::string bytes(reinterpret_cast<const char*>(tag.data()), tag.size());
        const fs::path big = scratch / "big.sky", ok = scratch / "ok.sky";
        put(big, bytes + std::string(2 << 20, 'x'));
        put(ok, bytes + "tool data");
        EXPECT(collection::Import({ big.string() }).invalid == 1 && collection::Import({ big.string() }).added == 0);
        collection::ImportReport report = collection::Import({ ok.string() });
        EXPECT(report.added == 1 && !report.paths.empty() && bytesOf(report.paths.front()) == bytes + "tool data" &&
               NoAtomicTemporary(report.paths.front()));
        if (report.paths.empty())
            report.paths.push_back(collection::PathOf("missing.sky"));
#ifndef _WIN32
        // A write that dies half-way (the file size limit) leaves no half-written dump behind.
        FigureData other = figures::CreateFigure(16, 0);
        const fs::path second = scratch / "second.sky";
        put(second, std::string(reinterpret_cast<const char*>(other.data()), other.size()));
        size_t listed = collection::List().size();
        rlimit previous{}, limited{};
        getrlimit(RLIMIT_FSIZE, &previous);
        limited = previous;
        limited.rlim_cur = 512;
        auto oldHandler = std::signal(SIGXFSZ, SIG_IGN);
        setrlimit(RLIMIT_FSIZE, &limited);
        collection::ImportReport failed = collection::Import({ second.string() });
        setrlimit(RLIMIT_FSIZE, &previous);
        std::signal(SIGXFSZ, oldHandler);
        EXPECT(failed.added == 0 && failed.invalid == 1 && collection::List().size() == listed &&
               NoAtomicTemporary(collection::PathOf("second.sky")));
        EXPECT(!fs::exists(collection::PathOf("second.sky")));
#endif
        EXPECT(collection::Delete(report.paths.front()));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
    }

    // S-08: a played copy and its older copy are one toy: both are kept, and the second is said.
    {
        const std::string a = collection::Create(14, 0, "954 Twin.sky");
        const std::string original = bytesOf(a);
        const fs::path outside = scratch / "twin-original.sky";
        put(outside, original);
        collection::Figure figure;
        collection::Read(a, figure);
        figure.stats.experience = 4000;
        EXPECT(collection::WriteStats(a, figure.stats));
        collection::ImportReport report = collection::Import({ outside.string() });
        EXPECT(report.added == 1 && report.sameToy == 1 && report.duplicates == 0);
        EXPECT(collection::Import({ outside.string() }).duplicates == 1); // the same bytes are still skipped
        EXPECT(collection::Delete(a));
        if (!report.paths.empty())
            EXPECT(collection::Delete(report.paths.front()));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
        fs::remove_all(folder / "backups");
    }

    // S-12: Export keeps what is in the destination.
    {
        const std::string a = collection::Create(14, 0, "955 Export.sky");
        const fs::path out = scratch / "export-out";
        fs::create_directories(out);
        put(out / "955 Export.sky", "someone else's file");
        EXPECT(collection::Export({ a }, out.string()) == 1);
        EXPECT(bytesOf(out / "955 Export.sky") == "someone else's file" &&
               bytesOf(out / "955 Export (2).sky") == bytesOf(a));
        EXPECT(collection::Export({ a }, out.string()) == 1 &&
               !fs::exists(out / "955 Export (3).sky")); // the same bytes are not copied again
        EXPECT(collection::Delete(a));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
    }

    // S-16 / S-17: nicknames are well-formed text, labels are trimmed and bounded.
    {
        figures::FigureStats stats;
        figures::SetNicknameUtf8(stats, "\xC0\xAF"
                                        "ab"); // an overlong form
        EXPECT(figures::NicknameUtf8(stats) == "ab");
        figures::SetNicknameUtf8(stats, "\xED\xA0\x80x"); // a lone surrogate
        EXPECT(figures::NicknameUtf8(stats) == "x");
        figures::SetNicknameUtf8(stats, "a\x01\x1F\x7F"
                                        "b\xC2\x85"
                                        "c"); // controls, C1 included
        EXPECT(figures::NicknameUtf8(stats) == "abc");
        figures::SetNicknameUtf8(stats, "\xF0\x9F\x98\x80z\xFF"
                                        "q"); // a character outside the plane the fonts have, a stray byte
        EXPECT(figures::NicknameUtf8(stats) == "?zq");
        figures::SetNicknameUtf8(stats, "\xC3\xA9\xE2\x82\xAC"); // e acute, euro sign
        EXPECT(figures::NicknameUtf8(stats) == "\xC3\xA9\xE2\x82\xAC");
        stats.nickname = { u'o', char16_t(0xD83D), u'k', 0, u'z' }; // half a pair is not text; a zero ends it
        EXPECT(figures::NicknameUtf8(stats) == "o?k");
        std::string sixteen;
        for (int i = 0; i < 20; i++)
            sixteen += "\xE2\x82\xAC";
        figures::SetNicknameUtf8(stats, sixteen);
        EXPECT(stats.nickname.size() == 16);

        EXPECT(collection::CleanLabel("   ").empty() && collection::CleanLabel("  Hi\tthere \n") == "Hi there");
        EXPECT(collection::CleanLabel("a\x01"
                                      "b\x7F") == "ab");
        std::string wide;
        for (int i = 0; i < 40; i++)
            wide += "\xC3\xA9"; // 80 bytes
        const std::string cut = collection::CleanLabel(wide);
        EXPECT(cut.size() == collection::MaxLabelBytes && cut.size() % 2 == 0 && cut.substr(0, 2) == "\xC3\xA9");
        const std::string odd =
            collection::CleanLabel(std::string(63, 'a') + "\xC3\xA9"); // the last character would cross the limit
        EXPECT(odd.size() == 63);
        const std::string a = collection::Create(14, 0, "956 Label.sky");
        EXPECT(collection::SetLabel(a, "  Splashy  "));
        collection::Figure figure;
        collection::Read(a, figure);
        EXPECT(figure.label == "Splashy");
        EXPECT(collection::SetLabel(a, "   \t ") && collection::Read(a, figure) && figure.label.empty());
        EXPECT(collection::Delete(a));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
    }

    // Add a figure: the Wii-only Bowser, Donkey Kong and their vehicles cannot be created for the Xbox 360 games.
    {
        for (const char* game : { "superchargers", "imaginators" })
            for (uint16_t type : { 3233, 3240, 3423, 3424 })
                EXPECT(!launcher_ui::CanCreateFor(game, type));
        for (uint16_t type : { 3233, 3240, 3423, 3424 })
            EXPECT(launcher_ui::CanCreateFor("racing", type));
        const collection::Toy* later = nullptr;
        for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
            if (later == nullptr && toy.game == "imaginators" &&
                !collection::Catalogue::Get().Accepts("superchargers", toy.type))
                later = &toy;
        EXPECT(later != nullptr && launcher_ui::CanCreateFor("superchargers", later->type));
    }

    // S-07: Tidy leaves a starter that sits on a seat.
    {
        const collection::Game& ssa = *collection::Catalogue::Get().FindGame("ssa");
        const std::string session = launcher_ui::SessionFile(ssa);
        launcher_ui::CollectionModel model;
        model.Load();
        // The games here share one portal.txt: restore its bytes, not the seats as SSA reads them (another game's
        // swapper reads onto an SSA seat that SetSeat would refuse).
        std::string portalBefore;
        {
            std::ifstream in(session, std::ios::binary);
            portalBefore.assign(std::istreambuf_iterator<char>(in), {});
        }
        EXPECT(collection::CreateMissing({ 11, 12 }) >= 1);
        std::vector<std::string> starters = collection::UntouchedStarters();
        EXPECT(starters.size() >= 2);
        const std::string seated = starters.front();
        model.Load();
        EXPECT(model.SetSeat(1, seated) && model.SeatOf(seated) == 1);
        EXPECT(collection::UntouchedStarters(model.OnPortal()).size() + 1 == collection::UntouchedStarters().size());
        const int moved = model.Tidy();
        EXPECT(moved >= 1 && fs::exists(seated) && model.Find(seated) != nullptr && model.SeatOf(seated) == 1);
        EXPECT(launcher_ui::ReadSeats(ssa, session)[1] == seated);
        EXPECT(model.SetSeat(1, ""));
        EXPECT(collection::Tidy() == 1 && !fs::exists(seated)); // unseated, it goes
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
        std::ofstream(session, std::ios::binary | std::ios::trunc) << portalBefore;
        model.Load();
    }

    // S-23: the lock is taken by one process only; a stale lock is taken over; no temporary file is left.
    {
        const std::string a = collection::Create(14, 0, "957 Lock.sky");
        EXPECT(collection::Lock(a, "ssa") && collection::GetLock(a).mine && collection::Lock(a, "ssa"));
        collection::Unlock(a);
        EXPECT(!fs::exists(a + ".lock"));
        std::ofstream(a + ".lock") << fmt::format("{{ \"game\": \"ssa\", \"pid\": {} }}", 99999999);
        EXPECT(collection::GetLock(a).stale && collection::Lock(a, "launcher") && collection::GetLock(a).mine);
        collection::Unlock(a);
        std::error_code leftovers;
        for (const auto& entry : fs::directory_iterator(folder, leftovers))
            EXPECT(entry.path().filename().string().find(".new.") == std::string::npos);
#ifndef _WIN32
        // Sixteen processes ask at the same instant: exactly one gets it.
        for (int round = 0; round < 3; round++)
        {
            const fs::path go = scratch / fmt::format("lock-go-{}", round);
            int pipes[2];
            EXPECT(pipe(pipes) == 0);
            std::vector<pid_t> children;
            for (int i = 0; i < 16; i++)
            {
                pid_t child = fork();
                if (child == 0)
                {
                    while (!fs::exists(go))
                    {}
                    char won = collection::Lock(a, "race") ? '1' : '0';
                    (void)!write(pipes[1], &won, 1);
                    sleep(3);
                    _exit(0);
                }
                children.push_back(child);
            }
            {
                std::ofstream(go) << "go";
            }
            int winners = 0;
            for (int i = 0; i < 16; i++)
            {
                char won = 0;
                if (read(pipes[0], &won, 1) == 1)
                    winners += won == '1';
            }
            EXPECT(winners == 1);
            for (pid_t child : children)
            {
                kill(child, SIGKILL);
                waitpid(child, nullptr, 0);
            }
            close(pipes[0]);
            close(pipes[1]);
            collection::BreakLock(a);
        }
#endif
        EXPECT(collection::Delete(a));
        for (const collection::TrashEntry& entry : collection::Trash())
            collection::DeleteForGood(entry.id);
    }
    printf(
        "Collection sweep: backups, atomic writes, names, import, export, labels, nicknames, tidy and locks checked\n");
}

// The portal status: the VID:PID table, the status logic with fake enumerators, and the USB lists (a fake sysfs, Windows ids).
static void PortalChecks(const std::filesystem::path& scratch)
{
    using namespace launcher_portal;
    EXPECT(ModelName(0x1430, 0x0150) == "Portal of Power");
    EXPECT(ModelName(0x1430, 0x1F17) == "Xbox 360 portal");
    EXPECT(ModelName(0x1430, 0x09AA) == "Xbox One portal" && ModelName(0x24C6, 0xFA00) == "Xbox 360 portal");
    EXPECT(ModelName(0x24C6, 0x5000).empty());
    EXPECT(ModelName(0x1430, 0x0ABC) == "Skylanders portal (1430:0ABC)");
    EXPECT(ModelName(0x045E, 0x0150).empty());

    Status plugged = Query([] { return Scan{ true, { { 0x1430, 0x0150 } } }; });
    EXPECT(plugged.connected && plugged.Line() == "Portal: Portal of Power");
    Status other = Query([] { return Scan{ true, { { 0x1430, 0x0ABC } } }; });
    EXPECT(other.Line() == "Portal: Skylanders portal (1430:0ABC)");
    Status unplugged = Query([] { return Scan{ true, {} }; });
    EXPECT(!unplugged.connected && unplugged.Line() == "Portal: not detected");
    Status foreign = Query([] { return Scan{ true, { { 0x045E, 0x0150 } } }; });
    EXPECT(!foreign.connected && foreign.Line() == "Portal: not detected");
    Status failed = Query([] { return Scan{}; });
    EXPECT(!failed.connected && failed.Line().empty());

    // An Xbox portal is not a HID device: the USB list finds it while HID finds nothing (the issue's Linux player).
    Status xbox = MakeStatus(Merge(Scan{ true, {} }, Scan{ true, { { 0x1D6B, 0x0002 }, { 0x1430, 0x1F17 } } }));
    EXPECT(xbox.connected && xbox.Line() == "Portal: Xbox 360 portal");
    Status xboxOne = MakeStatus(Merge(Scan{}, Scan{ true, { { 0x1430, 0x09AA } } }));
    EXPECT(xboxOne.available && xboxOne.connected && xboxOne.Line() == "Portal: Xbox One portal");
    Scan both = Merge(Scan{ true, { { 0x1430, 0x0150 } } }, Scan{ true, { { 0x1430, 0x0150 }, { 0x1430, 0x1F17 } } });
    EXPECT(both.devices.size() == 2 && both.devices[0].productId == 0x0150 && both.devices[1].productId == 0x1F17);
    EXPECT(!Merge(Scan{}, Scan{}).available);

    // Linux: one folder per device with its ids as 4 hex digits; interfaces ("1-2:1.0") have none. Not on Windows,
    // where a folder name can't hold the interface's ':'.
#if !defined(_WIN32)
    const std::filesystem::path sys = scratch / "portal-sysfs";
    std::filesystem::remove_all(sys);
    auto ids = [&](const char* folder, const char* vendor, const char* product) {
        std::filesystem::create_directories(sys / folder);
        if (vendor != nullptr)
            std::ofstream(sys / folder / "idVendor") << vendor << "\n";
        if (product != nullptr)
            std::ofstream(sys / folder / "idProduct") << product << "\n";
    };
    ids("usb1", "1d6b", "0002");
    ids("1-2", "1430", "1f17");
    ids("1-2:1.0", nullptr, nullptr);
    ids("1-3", "24c6", "zz00");
    Scan listed = ListSysfsUsb(sys.string());
    bool foundXbox = false;
    for (const Device& device : listed.devices)
        foundXbox = foundXbox || (device.vendorId == 0x1430 && device.productId == 0x1F17);
    EXPECT(listed.available && listed.devices.size() == 2 && foundXbox);
    EXPECT(!ListSysfsUsb((sys / "missing").string()).available);
    std::filesystem::remove_all(sys);
#endif

    // Windows: device instance ids from the configuration manager.
    Device device;
    EXPECT(ParseWindowsUsbId("USB\\VID_1430&PID_1F17\\5&2B6A1E9&0&3", device) && device.vendorId == 0x1430 &&
           device.productId == 0x1F17);
    EXPECT(ParseWindowsUsbId("usb\\vid_24c6&pid_fa00&mi_00\\7&1", device) && device.vendorId == 0x24C6 &&
           device.productId == 0xFA00);
    EXPECT(!ParseWindowsUsbId("HID\\VID_1430&PID_0150\\1", device));
    EXPECT(!ParseWindowsUsbId("USB\\VID_14&PID_0150", device));
    EXPECT(!ParseWindowsUsbId("USB\\ROOT_HUB30\\4&1", device));
    printf("Portal status: table, status line and USB lists checked\n");
}

// Hold to confirm (HoldConfirm): the timing, a release or the pointer leaving cancels, one action per press, buttons
// told apart by their ID even when their labels are the same.
void HoldChecks()
{
    using launcher_ui::HoldConfirm;
    bool done = false;
    {
        // Timing: full after a second, acts once, not again while still held.
        HoldConfirm hold;
        EXPECT(hold.Update(7, true, true, 1000, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 1500, done) == 0.5f && !done);
        EXPECT(hold.Update(7, true, true, 1999, done) < 1.0f && !done);
        EXPECT(hold.Update(7, true, true, 2000, done) == 1.0f && done);
        EXPECT(hold.Update(7, true, true, 2016, done) == 1.0f && !done);
        EXPECT(hold.Update(7, true, true, 5000, done) == 1.0f && !done);
        // Released, then pressed again: a new hold, which acts once more.
        EXPECT(hold.Update(7, false, false, 5100, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 6000, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 7000, done) == 1.0f && done);
    }
    {
        // Released early: nothing happens, and the next press starts from empty.
        HoldConfirm hold;
        hold.Update(7, true, true, 0, done);
        EXPECT(hold.Update(7, true, true, 600, done) == 0.6f && !done);
        EXPECT(hold.Update(7, false, false, 650, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 700, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 1600, done) == 0.9f && !done);
        EXPECT(hold.Update(7, true, true, 1700, done) == 1.0f && done);
    }
    {
        // The pointer leaves while pressing: cancelled, and coming back while still pressed does not resume it.
        HoldConfirm hold;
        hold.Update(7, true, true, 0, done);
        EXPECT(hold.Update(7, false, true, 500, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 600, done) == 0.0f && !done);
        EXPECT(hold.Update(7, true, true, 3000, done) == 0.0f && !done);
        EXPECT(hold.Update(7, false, false, 3100, done) == 0.0f && !done);
        hold.Update(7, true, true, 3200, done);
        EXPECT(hold.Update(7, true, true, 4200, done) == 1.0f && done);
    }
    {
        // Identity: two "Delete for good" buttons (one per trash entry) are drawn every frame; only the held one fills,
        // and the other one, drawn before or after it, doesn't reset it. This is what never completed before.
        HoldConfirm hold;
        for (uint64_t now = 0; now < 1000; now += 16)
        {
            EXPECT(hold.Update(1, false, true, now, done) == 0.0f && !done);
            EXPECT(hold.Update(2, true, true, now, done) == float(now) / 1000.0f && !done);
            EXPECT(hold.Update(3, false, true, now, done) == 0.0f && !done);
        }
        hold.Update(1, false, true, 1000, done);
        EXPECT(hold.Update(2, true, true, 1000, done) == 1.0f && done);
        // Its entry is gone; the one now under the pointer is not active (ImGui wants a new click), and nothing else acts
        // until the input is released, even an activate key held on the next button.
        EXPECT(hold.Update(3, true, true, 3000, done) == 0.0f && !done);
        EXPECT(hold.Update(3, false, false, 3016, done) == 0.0f && !done);
        hold.Update(3, true, true, 3100, done);
        EXPECT(hold.Update(3, true, true, 4100, done) == 1.0f && done);
    }
    printf("Hold to confirm: timing, cancel and identity checked\n");
}

// Edit stats and names (#9 S-11, S-17): Save keeps what a game changed meanwhile, a name of spaces is no name.
void EditChecks()
{
    using launcher_ui::MergeEditedStats;
    figures::FigureStats base{};
    base.experience = 9000;
    base.gold = 2400;
    base.heroPoints = 3;
    base.playSeconds = 600;
    figures::SetNicknameUtf8(base, "Splash");
    // The game played it while the editor was open: more time, more gold.
    figures::FigureStats now = base;
    now.playSeconds = 4200;
    now.gold = 2600;
    // The player changed the experience only: the game's gold and time stay.
    figures::FigureStats edited = base;
    edited.experience = 12000;
    figures::FigureStats saved = MergeEditedStats(now, base, edited, "Splash", "Splash");
    EXPECT(saved.experience == 12000 && saved.gold == 2600 && saved.playSeconds == 4200 && saved.heroPoints == 3);
    EXPECT(figures::NicknameUtf8(saved) == "Splash");
    // The gold and the nickname changed here: they win over the game's.
    edited.gold = 100;
    saved = MergeEditedStats(now, base, edited, "Splash", "Gill");
    EXPECT(saved.gold == 100 && saved.playSeconds == 4200 && figures::NicknameUtf8(saved) == "Gill");
    // Edited for Giants (level 15) and a hat given in Trap Team: the hat goes as the game gives one (the slots it reads
    // cleared, the hat in its year's slot) over the one the game gave meanwhile (#299); the game's gold stays.
    now.ssaHat = 4;
    edited = base;
    figures::SetExperienceFor(edited, figures::LevelCap("giants"), figures::LevelExperience[14]);
    figures::SetHatFor(edited, "trapteam", 249);
    saved = MergeEditedStats(now, base, edited, "Splash", "Splash");
    EXPECT(figures::TotalExperience(saved) == 96500 && saved.swapForceHat == 249 && saved.ssaHat == 0 &&
           figures::HatFor(saved, "trapteam") == 249 && saved.gold == 2600);
    edited = base;
    edited.gold = 7;
    EXPECT(MergeEditedStats(now, base, edited, "Splash", "Splash").ssaHat == 4); // no hat given: the game's stays
    // Edited for Spyro's Adventure (cap 10): its part only; a figure Giants took to level 15 keeps those levels.
    figures::FigureStats high = base;
    figures::SetTotalExperience(high, 96500);
    edited = high;
    figures::SetExperienceFor(edited, figures::LevelCap("ssa"), 13000);
    saved = MergeEditedStats(high, high, edited, "Splash", "Splash");
    EXPECT(saved.experience == 13000 && saved.giantsExperience == 63500);
    // Edited for Swap Force (cap 20): the third part is saved too; edited in Giants it stays.
    edited = base;
    figures::SetExperienceFor(edited, figures::LevelCap("swapforce"), figures::LevelExperience[19]);
    saved = MergeEditedStats(now, base, edited, "Splash", "Splash");
    EXPECT(figures::TotalExperience(saved) == 197500 && saved.swapForceExperience == 101000 && saved.gold == 2600);
    edited = saved;
    figures::SetExperienceFor(edited, figures::LevelCap("giants"), 40000);
    saved = MergeEditedStats(saved, saved, edited, "Splash", "Splash");
    EXPECT(saved.experience == 33000 && saved.giantsExperience == 7000 && saved.swapForceExperience == 101000);
    // Upgrades: changed here they win, otherwise the game's stay.
    edited = base;
    edited.upgrades = 0x0075;
    now.upgrades = 0x0004;
    saved = MergeEditedStats(now, base, edited, "Splash", "Splash");
    EXPECT(saved.upgrades == 0x0075);
    edited = base;
    edited.gold = 5;
    EXPECT(MergeEditedStats(now, base, edited, "Splash", "Splash").upgrades == 0x0004);
    // The Wow Pow and the other path's upgrades: the Edit sheet's bits 10-13 go to the figure's extra area
    // (FigureStats::wowPow, otherPathUpgrades), not the field.
    edited = base;
    collection::UpgradeTable plainTable = collection::Upgrades(*collection::Catalogue::Get().Find(14), "giants", "en");
    collection::StoreEditorBits(plainTable,
        uint16_t(collection::EditorBits(plainTable, edited) | 1 << collection::UpgradeWowPowBit |
                 5 << collection::UpgradeOtherPathBit),
        edited);
    saved = MergeEditedStats(now, base, edited, "Splash", "Splash");
    EXPECT(saved.wowPow == 1 && saved.otherPathUpgrades == 5 && saved.upgrades == now.upgrades);
    edited = base;
    edited.gold = 7;
    now.otherPathUpgrades = 3;
    EXPECT(MergeEditedStats(now, base, edited, "Splash", "Splash").otherPathUpgrades == 3); // the game's stays
    // Without the disc's upgrade texts, a swapper half still gets a half's 8 (#338): 3 basic, 2 for each path from bit 5,
    // the Soul Gem at bit 7, never a Skylander's 4-3-3.
    for (collection::Category category : { collection::Category::SwapTop, collection::Category::SwapBottom })
    {
        const collection::Toy* half = nullptr;
        for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
            if (toy.category == category && half == nullptr)
                half = &toy;
        EXPECT(half != nullptr);
        if (half == nullptr)
            continue;
        const collection::UpgradeTable table = collection::Upgrades(*half, "no-such-game", "en");
        std::vector<std::pair<int, collection::UpgradePath>> layout;
        for (const collection::Upgrade& upgrade : table.upgrades)
            layout.emplace_back(upgrade.bit, upgrade.path);
        using collection::UpgradePath;
        const std::vector<std::pair<int, UpgradePath>> expected = { { 2, UpgradePath::Basic },
            { 3, UpgradePath::Basic }, { 4, UpgradePath::Basic }, { 5, UpgradePath::First }, { 6, UpgradePath::First },
            { 5, UpgradePath::Second }, { 6, UpgradePath::Second }, { 7, UpgradePath::SoulGem } };
        EXPECT(layout == expected);
        EXPECT(
            table.upgrades.size() == 8 && table.upgrades.front().price == 300 && table.upgrades.back().price == 3500);
        EXPECT(collection::MostUpgrades(table) == 6); // "of 6": one path at a time
    }
    // "N of M" counts what can be bought at once: one path's (8 of a Skylander's 11), both in a game that keeps them.
    collection::UpgradeTable most = collection::Upgrades(*collection::Catalogue::Get().Find(14), "no-such-game", "en");
    EXPECT(most.upgrades.size() == 11 && collection::MostUpgrades(most) == 8);
    most.keepsOtherPath = true;
    EXPECT(collection::MostUpgrades(most) == 11);

    // The sheet's Hats row: the hat each game that takes the figure shows, by name (#299).
    collection::Figure eruptor;
    eruptor.type = 9;
    eruptor.toy = collection::Catalogue::Get().Find(9);
    eruptor.stats.giantsHat =
        6; // a hat of 2011 in Giants' slot, as the library wrote before: Spyro's Adventure reads none
    EXPECT(launcher_ui::HatsText(eruptor) == "Giants, Swap Force, Trap Team, SuperChargers, Imaginators: Pirate Hat");
    figures::SetHatFor(eruptor.stats, "trapteam", 249);
    EXPECT(launcher_ui::HatsText(eruptor) == "Trap Team, SuperChargers, Imaginators: Ice Cream Hat");
    eruptor.stats = {};
    eruptor.stats.ssaHat = 6;
    EXPECT(launcher_ui::HatsText(eruptor) == "All games: Pirate Hat");
    eruptor.stats.superChargersHat = 10;
    EXPECT(launcher_ui::HatsText(eruptor) == "Spyro's Adventure, Giants, Swap Force, Trap Team: Pirate "
                                             "Hat\nSuperChargers, Imaginators: Tomb Buggy Skullcap");
    eruptor.stats = {};
    EXPECT(launcher_ui::HatsText(eruptor).empty() && launcher_ui::HatText(0) == "no hat" &&
           launcher_ui::HatText(47) == "hat 47");
    i18n::SetLanguage("fr");
    EXPECT(launcher_ui::HatText(249) == "Chapeau glacé" && launcher_ui::HatText(266) == "Tomb Buggy Skullcap");
    eruptor.stats.swapForceHat = 249;
    EXPECT(launcher_ui::HatsText(eruptor) == "Trap Team, SuperChargers, Imaginators\u00a0: Chapeau glacé");
    i18n::SetLanguage("en");

    EXPECT(GameUpdateSummary({}) == "Arkeyan Launcher is up to date.");
    EXPECT(GameUpdateSummary({ "Skylanders: Giants" }) ==
           "Arkeyan Launcher is up to date. An update is available for Skylanders: Giants.");
    EXPECT(GameUpdateSummary({ "Skylanders: Giants", "Skylanders: Swap Force" }) ==
           "Arkeyan Launcher is up to date. 2 game updates available.");
    i18n::SetLanguage("fr");
    EXPECT(GameUpdateSummary({ "Skylanders: Giants" }) ==
           "Arkeyan Launcher est à jour. Une mise à jour est disponible pour Skylanders: Giants.");
    EXPECT(GameUpdateSummary({ "Skylanders: Giants", "Skylanders: Swap Force" }) ==
           "Arkeyan Launcher est à jour. 2 mises à jour de jeux disponibles.");
    i18n::SetLanguage("en");

    // The ring round a figure's picture: its base's colour, by the game it came with; none for an item.
    {
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        const auto& toys = catalogue.Toys();
        auto first = [&](const char* game, collection::Category category) {
            auto toy = std::find_if(toys.begin(), toys.end(),
                [&](const collection::Toy& t) { return t.game == game && t.category == category; });
            EXPECT(toy != toys.end());
            return &*toy;
        };
        const collection::Toy* spyro = first("ssa", collection::Category::Core);
        EXPECT(catalogue.BaseColor(*spyro, 0) == 0x3DBE5A);
        EXPECT(catalogue.BaseColor(*spyro, 0x1801) == 0xF08A24); // a Series 2 repose came with Giants
        EXPECT(catalogue.BaseColor(*first("swapforce", collection::Category::SwapTop), 0) == 0x2F8FE8);
        EXPECT(catalogue.BaseColor(*first("trapteam", collection::Category::Mini), 0) == 0xE0383E);
        EXPECT(catalogue.BaseColor(*first("superchargers", collection::Category::SuperCharger), 0) == 0x9AA3AE);
        EXPECT(catalogue.BaseColor(*first("imaginators", collection::Category::Sensei), 0) == 0xE8B923);
        EXPECT(catalogue.BaseColor(*first("ssa", collection::Category::MagicItem), 0) == 0x3DBE5A);
        EXPECT(catalogue.BaseColor(*first("trapteam", collection::Category::Trap), 0) == 0xE0383E);
        for (const collection::Toy& toy : catalogue.Toys())
            EXPECT(catalogue.BaseColor(toy, 0) != 0); // vehicles, crystals, adventure pieces, trophies too
        // The ring goes over a picture filling its edge (a tile), behind a cut-out figure (DrawIcon).
        collection::Image tile{ 64, 64, std::vector<uint32_t>(64 * 64, 0xFF336699u) }, figure = tile;
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++)
                if (x < 24 || x >= 40)
                    figure.rgba[size_t(y) * 64 + x] = 0;
        EXPECT(collection::FillsEdge(tile) && collection::FillsEdge(collection::RoundTile(tile)));
        EXPECT(!collection::FillsEdge(figure));
    }
    // A card's level line: the category title first, each piece in the launcher's language.
    {
        const auto& toys = collection::Catalogue::Get().Toys();
        auto giant = std::find_if(toys.begin(), toys.end(),
            [](const collection::Toy& toy) { return toy.category == collection::Category::Giant; });
        auto crystal = std::find_if(toys.begin(), toys.end(),
            [](const collection::Toy& toy) { return toy.category == collection::Category::CreationCrystal; });
        EXPECT(giant != toys.end() && crystal != toys.end());
        collection::Figure figure;
        figure.toy = &*giant;
        figure.type = giant->type;
        figure.state = figures::AreaState::Valid;
        figure.level = 15;
        collection::Figure made;
        made.toy = &*crystal;
        made.type = crystal->type;
        made.state = figures::AreaState::Valid;
        made.level = 14;
        made.battleClass = 4; // Ninja
        made.missingSignature = true;
        EXPECT(launcher_ui::LevelLabel(figure, "giants") == "Giant \xC2\xB7 Level 15");
        // The gold line under it: a Skylander's and a made crystal's; none for a new or unreadable one.
        figure.stats.gold = 1200;
        made.stats.gold = 0;
        EXPECT(launcher_ui::GoldLabel(figure) == "1,200 gold");
        EXPECT(launcher_ui::GoldLabel(made) == "0 gold");
        figure.state = figures::AreaState::Blank;
        EXPECT(launcher_ui::GoldLabel(figure).empty());
        figure.state = figures::AreaState::Valid;
        i18n::SetLanguage("fr");
        EXPECT(launcher_ui::LevelLabel(figure, "giants") == "G\xC3\xA9"
                                                            "ant \xC2\xB7 Niveau 15");
        EXPECT(launcher_ui::LevelLabel(made, "imaginators") == "Ninja \xC2\xB7 Niveau 14");
        EXPECT(launcher_ui::SignatureLabel(made) == "aucune (un vrai jeu le refuserait)");
        i18n::SetLanguage("en");
        // The signature row: every Imaginators toy has one, other toys none.
        EXPECT(launcher_ui::SignatureLabel(made) == "none (a real game would refuse it)");
        made.missingSignature = false;
        EXPECT(launcher_ui::SignatureLabel(made) == "factory" && launcher_ui::SignatureLabel(figure).empty());
    }

    using launcher_ui::Trimmed;
    EXPECT(Trimmed("   ").empty() && Trimmed("").empty() && Trimmed("\t Splash's  ") == "Splash's" &&
           Trimmed("A b") == "A b");

    // Heroic Challenges (#576): a count, the first that many done, as the Toy Box sets them; Save keeps them.
    EXPECT(launcher_ui::HeroicChallengeBits(0) == 0 && launcher_ui::HeroicChallengeBits(3) == 0x7 &&
           launcher_ui::HeroicChallengeBits(32) == 0xFFFFFFFFu && launcher_ui::HeroicChallengeBits(40) == 0xFFFFFFFFu);
    edited = base;
    edited.heroicChallenges = launcher_ui::HeroicChallengeBits(5);
    now.heroicChallenges = 0x1;
    EXPECT(MergeEditedStats(now, base, edited, "Splash", "Splash").heroicChallenges == 0x1F);
    edited = base;
    edited.gold = 9;
    EXPECT(MergeEditedStats(now, base, edited, "Splash", "Splash").heroicChallenges == 0x1); // the game's stay

    // Heroic challenges only for a toy Spyro's Adventure or Giants reads: Gill Grunt yes, a Trap Master no.
    {
        EXPECT(launcher_ui::HasHeroicChallenges(14));
        const collection::Toy* trapMaster = nullptr;
        for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
            if (toy.category == collection::Category::TrapMaster && trapMaster == nullptr)
                trapMaster = &toy;
        EXPECT(trapMaster != nullptr && !launcher_ui::HasHeroicChallenges(trapMaster->type));
    }

    // Add a figure's search (#576): the shelf's smart search on the catalogue's toys and their versions.
    {
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        auto found = [&](const std::string& query, auto check) {
            int hits = 0;
            bool all = true;
            for (const collection::Toy& toy : catalogue.Toys())
                if (launcher_ui::AddSearchHit(toy, query, "giants") >= 0)
                {
                    hits++;
                    all = all && check(toy);
                }
            return hits > 0 && all;
        };
        const auto any = [](const collection::Toy&) { return true; };
        EXPECT(found("feu", [](const collection::Toy& toy) { return toy.element == collection::Element::Fire; }));
        EXPECT(found("giant", any) && found("geant", any) && found("giatns", any)); // the type, the game, a typo
        EXPECT(!found("level 10", any) && !found("niveau 10", any)); // a toy to make has no level yet
        const collection::Toy* gill = catalogue.Find(14);
        EXPECT(gill != nullptr && launcher_ui::AddSearchHit(*gill, "gill", "ssa") == 0 &&
               launcher_ui::AddSearchHit(*gill, "fire", "ssa") < 0);
        // A word only a version has picks that version.
        bool version = false;
        for (const collection::Toy& toy : catalogue.Toys())
            if (const int hit = launcher_ui::AddSearchHit(toy, "legendary", "ssa"); hit > 0)
                version = version || toy.variants[size_t(hit - 1)].kind == collection::VariantKind::Legendary;
        EXPECT(version);
    }
    printf("Edit stats and names: merge and trim checked\n");
}

int ShellChecks(const std::filesystem::path& scratch); // tests/shell_test.cpp
void MakeKitRelease(const std::filesystem::path& folder, const std::vector<std::string>& tags,
    const std::filesystem::path& kitFolder, const std::string& gamesLine = {}); // tests/shell_test.cpp
int SettingsChecks(const std::filesystem::path& scratch); // tests/settings_test.cpp
int I18nChecks(); // tests/i18n_test.cpp
int UninstallChecks(const std::filesystem::path& scratch); // tests/uninstall_test.cpp
int TextFitChecks(); // tests/text_fit_test.cpp
int SeatRowsChecks(); // tests/seat_rows_test.cpp
int NameRowChecks(); // tests/name_row_test.cpp
int PadKeyChecks(); // tests/pad_key_test.cpp
int UiRenderChecks(const std::filesystem::path& scratch); // tests/ui_render_test.cpp
int NavigationChecks(); // tests/navigation_test.cpp
int PadInputChecks(); // tests/pad_input_test.cpp
int AccentChecks(const std::filesystem::path& scratch); // tests/accent_test.cpp, in a process of its own
int AccentChecksInChild(const char* executable, const std::filesystem::path& scratch);
int MusicChecks(const std::filesystem::path& scratch); // tests/music_test.cpp
int ProfilesChecks(const std::filesystem::path& scratch); // tests/profiles_test.cpp
int OnlineUiChecks(const std::filesystem::path& scratch);
int OnlineChecks(const std::filesystem::path& scratch); // tests/online_test.cpp
int CopyChecks(const std::filesystem::path& scratch, const std::string& ssaIso,
    const std::string& giantsIso); // tests/copy_test.cpp
int PortableChecks(const std::filesystem::path& scratch); // tests/portable_test.cpp
int SaveTransferChecks(const std::filesystem::path& scratch); // tests/save_transfer_test.cpp
int VfsChecks(const std::filesystem::path& scratch); // tests/vfs_test.cpp
int DiscCheckChecks(const std::filesystem::path& scratch); // tests/disc_check_test.cpp
int RunEditionFileTests(); // tests/edition_file_test.cpp
int LevelNameChecks(const std::filesystem::path& root);
int ChestsChecks(const std::filesystem::path& scratch); // tests/chests_test.cpp
int LevelNameDiscChecks();
int LuxImageChecks(); // tests/lux_images_test.cpp
int SingleInstanceChecks(const std::filesystem::path& scratch); // tests/single_instance_test.cpp
int BuildRoomChecks(const std::filesystem::path& scratch); // tests/build_room_test.cpp
int ShaderPrepareChecks(const std::filesystem::path& scratch); // tests/shader_prepare_test.cpp
int ToyboxLinkChecks(const std::filesystem::path& scratch); // tests/toybox_link_test.cpp
int ExportPortableTool(int argc, char** argv); // tests/portable_test.cpp

// The launcher window switching games in place (App::TestSwitchScript, in an offscreen window): both discs checked, a
// build of each made by the fake kit, the state of each kept across switches, PLAY returning the shown game's runtime.
static void ChannelSwitchChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::absolute(scratch / "channel-switch");
    fs::create_directories(root);
    auto put = [](const fs::path& file, const std::string& text) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    };
    auto read = [](const fs::path& file) {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    auto set = [](const char* key, const std::string& value) { TestSetEnv(key, value.c_str()); };
    set("ARKEYAN_DATA", (root / "data").string());
    set("ARKEYAN_LAUNCHER_DATA", (root / "launcher").string());
    set("ARKEYAN_SAVE_DIR", (root / "saves").string());
    set("ARKEYAN_COLLECTION", (root / "collection").string());
    set("ARKEYAN_SETTINGS", (root / "settings.ini").string());
    set("ARKEYAN_LAUNCHER_INI", (root / "launcher.ini").string());
    set("ARKEYAN_LOG", (root / "game.log").string());
    set("SDL_VIDEO_DRIVER", "offscreen");
    set("SDL_AUDIO_DRIVER", "disk");
    set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
    set("ARKEYAN_LAUNCHER_LANGUAGE", "en");
    i18n::SetLanguage("en");

    struct Choice
    {
        const char* running;
        const char* tag;
        bool betas;
        bool offer;
        bool downgrade;
    };
    const Choice choices[] = {
        { "0.9.7", "v0.9.7", false, false, false },
        { "0.9.8", "v0.9.7", false, false, false },
        { "0.9.7", "v0.9.8", false, true, false },
        { "0.9.8b1", "v0.9.7", false, true, true },
        { "0.9.8b1", "v0.9.8", false, true, false },
        { "0.9.7", "v0.9.8b1", true, true, false },
        { "0.9.8b1", "v0.9.8b2", true, true, false },
        { "0.9.8b1", "v0.9.8", true, true, false },
        { "0.9.8b2", "v0.9.8b1", true, false, false },
        { "0.9.8b1", "v0.9.8b1", true, false, false },
        { "0.9.8b1", "v0.9.8b2", false, false, false },
        { "0.9.7", "unknown", false, false, false },
    };
    for (const Choice& choice : choices)
    {
        ReleaseInfo release;
        release.tag = choice.tag;
        release.prerelease = IsBetaVersion(choice.tag);
        const bool offer = OfferLauncherRelease(release, choice.running, choice.betas);
        EXPECT(offer == choice.offer);
        EXPECT((offer && IsNewer(choice.running, choice.tag)) == choice.downgrade);
    }
    EXPECT(GameNeedsRebuild("0.8.0", "0.8.1"));
    EXPECT(GameNeedsRebuild("0.8.1", "0.8.0"));
    EXPECT(GameNeedsRebuild("0.8.0", ""));
    EXPECT(!GameNeedsRebuild("0.8.0", "0.8.0") && !GameNeedsRebuild("", "0.8.0"));
    {
        // A kit the launcher never replaces (Android's, in its APK) offers only what it builds: no rebuild loop.
        std::vector<GameUpdate> offered{ { "giants", "0.8.1", "v1.0.0" }, { "ssa", "0.9.0", "v1.0.0" } };
        OfferKitVersions(offered, { { "giants", "0.8.0" } });
        EXPECT(offered[0].version == "0.8.0" && offered[1].version.empty());
        EXPECT(!GameNeedsRebuild(offered[0].version, "0.8.0") && !GameNeedsRebuild(offered[1].version, "0.8.0"));
    }
    printf("Channel choice: final, test build and rebuild cases checked\n");

    const fs::path kits = DownloadedKitsFolder();
    for (const char* tag :
        { "v0.9.7", "v0.9.8b1", "v0.9.8b2", "v0.9.8b10", "v0.9.8", "v0.9.9", "unknown", ".download" })
        put(kits / tag / "kit.txt", "kept bytes");
    put(kits / "v99.0.0", "a file, not a kit folder");
    std::string error;
    EXPECT(PruneDownloadedKits(kits, "v0.9.8b2", error));
    for (const char* tag : { "v0.9.7", "v0.9.8b1", "v0.9.8b2", "unknown", ".download" })
        EXPECT(read(kits / tag / "kit.txt") == "kept bytes");
    for (const char* tag : { "v0.9.8b10", "v0.9.8", "v0.9.9" })
        EXPECT(!fs::exists(kits / tag));
    EXPECT(fs::is_regular_file(kits / "v99.0.0"));
    EXPECT(PruneDownloadedKits(kits, "v0.9.7", error));
    EXPECT(!fs::exists(kits / "v0.9.8b1") && !fs::exists(kits / "v0.9.8b2"));
    EXPECT(read(kits / "v0.9.7" / "kit.txt") == "kept bytes");
    EXPECT(PruneDownloadedKits(root / "missing", "v0.9.7", error));
    // Wine lists a file as a missing folder, which prunes nothing and succeeds (TestUnderWine).
    EXPECT(TestUnderWine() || (!PruneDownloadedKits(kits / "v99.0.0", "v0.9.7", error) && !error.empty()));
    printf("Kit pruning: only newer tag folders removed\n");
    for (const char* tag : { "v0.9.7", "v0.9.8b1" })
    {
        fs::remove_all(kits / tag);
        fs::copy(LAUNCHER_FAKE_KIT, kits / tag, fs::copy_options::recursive);
        put(kits / tag / "kit.txt", "version=" + std::string(tag).substr(1) + "\ngames=ssa,giants\n");
    }
    const auto selected = FindInstallKit({}, "ssa", "v0.9.7");
    EXPECT(selected && selected->tag == "v0.9.7");
    EXPECT(FindInstallKit({}, "ssa")->tag == "v0.9.8b1");
    EXPECT(fs::exists(kits / "v0.9.8b1"));

    const std::vector<std::pair<fs::path, std::string>> originals = {
        { root / "saves" / "slot" / "GLOBAL.DAT", std::string("save\0bytes", 10) },
        { root / "collection" / "figure.sky", "figure bytes" },
        { root / "collection" / "collection.json", "{}" },
        { root / "launcher" / "SSA" / "saves" / "GLOBAL.DAT", "another save" },
        { root / "launcher" / "SSA" / "achievements.txt", "progress" },
        { root / "launcher" / "SSA" / "playtime.txt", "play time" },
        { root / "data" / "Giants" / "achievements.txt", "other progress" },
        { root / "data" / "profiles" / "other" / "Collection" / "figure.sky", "other figure" },
        { root / "data" / "profiles" / "other" / "Giants" / "saves" / "save.dat", "other save" },
    };
    for (const auto& [file, text] : originals)
        put(file, text);
    const auto paths = DowngradeDataPaths();
    const std::string suffix = "-before-0.9.7-20261115-120000";
    EXPECT(CopyDowngradeData(paths, "0.9.7", error, "20261115-120000"));
    EXPECT(read(root / ("saves" + suffix) / "slot" / "GLOBAL.DAT") == originals[0].second);
    EXPECT(read(root / ("collection" + suffix) / "figure.sky") == "figure bytes");
    EXPECT(read(root / ("collection" + suffix) / "collection.json") == "{}");
    EXPECT(read(root / "launcher" / "SSA" / ("saves" + suffix) / "GLOBAL.DAT") == "another save");
    EXPECT(read(root / "launcher" / "SSA" / ("achievements.txt" + suffix) / "achievements.txt") == "progress");
    EXPECT(read(root / "launcher" / "SSA" / ("playtime.txt" + suffix) / "playtime.txt") == "play time");
    EXPECT(read(root / "data" / "Giants" / ("achievements.txt" + suffix) / "achievements.txt") == "other progress");
    EXPECT(read(root / "data" / ("profiles" + suffix) / "other" / "Collection" / "figure.sky") == "other figure");
    EXPECT(read(root / "data" / ("profiles" + suffix) / "other" / "Giants" / "saves" / "save.dat") == "other save");
    EXPECT(!CopyDowngradeData(paths, "0.9.7", error, "20261115-120000") && !error.empty());
    EXPECT(!CopyDowngradeData(paths, "../0.9.7", error, "20261115-120001"));
    for (const auto& [file, text] : originals)
        EXPECT(read(file) == text);
    printf("Downgrade copy: saves, figures, progress and profiles copied; originals unchanged; collision refused\n");

    // The manager and the dialog use the running test build, with an older final served locally.
    if (IsBetaVersion(LauncherVersion()))
    {
        const fs::path release = root / "release";
        put(release / "latest.json", R"({"tag_name":"v0.9.7","prerelease":false,"body":"Final release","assets":[]})");
        set("ARKEYAN_LAUNCHER_UPDATE_URL", TestFileUrl(release / "latest.json"));
        UpdateManager manager;
        manager.Check({});
        while (manager.Busy())
            SDL_Delay(10);
        EXPECT(manager.Snapshot().launcherNewer && manager.Snapshot().downgrade);
        auto datedCopies = [&] {
            std::set<fs::path> copies;
            for (const auto& entry : fs::recursive_directory_iterator(root))
                if (entry.path().filename().string().find("-before-") != std::string::npos)
                    copies.insert(entry.path());
            return copies;
        };
        const auto beforeCancel = datedCopies();
        set("ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string());
        set("ARKEYAN_LAUNCHER_TEST_UPDATE", "downgrade");
        {
            LauncherConfig config;
            config["update"]["betas"] = "0";
            launcher_ui::App app(*FindGame("ssa"), (root / "launcher.ini").string(), config);
            app.Run();
            EXPECT(app.TestFailures() == 0);
        }
        EXPECT(fs::exists(root / "shots" / "channel-downgrade-dialog.png"));
        EXPECT(datedCopies() == beforeCancel);
        TestUnsetEnv("ARKEYAN_LAUNCHER_TEST_UPDATE");
        TestUnsetEnv("ARKEYAN_LAUNCHER_SHOTS");
        // Block the copy destination, including the next minute so a clock tick cannot make the test pass by chance.
        const std::time_t now = std::time(nullptr);
        for (int seconds = -1; seconds <= 60; seconds++)
        {
            const std::time_t time = now + seconds;
            char stamp[32];
            std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&time));
            put(root / ("collection-before-0.9.7-" + std::string(stamp)), "keep the existing copy");
        }
        const auto blocked = datedCopies();
        manager.UpdateLauncher();
        while (manager.Busy())
            SDL_Delay(10);
        const auto state = manager.Snapshot();
        EXPECT(state.phase == UpdateManager::Phase::Failed);
        // A launcher replaced in place (the Windows test binary) downloads first: the empty release fails before any copy.
        if (LauncherSelf().empty())
            EXPECT(state.error == "Couldn't copy saves and figures");
        else
            EXPECT(!state.error.empty() && state.error != "Couldn't copy saves and figures");
        EXPECT(datedCopies() == blocked);
        EXPECT(!state.restartNeeded && state.note.empty());
        EXPECT(fs::exists(kits / "v0.9.8b1" / "kit.txt"));
        for (const auto& [file, text] : originals)
            EXPECT(read(file) == text);
        printf("Downgrade manager: a failed copy or download cancels the update; dialog screenshot saved\n");
        TestUnsetEnv("ARKEYAN_LAUNCHER_UPDATE_URL");
    }
}

static void SwitchChecks(const std::filesystem::path& scratch, const std::string& ssaIso, const std::string& giantsIso)
{
    auto set = [](const char* name, const std::string& value) {
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value.c_str(), true);
    };
    std::filesystem::create_directories(scratch / "shots");
    set("SDL_VIDEO_DRIVER", "offscreen");
    set("SDL_AUDIO_DRIVER", "dummy");
    set("ARKEYAN_DATA", (scratch / "data").string());
    set("ARKEYAN_LAUNCHER_DATA", (scratch / "launcher_data").string());
    set("ARKEYAN_COLLECTION", (scratch / "collection").string());
    set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
    set("FAKE_ARKEYAN_BUILDER_DELAY", "0.01"); // long enough that Giants is still building when SSA is shown again
    set("ARKEYAN_LAUNCHER_SHOTS", (scratch / "shots").string());
    set("ARKEYAN_LAUNCHER_TEST_SWITCH", "1");
    std::string ini = (scratch / "switch.ini").string();
    set("ARKEYAN_LAUNCHER_INI", ini);
    LauncherConfig config;
    config["launcher"]["kit"] = LAUNCHER_FAKE_KIT;
    config["ssa"]["iso"] = ssaIso;
    config["giants"]["iso"] = giantsIso;
    config["launcher"]["game_music"] =
        "0"; // a menu theme fading out holds PLAY for a moment: the script checks it at once
    launcher_ui::App app(*FindGame("ssa"), ini, config);
    std::string chosen = app.Run();
    EXPECT(app.TestFailures() == 0);
    EXPECT(&app.ChosenGame() == FindGame("giants") && chosen == giantsIso); // the last PLAY of the script
    EXPECT(config["launcher"]["game"] == "giants"); // remembered for the next start
    EXPECT(config["ssa"]["iso"] == ssaIso && config["giants"]["iso"] == giantsIso);
    SetActiveGame("ssa");
}

// Installs beside each other (App::TestTasksScript), with the fake kit and no disc; the script ends with two of them running.
static void TasksChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::absolute(scratch / "tasks");
    fs::remove_all(root);
    fs::create_directories(root / "shots");
    const std::pair<const char*, std::string> variables[] = { { "SDL_VIDEO_DRIVER", "offscreen" },
        { "SDL_AUDIO_DRIVER", "dummy" }, { "ARKEYAN_DATA", (root / "data").string() },
        { "ARKEYAN_LAUNCHER_DATA", (root / "launcher").string() },
        { "ARKEYAN_COLLECTION", (root / "collection").string() },
        { "ARKEYAN_LAUNCHER_INI", (root / "launcher.ini").string() }, { "ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1" },
        { "ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string() }, { "ARKEYAN_LAUNCHER_TEST_TASKS", "1" } };
    for (const auto& [name, value] : variables)
        TestSetEnv(name, value.c_str());
    LauncherConfig config;
    config["launcher"]["kit"] = LAUNCHER_FAKE_KIT;
    config["launcher"]["game_music"] = "0";
    {
        launcher_ui::App app(*FindGame("ssa"), (root / "launcher.ini").string(), config);
        app.Run();
        EXPECT(app.TestFailures() == 0);
    }
    for (const char* game : { "install.tasks-ssa", "install.tasks-giants" })
    {
        const uint32_t pid = uint32_t(launcher_ui::SettingInt(config, game, "pid", 0));
        EXPECT(pid != 0 && !PlatformProcessAlive(pid));
        EXPECT(launcher_ui::SettingGet(config, game, "state") == "running"); // offered again at the next start
    }
    TestUnsetEnv("ARKEYAN_LAUNCHER_TEST_TASKS");
    TestUnsetEnv("ARKEYAN_LAUNCHER_SHOTS");
    TestUnsetEnv("FAKE_ARKEYAN_BUILDER_DELAY");
    SetActiveGame("ssa");
    printf("Tasks: installs waiting, together, stopped, failed and ended with the launcher\n");
}

// The sidebar's line for a game follows its state (App::TestSidebarScript, in an offscreen window): ready to install,
// installing, updating at 0, 50 and 100 %, ready, update available, failed, with a screenshot of each in <scratch>/sidebar-shots.
static void SidebarChecks(const std::filesystem::path& scratch, const std::string& ssaIso, const std::string& giantsIso)
{
    auto set = [](const char* name, const std::string& value) {
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value.c_str(), true);
    };
    std::filesystem::create_directories(scratch / "sidebar-shots");
    set("SDL_VIDEO_DRIVER", "offscreen");
    set("SDL_AUDIO_DRIVER", "dummy");
    set("ARKEYAN_DATA", (scratch / "sidebar-data").string());
    set("ARKEYAN_LAUNCHER_DATA", (scratch / "sidebar-launcher-data").string());
    set("ARKEYAN_COLLECTION", (scratch / "sidebar-collection").string());
    set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
    set("ARKEYAN_LAUNCHER_SHOTS", (scratch / "sidebar-shots").string());
    set("ARKEYAN_LAUNCHER_TEST_SIDEBAR", "1");
    std::string ini = (scratch / "sidebar.ini").string();
    set("ARKEYAN_LAUNCHER_INI", ini);
    LauncherConfig config;
    config["launcher"]["kit"] = LAUNCHER_FAKE_KIT;
    config["ssa"]["iso"] = ssaIso;
    config["giants"]["iso"] = giantsIso;
    {
        launcher_ui::App app(*FindGame("ssa"), ini, config);
        app.Run();
        EXPECT(app.TestFailures() == 0);
    }
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_TEST_SIDEBAR");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_HOLD");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
    SetActiveGame("ssa");
}

// The kit follows the launcher (App::TestKitScript, in an offscreen window): an old kit next to the launcher is replaced by the one
// of the launcher's own release before INSTALL builds anything; a kit that does not build Giants is replaced before Giants' INSTALL;
// and at start, or right after a self-update, the old kit is fetched on its own. The release is a fake one (a file:// URL), its kit
// the fake kit under another build; the kit "next to the launcher" is a copy of it with an older kit.txt.
// What an install wrote, for the file check: the runtime (or its whole .app) and the files next to it, nothing of the
// player's (saves, settings, logs); a runtime outside the game's folder gives no list.
static void InstalledFilesChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    const fs::path game = scratch / "installed-files";
    fs::remove_all(game);
    auto put = [&](const char* path) {
        fs::create_directories((game / path).parent_path());
        std::ofstream(game / path) << path;
    };
    for (const char* path : { "Game.app/Contents/MacOS/Game", "Game.app/Contents/Info.plist",
             "Game.app/Contents/Resources/fonts/a.ttf", "game_icon.png", "fonts/b.ttf", "THIRD_PARTY_NOTICES.md",
             "settings.ini", "saves/slot1.sav", "Arkeyan.log", "Other" })
        put(path);
    std::vector<std::string> files = InstalledGameFiles(game, game / "Game.app" / "Contents" / "MacOS" / "Game");
    EXPECT((files == std::vector<std::string>{ "Game.app/Contents/Info.plist", "Game.app/Contents/MacOS/Game",
                         "Game.app/Contents/Resources/fonts/a.ttf", "THIRD_PARTY_NOTICES.md", "fonts/b.ttf",
                         "game_icon.png" }));
    files = InstalledGameFiles(game, game / "Other");
    EXPECT(files.size() == 4 && files[0] == "Other");
    EXPECT(InstalledGameFiles(game, scratch / "elsewhere" / "Game").empty());
    std::string error;
    EXPECT(WriteInstalledGameList(game, game / "Other", error) && CheckFolder({ "ssa", game }).problems.empty());
    fs::remove(game / "fonts" / "b.ttf");
    std::ofstream(game / "settings.ini") << "changed by the player";
    std::vector<filelist::Problem> problems = CheckFolder({ "ssa", game }).problems;
    EXPECT(problems.size() == 1 && problems[0].path == "fonts/b.ttf" &&
           problems[0].kind == filelist::Problem::Kind::Missing);
    fs::remove_all(game);
}

static void KitFlowChecks(const std::filesystem::path& scratch, const std::string& ssaIso, const std::string& giantsIso)
{
    InstalledFilesChecks(scratch);
    auto set = [](const char* name, const std::string& value) {
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value.c_str(), true);
    };
    namespace fs = std::filesystem;
    fs::path newKit = scratch / "kitflow" / "kit-new";
    fs::remove_all(scratch / "kitflow");
    fs::create_directories(newKit.parent_path());
    fs::copy(LAUNCHER_FAKE_KIT, newKit, fs::copy_options::recursive);
    SemVer next = ParseSemVer(LauncherVersion());
    std::string nextTag =
        "v" + std::to_string(next.major) + "." + std::to_string(next.minor) + "." + std::to_string(next.patch + 1);
    std::string nextVersion = nextTag.substr(1);
    std::ofstream(newKit / "kit.txt")
        << "version=0.5.0\nbuild=kit-new\ngames=ssa,giants\ngame_version.ssa=0.9.0\ngame_version.giants=0.8.0\n";
    MakeKitRelease(scratch / "kitflow" / "release", { "v" + LauncherVersion(), nextTag }, newKit);
    // A release that bumps Giants only: its kit says Giants 0.8.1, its notes say so, and Spyro's Adventure stays at 0.9.0.
    fs::path newerKit = scratch / "kitflow" / "kit-newer";
    fs::copy(LAUNCHER_FAKE_KIT, newerKit, fs::copy_options::recursive);
    std::ofstream(newerKit / "kit.txt")
        << "version=" << nextVersion
        << "\nbuild=kit-new\ngames=ssa,giants\ngame_version.ssa=0.9.0\ngame_version.giants=0.8.1\n";
    MakeKitRelease(scratch / "kitflow" / "release-updates", { nextTag }, newerKit, "ssa=0.9.0 giants=0.8.1");
    // The file check: the launcher's own release carries a whole kit with its list; the one at hand lost a listed file.
    auto listKit = [](const fs::path& kit, const std::string& kitText) {
        std::ofstream(kit / "kit.txt") << kitText;
        std::ofstream(kit / "README.txt") << "The game tools.\n";
        std::vector<std::string> files;
        for (const auto& entry : fs::directory_iterator(kit))
            if (entry.is_regular_file() && entry.path().filename() != filelist::ListName)
                files.push_back(entry.path().filename().string());
        std::string error;
        EXPECT(filelist::Write(kit, files, error));
        fs::remove(kit / filelist::VerifiedName); // a record of this machine's file times is no part of a kit
    };
    fs::path repairedKit = scratch / "kitflow" / "kit-repaired";
    fs::copy(LAUNCHER_FAKE_KIT, repairedKit, fs::copy_options::recursive);
    const std::string ownKitText =
        "version=" + LauncherVersion() + "\nbuild=kit-repaired\ngames=ssa,giants\ngame_version.ssa=0.9.0\n";
    listKit(repairedKit, ownKitText);
    MakeKitRelease(scratch / "kitflow" / "release-integrity", { "v" + LauncherVersion() }, repairedKit);

    struct Case
    {
        const char* mode;
        const char* kitText;
    };
    const Case cases[] = {
        { "old", "version=0.3.1\nbuild=old\n" }, // a kit from before this launcher: SSA only
        { "giants", "version=9.0.0\nbuild=old\ngames=ssa\n" }, // recent enough, but it cannot build Giants
        // The kit at hand is the launcher's own release, with Spyro's Adventure 0.9.0 and Giants 0.8.0: both games are built from it.
        { "updates", nullptr },
        { "offline", nullptr },
        { "integrity", nullptr },
    };
    for (const Case& test : cases)
    {
        if ((std::string_view(test.mode) == "giants" || std::string_view(test.mode) == "updates") && giantsIso.empty())
            continue;
        fs::path root = scratch / "kitflow" / test.mode;
        fs::create_directories(root / "shots");
        fs::create_directories(root / "base");
        fs::copy(LAUNCHER_FAKE_KIT, root / "base" / "ssa-kit-test", fs::copy_options::recursive);
        std::ofstream(root / "base" / "ssa-kit-test" / "kit.txt")
            << (test.kitText != nullptr
                       ? std::string(test.kitText)
                       : "version=" + LauncherVersion() +
                             "\nbuild=at-hand\ngames=ssa,giants\ngame_version.ssa=0.9.0\ngame_version.giants=0.8.0\n");
        const bool integrity = std::string_view(test.mode) == "integrity";
        if (integrity) // a kit of the launcher's release, with its list, that an antivirus took the builder from
        {
            listKit(root / "base" / "ssa-kit-test",
                "version=" + LauncherVersion() + "\nbuild=at-hand\ngames=ssa,giants\ngame_version.ssa=0.9.0\n");
            for (const auto& entry : fs::directory_iterator(root / "base" / "ssa-kit-test"))
                if (entry.path().filename().string().starts_with("Arkeyan-Builder"))
                    fs::remove(entry.path());
        }
        set("SDL_VIDEO_DRIVER", "offscreen");
        set("SDL_AUDIO_DRIVER", "dummy");
        set("ARKEYAN_DATA", (root / "data").string());
        set("ARKEYAN_LAUNCHER_DATA", (root / "launcher_data").string());
        set("ARKEYAN_COLLECTION", (root / "collection").string());
        set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
        set("ARKEYAN_LAUNCHER_BASE_PATH", (root / "base").string());
        bool updates = std::string_view(test.mode) == "updates", offline = std::string_view(test.mode) == "offline";
        set("ARKEYAN_LAUNCHER_UPDATE_URL", TestFileUrl(scratch / "kitflow" /
                                                       (updates        ? "release-updates"
                                                           : offline   ? "no-release"
                                                           : integrity ? "release-integrity"
                                                                       : "release") /
                                                       "latest.json"));
        set("FAKE_ARKEYAN_BUILDER_DELAY", "0.01");
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_FAIL");
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_KIT");
        set("ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string());
        set("ARKEYAN_LAUNCHER_TEST_KIT", test.mode);
        std::string ini = (root / "kit.ini").string();
        set("ARKEYAN_LAUNCHER_INI", ini);
        LauncherConfig config;
        config["ssa"]["iso"] = ssaIso;
        config["giants"]["iso"] = giantsIso;
        {
            launcher_ui::App app(*FindGame("ssa"), ini, config);
            app.Run();
            EXPECT(app.TestFailures() == 0);
        }
        // The old kit was never used: only the fetched one is in the data folder's kit/, the old one is untouched.
        EXPECT(fs::exists(root / "base" / "ssa-kit-test" / "kit.txt"));
        SetActiveGame("ssa");
    }
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_TEST_KIT");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_BASE_PATH");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_UPDATE_URL");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY");
}

// A child launcher of the tests starts without the run's settings, figures and migration source, under any of their names.
static constexpr char ClearedTestEnv[] = "env -u ARKEYAN_MIGRATE_FROM -u ARKEYAN_FIGURES -u ARKEYAN_SETTINGS -u "
                                         "SKY_MIGRATE_FROM -u SKY_FIGURES -u SKY_SETTINGS "
                                         "-u SSA_MIGRATE_FROM -u SSA_FIGURES -u SSA_SETTINGS ";

// recomplauncher.json asks for the files of every game here and plays each: a game added to the launcher alone would be
// missing from RecompLauncher.
static void RecompLauncherManifestChecks()
{
    std::ifstream in(LAUNCHER_SOURCE_DIR "/recomplauncher.json", std::ios::binary);
    collection::Json manifest;
    std::string error;
    EXPECT(collection::Json::Parse(std::string(std::istreambuf_iterator<char>(in), {}), manifest, error));
    auto holds = [](const collection::Json& list, const std::string& text) {
        return std::ranges::any_of(list.Items(), [&](const collection::Json& item) { return item.AsString() == text; });
    };
    const collection::Json& build = manifest["prepare"]["args"];
    EXPECT(manifest["games"].Items().size() == g_games.size());
    for (const GameInfo& game : g_games)
    {
        const std::string id = game.id;
        const auto& games = manifest["games"].Items();
        const auto entry = std::ranges::find_if(
            games, [&](const collection::Json& listed) { return holds(listed["args"], "--game=" + id); });
        EXPECT(entry != games.end());
        if (entry == games.end())
        {
            printf("  recomplauncher.json has no %s\n", game.id);
            continue;
        }
        const std::string disc = "--disc-" + id + "={input:" + id + "}";
        EXPECT(holds(build, disc) && holds((*entry)["args"], disc) && holds((*entry)["args"], "--play"));
        EXPECT(holds((*entry)["inputs"], id));
        EXPECT(holds((*entry)["saves"], "{data}/" + datadir::GameFolderName(id) + "/saves"));
        for (const auto& [row, wanted] :
            { std::pair("update-" + id, HasUpdate(game)), std::pair("languages-" + id, JapaneseOnly(game)) })
            EXPECT(holds((*entry)["inputs"], row) == wanted &&
                   holds(build, "--" + row + "={input:" + row + "}") == wanted);
    }
    // Its settings pass options the launcher knows, before the game's own (--play), and values the games take.
    auto offered = [](std::span<const launcher_ui::Choice> choices, const std::string& value) {
        return std::ranges::any_of(choices, [&](const launcher_ui::Choice& choice) { return value == choice.value; });
    };
    std::set<std::string> ids;
    for (const collection::Json& setting : manifest["settings"].Items())
        ids.insert(setting["id"].AsString());
    EXPECT((ids == std::set<std::string>{ "display", "frame-rate", "language", "opens", "resolution", "vsync" }));
    for (const collection::Json& setting : manifest["settings"].Items())
        for (const collection::Json& choice : setting["choices"].Items())
            for (const collection::Json& option : choice["args"].Items())
            {
                const std::string text = option.AsString();
                const char* argv[] = { "launcher", text.c_str(), "--play" };
                const LauncherArguments arguments = ParseLauncherArguments(3, argv);
                EXPECT(arguments.unknown.empty() && arguments.play == (text != "--no-play"));
                const std::string value = text.substr(text.find('=') + 1);
                if (text.starts_with("--language="))
                    EXPECT(arguments.run.language == value && offered(launcher_ui::AllLanguageChoices, value));
                else if (text != "--no-play")
                    EXPECT(arguments.run.options == std::vector<std::string>{ text });
                if (text.starts_with("--scale="))
                    EXPECT(offered(launcher_ui::ScaleChoices, value));
            }
}

// What goes in the address of a prefilled issue, and what RecompLauncher gets after a crash: the report with its description
// at both ends, and the codes recomplauncher.json explains.
static void VerdictChecks()
{
    const std::string crash = "[version] a\n[level] one starts\nFault (signal 11 segv) at host address 0x60\n";
    const std::string report = logtext::Report(crash, "Game log", {}, {}, {}, 60 * 1024);
    const std::string shown = PlayReport(report);
    EXPECT(shown.starts_with("---- Arkeyan Crash Report ----\nDescription: Crash: signal 11 segv"));
    EXPECT(shown.find("\nDescription: Crash: signal 11 segv", report.size()) == report.size() && shown.back() == '\n');
    EXPECT(CrashExitCode(crash) == 70);
    EXPECT(CrashExitCode("[disc] ERROR: The game's files are missing\n") == 20);
    EXPECT(CrashExitCode("[gpu] no Vulkan device\n") == 21);
    std::ifstream in(LAUNCHER_SOURCE_DIR "/recomplauncher.json", std::ios::binary);
    collection::Json manifest;
    std::string error;
    EXPECT(collection::Json::Parse(std::string(std::istreambuf_iterator<char>(in), {}), manifest, error));
    for (const int code : playexit::Explained)
        EXPECT(!manifest["exit_codes"][std::to_string(code)].AsString().empty());
    EXPECT(manifest["exit_codes"]["70"].AsString().empty()); // any other crash: RecompLauncher's own report
    EXPECT(DiscExitCode(GameSourceStatus::NotFound) == 20 && DiscExitCode(GameSourceStatus::WrongGame) == 20);
    EXPECT(DiscExitCode(GameSourceStatus::Damaged) == 23 && DiscExitCode(GameSourceStatus::Unreadable) == 23);

    const std::string summary = IssueSummary(
        "---- Arkeyan Crash Report ----\nDescription: a\n\n-- Crash --\nFault (signal 11) at 0x4\n[crash] registers: "
        "rax 1\n"
        "[crash] guest function: Draw\n\n-- System Details --\nOS: 203.0.113.5:80\nVersion: 32.0.16.2147\n\n"
        "-- Log: a --\n[18:05:28] [gpu/INFO]: fine\n[18:05:29] [gpu/ERROR]: refused\n"
        "[18:05:29] [netplay/ERROR]: peer 2001:db8::1\n\n-- launcher.ini --\nnot=this\n");
    EXPECT(summary == "Description: a\nFault (signal 11) at 0x4\n[crash] guest function: Draw\nOS: <address>:80\n"
                      "Version: 32.0.16.2147\n[18:05:29] [gpu/ERROR]: refused\n");
    EXPECT(IssueSummary("---- Arkeyan Report ----\nDescription: a\n" + std::string(9000, 'x') + "\n") ==
           "Description: a\n");
    EXPECT(IssueSummary("no summary\n").empty());
}

// RecompLauncher's setup step (docs/recomplauncher.md): the arguments, its progress lines, when a game counts as built, the
// kit it finds, and the step itself run as a child launcher on a file that is no disc (and, with a disc, a build with the fake
// kit, then a second run that finds it built). Scratch folders only.
static void PrepareChecks(const std::filesystem::path& scratch, const std::string& iso)
{
    namespace fs = std::filesystem;
    printf("RecompLauncher setup step:\n");
    const char* argv[] = { "ArkeyanLauncher", "--prepare", "--disc-ssa=/discs/my disc.iso", "--disc-racing=r.rvz",
        "--disc-digest", "x.iso", "--disc-giants", nullptr };
    const LauncherArguments arguments = ParseLauncherArguments(7, argv);
    EXPECT(arguments.prepare && arguments.discs.size() == 2 && arguments.discs[0].first == "ssa" &&
           arguments.discs[0].second == "/discs/my disc.iso" && arguments.discs[1].first == "racing");
    EXPECT(arguments.discDigest == "x.iso" && arguments.unknown.size() == 1); // "--disc-giants" with no '='
    const char* consent[] = { "ArkeyanLauncher", "--prepare", "--download-compiler", nullptr };
    EXPECT(ParseLauncherArguments(3, consent).downloadCompiler && !arguments.downloadCompiler);
    const char* added[] = { "ArkeyanLauncher", "--prepare", "--update-imaginators_wiiu=/wii u/update=16.wua",
        "--languages-ssa_wiiu=/discs/wii.rvz", nullptr };
    const LauncherArguments more = ParseLauncherArguments(4, added);
    EXPECT(more.unknown.empty() && more.discs.empty() && more.updates.size() == 1 && more.languages.size() == 1 &&
           more.updates[0].first == "imaginators_wiiu" && more.updates[0].second == "/wii u/update=16.wua" &&
           more.languages[0].first == "ssa_wiiu" && more.languages[0].second == "/discs/wii.rvz");
    RecompLauncherManifestChecks();
    VerdictChecks();
    EXPECT(PrepareNeedsCompilerConsent());
    EXPECT(PrepareProgressLine(0.5f, "Compiling\nthe game") == "progress 0.500 Compiling the game");
    EXPECT(PrepareProgressLine(1.5f, "x") == "progress 1.000 x" && PrepareProgressLine(-1, "x") == "progress 0.000 x");

    InstallKit kit;
    kit.version = "build-2";
    InstalledGame built{ "/games/SSA/Arkeyan", "build-1", "0.9.0" };
    EXPECT(!PrepareAlreadyBuilt(built, kit, "ssa")); // a kit with no game versions: another kit is another build
    kit.gameVersions["ssa"] = "0.9.0";
    EXPECT(PrepareAlreadyBuilt(built, kit, "ssa")); // the same game version, from a newer kit
    kit.gameVersions["ssa"] = "0.9.1";
    EXPECT(!PrepareAlreadyBuilt(built, kit, "ssa"));
    built.runtime.clear();
    kit.gameVersions["ssa"] = "0.9.0";
    EXPECT(!PrepareAlreadyBuilt(built, kit, "ssa")); // nothing built

    // The kit beside the launcher: under RecompLauncher it is the player's own (never downloaded over), and an unpacked
    // AppImage's sits in APPDIR, above usr/bin.
    const fs::path root = scratch / "prepare";
    fs::create_directories(root / "install" / "usr" / "bin");
    fs::create_directories(root / "empty");
    fs::copy(LAUNCHER_FAKE_KIT, root / "install" / "skylanders-kit-linux-x64", fs::copy_options::recursive);
    auto set = [](const char* name, const std::string& value) {
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value.c_str(), true);
    };
    auto unset = [](const char* name) { SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name); };
    set("ARKEYAN_LAUNCHER_DATA", (root / "empty").string());
    set("ARKEYAN_LAUNCHER_BASE_PATH", (root / "install").string());
    EXPECT(!ManagedByRecompLauncher());
    std::optional<InstallKit> found = FindInstallKit({}, "ssa");
    EXPECT(found && !found->chosen);
    set("RECOMPLAUNCHER", "1");
    EXPECT(ManagedByRecompLauncher());
    found = FindInstallKit({}, "ssa");
    EXPECT(found && found->chosen);
    set("ARKEYAN_LAUNCHER_BASE_PATH", (root / "install" / "usr" / "bin").string());
    EXPECT(!FindInstallKit({}, "ssa"));
    set("APPDIR", (root / "install").string());
    found = FindInstallKit({}, "ssa");
    EXPECT(found && found->chosen);
    unset("APPDIR");
    LauncherConfig gamesElsewhere;
    gamesElsewhere["launcher"]["games"] = (root / "elsewhere").string();
    EXPECT(ChosenGamesFolder(gamesElsewhere).empty()); // the games stay in RecompLauncher's data folder
    unset("RECOMPLAUNCHER");
    EXPECT(!ChosenGamesFolder(gamesElsewhere).empty());
    unset("ARKEYAN_LAUNCHER_BASE_PATH");
    unset("ARKEYAN_LAUNCHER_DATA");

#if !defined(__APPLE__) // its default data folder is the player's own, whatever the environment says
    // Its setup skipped: RecompLauncher's data folder, unless one was given or the player already has an Arkeyan folder.
    {
#if defined(_WIN32)
        const char* const homeName = "APPDATA";
#else
        const char* const homeName = "XDG_DATA_HOME";
#endif
        auto value = [](const char* name) {
            const char* text = getenv(name);
            return std::string(text != nullptr ? text : "");
        };
        const std::string dataBefore = value("ARKEYAN_DATA"), homeBefore = value(homeName),
                          theirs = (root / "recomplauncher").string();
        TestSetEnv("RECOMPLAUNCHER_DATA", theirs.c_str());
        TestSetEnv("ARKEYAN_DATA", "given");
        UseRecompLauncherData();
        EXPECT(value("ARKEYAN_DATA") == "given");
        TestUnsetEnv("ARKEYAN_DATA");
        TestSetEnv(homeName, (root / "with").string().c_str());
        fs::create_directories(root / "with" / "Arkeyan");
        UseRecompLauncherData();
        EXPECT(value("ARKEYAN_DATA").empty());
        TestSetEnv(homeName, (root / "without").string().c_str());
        UseRecompLauncherData();
        EXPECT(value("ARKEYAN_DATA") == theirs);
        TestUnsetEnv("RECOMPLAUNCHER_DATA");
        for (const auto& [name, before] : { std::pair("ARKEYAN_DATA", dataBefore), std::pair(homeName, homeBefore) })
            before.empty() ? TestUnsetEnv(name) : TestSetEnv(name, before.c_str());
    }
#endif

#if !defined(_WIN32)
    // The step itself, as RecompLauncher starts it: stdout read back, the exit code kept.
    auto prepare = [&](const std::string& name, const std::string& discs) {
        const fs::path out = root / (name + ".txt");
        const std::string command =
            std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy RECOMPLAUNCHER=1 HOME='" +
            (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() + "' ARKEYAN_LAUNCHER_DATA='" +
            (root / "data").string() + "' ARKEYAN_COLLECTION='" + (root / "collection").string() +
            "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() + "' ARKEYAN_LAUNCHER_INI='" +
            (root / "prepare.ini").string() + "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_KIT='" +
            LAUNCHER_FAKE_KIT + "' FAKE_ARKEYAN_BUILDER_DELAY=0 '" + LAUNCHER_TEST_EXE +
            "' --prepare --download-compiler " + discs + " > '" + out.string() + "' 2>/dev/null";
        const bool ok = TestRunShell(command);
        std::ifstream in(out);
        std::string line, last;
        while (std::getline(in, line))
            last = line;
        return std::make_pair(ok, last);
    };
    fs::create_directories(root / "home");
    std::ofstream(root / "junk.iso") << "not a disc";
    auto [junkOk, junkLast] = prepare("junk", "'--disc-ssa=" + (root / "junk.iso").string() + "'");
    EXPECT(!junkOk && junkLast.starts_with("wrong-input ssa "));
    auto [noneOk, noneLast] = prepare("none", "");
    EXPECT(!noneOk && !noneLast.empty());
    auto [notWiiUOk, notWiiULast] =
        prepare("notwiiu", "'--disc-ssa_wiiu=" + (root / "junk.iso").string() + "' --languages-ssa_wiiu=x");
    EXPECT(!notWiiUOk && notWiiULast.starts_with("wrong-input ssa_wiiu "));
    auto [noLanguagesOk, noLanguagesLast] = prepare("nolanguages", "--disc-ssa=x --languages-ssa=x");
    EXPECT(!noLanguagesOk && noLanguagesLast.starts_with("No game called \"ssa\" takes "));
    if (iso.empty() || CheckGameSource(iso, *FindGame("ssa")).status != GameSourceStatus::Ok)
        return; // the build needs Spyro's Adventure's disc
    auto [builtOk, builtLast] = prepare("build", "'--disc-ssa=" + iso + "'");
    EXPECT(builtOk && builtLast.starts_with("progress 1"));
    // The pictures are read here: the first PLAY starts the game at once.
    EXPECT(fs::exists(root / "data" / "SSA" / "launcher-cache" / "logo.png"));
    auto [againOk, againLast] = prepare("again", "'--disc-ssa=" + iso + "'");
    EXPECT(againOk && againLast == "progress 1 Already built");
#else
    (void)iso;
    printf("Prepare step: not run on Windows (its child launcher is started through a POSIX shell); macOS and Linux "
           "run it\n");
#endif
}

// The X on every seat of the collection page, in the offscreen window (App::TestSeatXScript): players, item and adventure seats,
// each emptied by the mouse on the X, by Delete and by the pad's X. It runs the launcher itself as a child process, because the
// collection's folder is fixed for a process by its first use, and the checks above have used theirs. Scratch folders only.
static void SeatXChecks(const std::filesystem::path& scratch)
{
    std::filesystem::path root = scratch / "seatx";
    std::filesystem::create_directories(root / "shots");
    std::filesystem::create_directories(root / "home");
    std::string command =
        std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
        (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() + "' ARKEYAN_LAUNCHER_DATA='" +
        (root / "launcher").string() + "' ARKEYAN_COLLECTION='" + (root / "collection").string() +
        "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() + "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() +
        "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" + (root / "shots").string() +
        "' ARKEYAN_LAUNCHER_TEST_SEATX=1 '" + LAUNCHER_TEST_EXE + "' > '" + (root / "out.txt").string() + "' 2>&1";
    EXPECT(TestRunShell(command));
    std::ifstream in(root / "out.txt");
    std::string line;
    int emptied = 0;
    while (std::getline(in, line))
    {
        if (line.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", line.c_str());
        EXPECT(line.find("FAIL") == std::string::npos);
        emptied += line.find("taken off") != std::string::npos;
    }
    EXPECT(emptied == 12); // 4 seats, 3 ways each
    printf("Seat X: %d of 12 tries emptied their seat\n", emptied);
}

// The pad's way through the launcher (App::TestNavScript): B to Home, B to the sidebar, down its rows (the other games, Coming
// later) to Collection, A, the search, a seat, a card on it, its sheet, back, then Settings and its next tab with RT, and Escape. Each
// step's page is checked by the script ("FAIL nav step"); every step's shot must be taken (a wrong row would open a file
// chooser and the run would stop). A child process, as SeatXChecks; scratch folders only.
static void NavChecks(const std::filesystem::path& scratch, const std::string& iso)
{
    std::filesystem::path root = scratch / "nav";
    std::filesystem::create_directories(root / "shots");
    std::filesystem::create_directories(root / "home");
    std::string quoted; // the disc's path in single quotes: its own quotes ("Spyro's Adventure") closed and escaped
    for (char c : iso)
        quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
    std::string command = std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
                          (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() +
                          "' ARKEYAN_LAUNCHER_DATA='" + (root / "launcher").string() + "' ARKEYAN_COLLECTION='" +
                          (root / "collection").string() + "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() +
                          "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() +
                          "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" + (root / "shots").string() +
                          "' ARKEYAN_LAUNCHER_TEST_DROP='" + quoted + "' ARKEYAN_LAUNCHER_TEST_NAV=1 '" +
                          LAUNCHER_TEST_EXE + "' > '" + (root / "out.txt").string() + "' 2>&1";
    EXPECT(TestRunShell(command));
    std::ifstream in(root / "out.txt");
    std::string line;
    int shots = 0;
    while (std::getline(in, line))
    {
        if (line.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", line.c_str());
        EXPECT(line.find("FAIL") == std::string::npos);
        shots += line.find("launcher: shot") != std::string::npos;
    }
    EXPECT(shots == 14);
    printf("Pad navigation: %d of 14 steps\n", shots);
}

// A phone's window (App::TestPhoneScript): no sidebar, Home a grid of the games with Settings and Collection under it,
// reached by touch and by the pad, a Back bar on the other pages; in portrait, in landscape, then the desktop's sidebar
// again at the usual size. A child process, as NavChecks; no disc; scratch folders only.
// `bare`: as RecompLauncher starts it on Android, the games and their pages alone.
static void PhoneChecks(const std::filesystem::path& scratch, bool bare = false)
{
    std::filesystem::path root = scratch / (bare ? "phone-bare" : "phone");
    std::filesystem::create_directories(root / "shots");
    std::filesystem::create_directories(root / "home");
    std::filesystem::create_directories(root / "card");
    std::string command = std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
                          (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() +
                          "' ARKEYAN_LAUNCHER_DATA='" + (root / "launcher").string() + "' ARKEYAN_COLLECTION='" +
                          (root / "collection").string() + "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() +
                          "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() + "' ARKEYAN_LOG='" +
                          (root / "game.log").string() +
                          "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" + (root / "shots").string() +
                          "' ARKEYAN_LAUNCHER_TEST_VOLUMES='" + (root / "card").string() + "\tSD card" +
                          "' ARKEYAN_LAUNCHER_TEST_PHONE=1 " + (bare ? "RECOMPLAUNCHER=1 '" : "'") + LAUNCHER_TEST_EXE +
                          "' > '" + (root / "out.txt").string() + "' 2>&1";
    EXPECT(TestRunShell(command));
    std::ifstream in(root / "out.txt");
    std::string line;
    int shots = 0;
    while (std::getline(in, line))
    {
        if (line.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", line.c_str());
        EXPECT(line.find("FAIL") == std::string::npos);
        shots += line.find("launcher: shot") != std::string::npos;
    }
    const int expected = bare ? 7 : 15;
    EXPECT(shots == expected);
    if (!bare)
        EXPECT(std::filesystem::is_directory(root / "card" / "Arkeyan")); // made when the card was chosen
    printf("%s: %d of %d shots\n", bare ? "Bare flow" : "Phone layout", shots, expected);
}

// Every page, tab and dialog walked with the pad (App::TestPadWalkScript, quick: until every control is reached): no control
// the D-pad can't reach, no move out of reading order, a legend on each, B one step back, LB / RB the main page before and after.
// Without a disc the game pages show their no-disc state. A child process, as NavChecks; scratch folders only.
bool WriteLoopingImage(const std::filesystem::path& file); // tests/vfs_test.cpp

// The launcher starting with a looping disc image registered as the game's disc (the 80 KB image that once ran it out of memory at
// every start): the disc is refused, the game's page shows it, the window ends. A child process, scratch folders only.
static void LoopingDiscStartChecks(const std::filesystem::path& scratch)
{
#if !defined(_WIN32)
    std::filesystem::path root = scratch / "loopdisc";
    std::filesystem::create_directories(root / "home");
    std::filesystem::create_directories(root / "shots");
    EXPECT(WriteLoopingImage(root / "loop.iso"));
    {
        std::ofstream ini(root / "x.ini");
        ini << "[launcher]\ngame=ssa\n[ssa]\niso=" << (root / "loop.iso").string() << "\n";
    }
    std::string command = std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
                          (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() +
                          "' ARKEYAN_LAUNCHER_DATA='" + (root / "launcher").string() + "' ARKEYAN_COLLECTION='" +
                          (root / "collection").string() + "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() +
                          "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() +
                          "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" + (root / "shots").string() +
                          "' ARKEYAN_LAUNCHER_TEST_EXPERIMENTAL=ssa perl -e 'alarm 120; exec @ARGV' '" +
                          LAUNCHER_TEST_EXE + "' > '" + (root / "out.txt").string() + "' 2>&1";
    EXPECT(TestRunShell(command)); // not killed for its memory, not stopped by the alarm
    std::error_code error;
    EXPECT(std::filesystem::exists(
        root / "shots" / "ssa-02-page.png", error)); // the game's page was drawn, with the disc refused
    printf("Looping disc image registered: the launcher starts and refuses it\n");
#else
    (void)scratch;
#endif
}

// A child past its limit is killed even when it ignores SIGTERM, and counts as failed (TestRunShell, TestWaitChild).
static void ChildLimitChecks()
{
#if !defined(_WIN32)
    const uint64_t start = SDL_GetTicks();
    EXPECT(!TestRunShell("trap '' TERM; sleep 60", 1000));
    const char* arguments[] = { "/bin/sh", "-c", "trap '' TERM; exec sleep 60", nullptr };
    SDL_Process* process = SDL_CreateProcess(arguments, false);
    EXPECT(process != nullptr);
    if (process != nullptr)
    {
        int code = 0;
        EXPECT(!TestWaitChild(process, 1000, &code) && code != 0);
        SDL_DestroyProcess(process);
    }
    EXPECT(SDL_GetTicks() - start < 2 * (1000 + TestChildGraceMs) + 10000);
    printf("Test children: one past its limit is killed, SIGTERM or not\n");
#endif
}

// Settings > General > Games shown (App::TestHideScript): switches tapped and one shown again with the pad, Update all and
// the sidebar following them, the game on screen moved away from, the last game and a running one locked; then a second
// start with the same settings keeps them. Child processes, as NavChecks; no disc; scratch folders only.
static void HideChecks(const std::filesystem::path& scratch)
{
    std::filesystem::path root = scratch / "hide";
    std::filesystem::create_directories(root / "shots");
    std::filesystem::create_directories(root / "home");
    const std::filesystem::path game = root / "fake_game.sh";
    std::ofstream(game) << "#!/bin/sh\nsleep 30\n";
    std::filesystem::permissions(game, std::filesystem::perms::owner_all);
    int shots = 0;
    for (const char* mode : { "1", "restart" })
    {
        std::string command = std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
                              (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() +
                              "' ARKEYAN_LAUNCHER_DATA='" + (root / "launcher").string() + "' ARKEYAN_COLLECTION='" +
                              (root / "collection").string() + "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() +
                              "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() + "' ARKEYAN_LOG='" +
                              (root / "game.log").string() + "' ARKEYAN_LAUNCHER_LOG_DIR='" + (root / "logs").string() +
                              "' ARKEYAN_LAUNCHER_RUNTIME='" + game.string() +
                              "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" +
                              (root / "shots").string() + "' ARKEYAN_LAUNCHER_TEST_HIDE=" + mode + " '" +
                              LAUNCHER_TEST_EXE + "' > '" + (root / "out.txt").string() + "' 2>&1";
        EXPECT(TestRunShell(command));
        std::ifstream in(root / "out.txt");
        std::string line;
        while (std::getline(in, line))
        {
            if (line.find("FAIL") != std::string::npos)
                fprintf(stderr, "%s\n", line.c_str());
            EXPECT(line.find("FAIL") == std::string::npos);
            shots += line.find("launcher: shot") != std::string::npos;
        }
    }
    EXPECT(shots == 12);
    printf("Games shown: %d of 12 shots\n", shots);
}

static void PadWalkChecks(const std::filesystem::path& scratch, const std::string& iso)
{
    std::filesystem::path root = scratch / "padwalk";
    std::filesystem::create_directories(root / "shots");
    std::filesystem::create_directories(root / "home");
    std::string quoted;
    for (char c : iso)
        quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
    std::string command =
        std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
        (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() + "' ARKEYAN_LAUNCHER_DATA='" +
        (root / "launcher").string() + "' ARKEYAN_COLLECTION='" + (root / "collection").string() +
        "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() + "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() +
        "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" + (root / "shots").string() +
        (iso.empty() ? std::string("'") : "' ARKEYAN_LAUNCHER_TEST_DROP='" + quoted + "'") +
        " ARKEYAN_LAUNCHER_TEST_PADWALK=quick '" + LAUNCHER_TEST_EXE + "' > '" + (root / "out.txt").string() + "' 2>&1";
    // The walk's own limit (pad_walk.cpp: ARKEYAN_LAUNCHER_TEST_PADWALK_MINUTES, else 15 in quick), and five more.
    const char* minutes = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_PADWALK_MINUTES");
    const uint64_t walkMinutes = minutes != nullptr ? std::strtoull(minutes, nullptr, 10) : 0;
    const uint64_t padWalkLimitMs = ((walkMinutes > 0 ? walkMinutes : 15) + 5) * 60000;
    EXPECT(TestRunShell(command, padWalkLimitMs));
    std::ifstream in(root / "out.txt");
    std::string line;
    int views = 0;
    while (std::getline(in, line))
    {
        if (line.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", line.c_str());
        EXPECT(line.find("FAIL") == std::string::npos);
        if (line.starts_with("padwalk: ") && line.find(" views") != std::string::npos)
            views = std::atoi(line.c_str() + 9);
    }
    EXPECT(views == 66);
    // The smallest window: the sidebar fits.
    const std::string smallWindow =
        "ARKEYAN_LAUNCHER_TEST_SIZE=1024x680 ARKEYAN_LAUNCHER_TEST_PADWALK_VIEW=01- " + command;
    EXPECT(TestRunShell(smallWindow, padWalkLimitMs));
    std::ifstream smallOut(root / "out.txt");
    while (std::getline(smallOut, line))
    {
        if (line.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", line.c_str());
        EXPECT(line.find("FAIL") == std::string::npos);
    }
    printf("Pad walk: %d views, every control reached, B and LB / RB checked\n", views);
}

// One game at a time in the window (App::TestRunningScript): PLAY starts a stand-in game (a script that runs two seconds and exits
// with 3) and the window stays; its button says Running, a second PLAY starts nothing, another game's button waits; once it stops
// its crash is told and PLAY is back. A child process, as NavChecks; scratch folders only.
static void RunningChecks(const std::filesystem::path& scratch, const std::string& iso)
{
#if !defined(_WIN32)
    std::filesystem::path root = scratch / "running";
    std::filesystem::create_directories(root / "shots");
    std::filesystem::create_directories(root / "home");
    const std::filesystem::path game = root / "fake_game.sh";
    std::ofstream(game) << "#!/bin/sh\necho started with \"$1\"\nsleep 2\nexit 3\n";
    std::filesystem::permissions(game, std::filesystem::perms::owner_all);
    std::string quoted;
    for (char c : iso)
        quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
    std::string command = std::string(ClearedTestEnv) + "SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME='" +
                          (root / "home").string() + "' ARKEYAN_DATA='" + (root / "data").string() +
                          "' ARKEYAN_LAUNCHER_DATA='" + (root / "launcher").string() + "' ARKEYAN_COLLECTION='" +
                          (root / "collection").string() + "' ARKEYAN_SAVE_DIR='" + (root / "saves").string() +
                          "' ARKEYAN_LAUNCHER_LOG_DIR='" + (root / "logs").string() + "' ARKEYAN_LAUNCHER_RUNTIME='" +
                          game.string() + "' ARKEYAN_LAUNCHER_INI='" + (root / "x.ini").string() +
                          "' ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_LAUNCHER_SHOTS='" + (root / "shots").string() +
                          "' ARKEYAN_LAUNCHER_TEST_DROP='" + quoted + "' ARKEYAN_LAUNCHER_TEST_RUNNING=1 '" +
                          LAUNCHER_TEST_EXE + "' > '" + (root / "out.txt").string() + "' 2>&1";
    EXPECT(TestRunShell(command));
    std::ifstream in(root / "out.txt");
    std::string line;
    int shots = 0;
    while (std::getline(in, line))
    {
        if (line.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", line.c_str());
        EXPECT(line.find("FAIL") == std::string::npos);
        shots += line.find("launcher: shot") != std::string::npos;
    }
    EXPECT(shots == 3);
    // The game's output went straight into its log, with the exit code after it.
    const std::string capture = ReadLogTail(root / "logs" / CaptureLogName);
    EXPECT(capture.find("started with") != std::string::npos && capture.find("exit code 3") != std::string::npos);
    printf("One game at a time: %d of 3 steps\n", shots);
#else
    (void)scratch;
    (void)iso;
#endif
}

// The achievements and the play time as the game page shows them (game_progress.h): rows from a list and the unlocks, the hidden
// ones, the texts of the play time line. No disc: the disc's list is checked with each game's pictures below.
// The launcher's random scene of each game (shared/art/game_art.h): the manifests' lists and the pick.
static void SceneChecks(const std::filesystem::path& scratch)
{
    printf("Scenes:\n");
    for (const char* id : { "ssa", "giants", "swapforce", "trapteam", "racing" })
    {
        std::vector<std::string> names = art::SceneNames(id);
        std::set<std::string> unique(names.begin(), names.end());
        printf("  %s: %zu scenes\n", id, names.size());
        EXPECT(names.size() >= 4 && unique.size() == names.size()); // enough to change at every start, none twice
    }
    EXPECT(art::SceneNames("nothing").empty() && art::PickScene({}, "", 7).empty());
    {
        // Imaginators' logo on black: black is nothing, light keeps its colour at the alpha of its brightest channel,
        // less the haze (48), and the picture is cut to what shows.
        art::Image onBlack;
        onBlack.width = 4, onBlack.height = 3;
        onBlack.rgba.assign(12, 0xFF000000);
        onBlack.rgba[1 * 4 + 1] =
            0xFF004080; // R 0x80, G 0x40, B 0: alpha 0x80 less the haze (0x62), straight R 0xFF, G 0x80
        onBlack.rgba[1 * 4 + 2] = 0xFFFFFFFF;
        onBlack.rgba[2 * 4 + 3] = 0xFF000008; // too faint to keep the frame wider
        art::Image light = art::LightOnBlack(onBlack);
        EXPECT(light.width == 2 && light.height == 1 && light.rgba[0] == 0x620080FF && light.rgba[1] == 0xFFFFFFFF);
        EXPECT(art::LightOnBlack(art::Image{ 2, 1, { 0xFF000000, 0xFF000000 } }).rgba.empty());
    }
    {
        // Battlegrounds' logo: the glow painted around it goes, its opaque texels stay, cropped to them.
        const art::Image cut =
            art::WithoutGlow({ 4, 2, { 0x10FFFFFF, 0xFF592803, 0x60FFFFFF, 0xFFFFFFFF, 0, 0x60FFFFFF, 0, 0 } });
        EXPECT(cut.width == 3 && cut.height == 1 && (cut.rgba == std::vector<uint32_t>{ 0xFF592803, 0, 0xFFFFFFFF }));
        EXPECT(art::WithoutGlow({ 1, 1, { 0x60FFFFFF } }).rgba.empty());
    }
    {
        // The title screen's logo in a burst of white light, its letters' 3D sides as bright as it: cut along the letters,
        // the gap between them closed, with a 6-pixel white outline and nothing else of the light.
        constexpr uint32_t Black = 0xFF000000, White = 0xFFFFFFFF, Letter = 0xFF801008, Side = 0xFFE0B090,
                           Pale = 0xFFEFE0DB;
        art::Image burst{ 200, 100, {} };
        for (uint32_t y = 0; y < burst.height; y++)
            for (uint32_t x = 0; x < burst.width; x++)
            {
                const bool letter = y >= 36 && y < 64 && ((x >= 80 && x < 95) || (x >= 105 && x < 120)),
                           side = y >= 36 && y < 64 && x >= 120 && x < 130;
                const bool light = x >= 50 && x < 150 && y >= 10 && y < 90, ray = y == 50 || y == 51;
                burst.rgba.push_back(letter ? Letter : side ? (y < 50 ? Side : Pale) : light || ray ? White : Black);
            }
        const art::Image cut = art::TitleCut(burst);
        EXPECT(cut.width >= 60 && cut.width <= 64 && cut.height >= 38 && cut.height <= 42);
        if (!cut.rgba.empty())
        {
            auto at = [&](uint32_t x, uint32_t y) { return cut.rgba[size_t(y) * cut.width + x]; };
            const uint32_t middle = cut.height / 2, start = (cut.width - 50) / 2;
            EXPECT(at(start + 7, middle) == Letter && at(start + 45, middle - 5) == Side);
            EXPECT(at(start + 45, middle + 9) == Pale); // the side fades to almost the light's colour
            EXPECT(at(start + 20, middle) == White && at(start - 3, middle) == White);
            EXPECT(at(0, 0) >> 24 < 0x10);
        }
        // Two letters far apart: the outline runs straight over the gap instead of dipping into it.
        art::Image apart{ 200, 100, {} };
        for (uint32_t y = 0; y < apart.height; y++)
            for (uint32_t x = 0; x < apart.width; x++)
            {
                const bool letter = y >= 36 && y < 64 && ((x >= 70 && x < 85) || (x >= 115 && x < 130));
                const bool light = x >= 50 && x < 150 && y >= 10 && y < 90;
                apart.rgba.push_back(letter ? Letter : light ? White : Black);
            }
        const art::Image line = art::TitleCut(apart);
        auto top = [&](uint32_t x) {
            uint32_t y = 0;
            while (y < line.height && line.rgba[size_t(y) * line.width + x] >> 24 < 0x80)
                y++;
            return y;
        };
        EXPECT(line.width > 60 && top(line.width / 2) <= top(line.width / 2 - 22) + 2);
        EXPECT(art::TitleCut(art::Image{ 2, 1, { 0xFF000000, 0xFF000000 } }).rgba.empty());
    }
    {
        // An STFS package as the discs' dashboard art (art/stfs.h): one table, a file in consecutive blocks and one whose
        // blocks the hash table chains out of order.
        constexpr size_t First = 0xB000, Block = 0x1000;
        std::vector<uint8_t> package(First + 5 * Block);
        memcpy(package.data(), "PIRS", 4);
        package[0x342] = 0xAD, package[0x343] = 0x0E; // the header's size, 0xAD0E: the data at 0xB000
        package[0x37B] = 1, package[0x37C] = 1; // one table per level; the file table: 1 block, at block 0
        auto block = [&](uint32_t b) { return package.data() + First + (b + 1) * Block; };
        auto entry = [&](int i, const char* name, uint8_t flags, uint32_t start, uint32_t blocks, uint32_t size) {
            uint8_t* e = block(0) + i * 0x40;
            memcpy(e, name, strlen(name));
            e[0x28] = uint8_t(flags | strlen(name)), e[0x29] = uint8_t(blocks), e[0x2F] = uint8_t(start);
            e[0x34] = uint8_t(size >> 24), e[0x35] = uint8_t(size >> 16), e[0x36] = uint8_t(size >> 8),
            e[0x37] = uint8_t(size);
        };
        entry(0, "a.txt", 0x40, 1, 1, 5);
        entry(1, "b.bin", 0, 3, 2, uint32_t(Block + 3));
        memcpy(block(1), "hello", 5);
        memset(block(3), 'x', Block), memcpy(block(2), "end", 3);
        uint8_t* hash = package.data() + First;
        hash[3 * 0x18 + 0x17] = 2; // block 3, then block 2
        hash[2 * 0x18 + 0x15] = hash[2 * 0x18 + 0x16] = hash[2 * 0x18 + 0x17] = 0xFF; // the end
        const std::vector<uint8_t> a = art::StfsFile(package, "A.TXT"), b = art::StfsFile(package, "b.bin");
        EXPECT(std::string(a.begin(), a.end()) == "hello");
        EXPECT(
            b.size() == Block + 3 && b[0] == 'x' && b[Block - 1] == 'x' && std::string(b.end() - 3, b.end()) == "end");
        EXPECT(art::StfsFile(package, "c.bin").empty() && art::StfsFile(std::vector<uint8_t>(0x400), "a.txt").empty());
    }
    EXPECT(art::PickScene({ "a" }, "a", 3) == "a"); // the only one is kept
    std::vector<std::string> three = { "a", "b", "c" };
    std::set<std::string> seen, seenWithLast;
    bool again = false;
    for (uint32_t random = 0; random < 60; random++)
    {
        seen.insert(art::PickScene(three, "", random));
        std::string next = art::PickScene(three, "b", random);
        seenWithLast.insert(next);
        again = again || next == "b";
    }
    EXPECT(seen.size() == 3 && !again && seenWithLast == std::set<std::string>({ "a", "c" })); // never the last run's
    EXPECT(art::PickScene(three, "gone", 1) != "" && art::PickScene({ "a", "b" }, "a", 0) == "b" &&
           art::PickScene({ "a", "b" }, "a", 9) == "b");
    // Nothing cached before a disc was read: no scene file, and the reader asks for the disc.
    const char* dataBefore = getenv("ARKEYAN_DATA");
    std::string saved = dataBefore != nullptr ? dataBefore : "";
    TestSetEnv("ARKEYAN_DATA", (scratch / "scenes-data").string().c_str());
    EXPECT(art::CachedScene("ssa", art::SceneNames("ssa").front()).empty() && !art::ScenesRead("ssa") &&
           art::ScenesRead("nothing"));
    if (saved.empty())
        TestUnsetEnv("ARKEYAN_DATA");
    else
        TestSetEnv("ARKEYAN_DATA", saved.c_str());
}

// The sheet's and Edit's upgrades (#305): which game's texts, and what the sheet lists for a figure with a chosen path
// and without (a made-up upgrades.json in a scratch data folder: invented words, no game text).
void UpgradeSheetChecks(const std::filesystem::path& scratch)
{
    const char* dataBefore = getenv("ARKEYAN_DATA");
    std::string saved = dataBefore != nullptr ? dataBefore : "";
    TestSetEnv("ARKEYAN_DATA", (scratch / "upgrade-data").string().c_str());
    // The selector's game when it reads the toy; else the newest installed game that does; else the selector's.
    auto none = [](std::string_view) { return false; };
    auto giantsOnly = [](std::string_view game) { return game == "giants"; };
    auto every = [](std::string_view) { return true; };
    EXPECT(launcher_ui::UpgradeTextGame("giants", 14, none) == "giants");
    EXPECT(launcher_ui::UpgradeTextGame("ssa", 100, giantsOnly) == "giants"); // Jet-Vac: a Giants character
    EXPECT(launcher_ui::UpgradeTextGame("ssa", 100, every) == "imaginators");
    EXPECT(launcher_ui::UpgradeTextGame("ssa", 100, none) == "ssa");
    std::filesystem::path file = collection::UpgradeFile("giants");
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file) << R"json({"format": 1, "game": "giants", "toys": {"14": {
        "paths": [{"name": {"en": "Left way"}}, {"name": {"en": "Right way"}}],
        "upgrades": [{"bit": 2, "path": 0, "price": 500, "name": {"en": "Alpha"}, "description": {"en": "Does alpha. More."}},
                     {"bit": 3, "path": 0, "price": 700, "name": {"en": "Beta"}, "description": {}},
                     {"bit": 6, "path": 1, "price": 1700, "name": {"en": "Gamma"}, "description": {}},
                     {"bit": 7, "path": 1, "price": 2200, "name": {"en": "Delta"}, "description": {}},
                     {"bit": 6, "path": 2, "price": 1700, "name": {"en": "Epsilon"}, "description": {}},
                     {"bit": 9, "path": 3, "price": 4000, "name": {"en": "Zeta"}, "description": {}},
                     {"bit": 10, "path": 4, "price": 5000, "name": {"en": "Eta"}, "description": {}, "year": 1}]}}})json";
    collection::UpgradeTable table =
        collection::Upgrades(*collection::Catalogue::Get().Find(14), "giants", "en", 0x1801);
    EXPECT(table.fromDisc && table.upgrades.size() == 7);
    using collection::UpgradePath;
    const std::vector<std::vector<UpgradePath>> editGroups = launcher_ui::UpgradeEditorGroups(table);
    EXPECT(editGroups ==
           std::vector<std::vector<UpgradePath>>({ { UpgradePath::Basic }, { UpgradePath::First, UpgradePath::Second },
               { UpgradePath::SoulGem }, { UpgradePath::WowPow } }));
    collection::UpgradeTable vehicle;
    vehicle.upgrades = { { .path = UpgradePath::Shield }, { .path = UpgradePath::Weapon } };
    EXPECT(launcher_ui::UpgradeEditorGroups(vehicle) ==
           std::vector<std::vector<UpgradePath>>({ { UpgradePath::Shield }, { UpgradePath::Weapon } }));
    {
        // A vehicle's levels: SuperChargers' disc names when read, else numbered.
        const collection::Toy& hotStreak = *collection::Catalogue::Get().Find(3224);
        EXPECT(collection::Upgrades(hotStreak, "imaginators", "en", 0).upgrades.size() == 10);
        const auto vehicleFile = collection::UpgradeFile("superchargers");
        std::filesystem::create_directories(vehicleFile.parent_path());
        std::string levels;
        for (int bit = 0; bit < 10; bit++)
            levels += fmt::format(R"({}{{"bit":{},"path":{},"price":0,"name":{{"en":"{} {}"}},"description":{{}}}})",
                bit == 0 ? "" : ",", bit, bit < 5 ? 5 : 6, bit < 5 ? "Shield" : "Weapon", bit % 5 + 1);
        std::string mods;
        for (int slot = 0; slot < 12; slot++)
            mods += fmt::format(R"({}{{"name":{{"en":"Mod {}"}},"icon":"firecar_blueprints.horn{}_unlocked"}})",
                slot == 0 ? "" : ",", slot, slot % 4 + 1);
        std::ofstream(vehicleFile) << R"({"format":1,"toys":{"3224":{"groups":{"5":{"en":"Armor"}},"upgrades":[)"
                                   << levels << "],\"mods\":[" << mods << "]}}}";
        const collection::UpgradeTable named = collection::Upgrades(hotStreak, "imaginators", "en", 0);
        EXPECT(named.vehicle && named.fromDisc && named.upgrades.size() == 10 && named.upgrades[6].name == "Weapon 2" &&
               named.upgrades[6].path == UpgradePath::Weapon && named.groupNames[5] == "Armor");
        EXPECT(named.mods.size() == 12 && named.mods[10].name == "Mod 10" &&
               named.mods[10].icon == "firecar_blueprints.horn3_unlocked");
        std::filesystem::remove(vehicleFile);
    }
    const auto crystalFile = collection::UpgradeFile("imaginators");
    std::filesystem::create_directories(crystalFile.parent_path());
    std::ofstream(crystalFile)
        << R"json({"format":1,"crystal_names":{"1":[{"en":"First power","fr":"Premier pouvoir"}]}})json";
    EXPECT(collection::CrystalUpgradeName(1, 0, "fr") == "Premier pouvoir");
    EXPECT(collection::CrystalUpgradeName(1, 0, "de") == "First power");
    EXPECT(collection::CrystalUpgradeName(1, 1, "en").empty());
    EXPECT(
        collection::VehicleLevelBits(0x03E1, 0, 3) == 0x03E7 && collection::VehicleLevelBits(0x03E7, 1, 0) == 0x0007);
    {
        // A vehicle's mods come back as written (0x4E-0x4F, 0x14, the extra area); a character's 0x4E stays its nickname.
        FigureData tag = figures::CreateFigure(3237);
        figures::FigureStats stats, back;
        figures::ReadStats(tag, stats);
        figures::SetVehicleModsOwned(stats, 0, 0x09);
        figures::SetVehicleModsOwned(stats, 1, 0x0B);
        figures::SetVehicleModsOwned(stats, 2, 0x0F);
        figures::SetVehicleModFitted(stats, 0, 3);
        figures::SetVehicleModFitted(stats, 1, 1);
        figures::SetVehicleModFitted(stats, 2, 2);
        figures::WriteStats(tag, stats);
        EXPECT(figures::ReadStats(tag, back) == figures::AreaState::Valid && back.vehicleMods == 0x0213 &&
               figures::VehicleModsOwned(back, 0) == 0x09 && figures::VehicleModsOwned(back, 1) == 0x0B &&
               figures::VehicleModsOwned(back, 2) == 0x0F && figures::VehicleModFitted(back, 2) == 2);
        FigureData gill = figures::CreateFigure(14);
        figures::ReadStats(gill, stats);
        stats.nickname = u"ABCDEFGHIJKLMNOP";
        stats.vehicleMods = 0;
        figures::WriteStats(gill, stats);
        EXPECT(figures::ReadStats(gill, back) == figures::AreaState::Valid && back.nickname == u"ABCDEFGHIJKLMNOP");
    }
    {
        // One attack per kind, from the creation; mastery by tree place; the specialist unlock is set, never cleared.
        figures::CrystalStats c;
        figures::DefaultCreation(c);
        figures::SetCrystalClass(c, 2);
        collection::SetCrystalAttack(c, 2, collection::Element::Water, 3);
        EXPECT(collection::CrystalAttack(c, 2, collection::Element::Water) == 3 &&
               collection::CrystalAttackPart(c, 2, collection::Element::Water, 3) == 21027);
        collection::SetCrystalAttack(c, 0, collection::Element::Water, 2);
        EXPECT(collection::CrystalAttack(c, 0, collection::Element::Water) == 2 &&
               collection::CrystalAttackPart(c, 0, collection::Element::Water, 2) == 20052);
        EXPECT(collection::CrystalMasteredBit(2, 2, 3) == 6 && collection::CrystalMasteredBit(2, 2, 0) == 7 &&
               collection::CrystalMasteredBit(2, 0, 2) == 2 && collection::CrystalMasteredBit(2, 1, 1) == 5);
        collection::SetCrystalMastered(c, 2, 3, true);
        EXPECT(c.upgrades == ((1u << 6) | (1u << 10)));
        collection::SetCrystalMastered(c, 2, 3, false);
        EXPECT(c.upgrades == (1u << 10));
        for (int battleClass = 1; battleClass <= 10; battleClass++)
        {
            int slots = 0;
            for (int attack = 0; attack < 4; attack++)
                slots |= 1 << collection::CrystalMasteredBit(battleClass, 2, attack);
            EXPECT(slots == 0x3C0);
        }
    }
    // No path chosen: both paths listed, only Alpha bought.
    std::vector<launcher_ui::SheetUpgradeGroup> groups = launcher_ui::SheetUpgrades(table, 0x0004);
    EXPECT(groups.size() == 5 && groups[0].upgrades.size() == 2 && groups[0].upgrades[0].bought &&
           !groups[0].upgrades[1].bought && groups[1].path == collection::UpgradePath::First &&
           groups[2].path == collection::UpgradePath::Second);
    // The second path chosen, its upgrade and the Wow Pow bought: the first path is left out.
    groups = launcher_ui::SheetUpgrades(table, 0x0447);
    EXPECT(groups.size() == 4 && groups[1].path == collection::UpgradePath::Second && groups[1].upgrades.size() == 1 &&
           groups[1].upgrades[0].bought && groups[3].path == collection::UpgradePath::WowPow &&
           groups[3].upgrades[0].bought);
    EXPECT(collection::UpgradeLine(table.upgrades[0].description, "en") == "Does alpha");
    // A figure that is not a repose has no Wow Pow to list.
    EXPECT(collection::Upgrades(*collection::Catalogue::Get().Find(14), "giants", "en", 0).upgrades.size() == 6);
    std::filesystem::remove(file);
    if (saved.empty())
        TestUnsetEnv("ARKEYAN_DATA");
    else
        TestSetEnv("ARKEYAN_DATA", saved.c_str());
}

int AchievementChecks()
{
    int before = g_failures;
    achievements::List list;
    list.items.resize(3);
    list.items[0].id = 1;
    list.items[0].name = "First";
    list.items[0].unlockedDescription = "Did it";
    list.items[0].lockedDescription = "Do it";
    list.items[0].gamerscore = 10;
    list.items[1].id = 2;
    list.items[1].name = "Secret name";
    list.items[1].unlockedDescription = "It was this";
    list.items[1].lockedDescription = "???";
    list.items[1].gamerscore = 20;
    list.items[1].hidden = true;
    list.items[2].id = 3;
    list.items[2].name = "Third";
    list.items[2].unlockedDescription = "Did the third";
    list.items[2].gamerscore = 30; // no locked text
    GameProgress locked = BuildProgress(list, {}, {});
    EXPECT(locked.hasList && locked.rows.size() == 3 && locked.unlocked == 0 && locked.gamerscore == 0 &&
           locked.totalGamerscore == 60);
    EXPECT(locked.rows[0].name == "First" && locked.rows[0].description == "Do it");
    EXPECT(locked.rows[1].name == "Hidden achievement" &&
           locked.rows[1].description == "???"); // shown as the game shows it
    EXPECT(locked.rows[2].description == "Did the third"); // nothing else to show
    GameProgress done = BuildProgress(list, { { 2, 5000 }, { 3, 6000 }, { 99, 7000 } }, {});
    EXPECT(done.unlocked == 2 && done.gamerscore == 50 && done.rows[1].unlocked && done.rows[1].time == 5000);
    EXPECT(done.rows[1].name == "Secret name" && done.rows[1].description == "It was this" && !done.rows[0].unlocked);
    EXPECT(!BuildProgress({}, {}, {}).hasList);

    // The Wii U edition's list: the disc's names, our own words for what each asks, the Xbox 360's points when they are known.
    collection::Json levels, level;
    level.Set("en", "Prologue");
    level.Set("fr", "Prologue français");
    levels.Set("intro1/intro1", level);
    auto awards = AwardLists("superchargers_wiiu",
        { { 64, { { "en", "Jail" }, { "fr", "Prison" } } }, { 87, { { "en", "Dime" } } } }, levels);
    EXPECT(awards.size() == i18n::Languages().size() && awards["fr"].items.size() == 2 &&
           awards["fr"].items[0].name == "Prison" && awards["fr"].items[1].name.empty());
    EXPECT(awards["en"].items[0].unlockedDescription == "Finish the level “Prologue”" &&
           awards["fr"].items[0].unlockedDescription.find("Prologue français") != std::string::npos &&
           awards["nl"].items[0].unlockedDescription.find("Prologue") != std::string::npos &&
           awards["en"].items[1].unlockedDescription == "Reach Portal Master rank 10");
    // Imaginators: the same numbers, its own tasks; its names are not for players, but the adventures'.
    level = {};
    level.Set("en", "Sky Fortress");
    levels.Set("2016/level_503/level_503", level);
    const auto its = AwardLists("imaginators_wiiu",
        { { 75, { { "en", "Level 503" } } }, { 82, { { "en", "Battlefield Blitz" } } },
            { 93, { { "en", "503_Challenge" } } }, { 108, { { "en", "CollectStars10" } } } },
        levels);
    const std::vector<achievements::Info>& own = its.at("en").items;
    EXPECT(own[0].name == "Finish the level “Sky Fortress”" && own[0].unlockedDescription.empty());
    EXPECT(own[1].name == "Finish 3 adventures in “Battlefield Blitz”" && own[3].name == "Earn 10 level stars");
    EXPECT(own[2].name == "Sky Fortress: destroy every crate of the cargo ship with the wrecking ball");
    // Once the Xbox 360 edition was read, it gives its names and texts too, but not to one that has its own.
    achievements::List mixed, theirs;
    mixed.items = { own[0], awards.at("en").items[0] };
    theirs.items = { { .id = 75, .name = "Its name", .unlockedDescription = "Done", .gamerscore = 10 },
        { .id = 64, .name = "Another", .gamerscore = 20 } };
    achievements::AddRewards(mixed, theirs);
    EXPECT(mixed.items[0].name == "Its name" && mixed.items[0].unlockedDescription == "Done");
    EXPECT(mixed.items[1].name == "Jail" && mixed.items[1].gamerscore == 20);
    auto titles = AwardLists("ssa_wiiu", { { 14, { { "en", "Sergeant Major" } } } }, {});
    EXPECT(titles["en"].items[0].unlockedDescription == "Use 8 different Skylanders");
    const auto cache = std::filesystem::temp_directory_path() / "arkeyan-awards-test";
    EXPECT(achievements::WriteCache(cache, "k", awards) && achievements::CacheIsCurrent(cache, "k"));
    list = achievements::ReadCache(cache, "fr");
    std::filesystem::remove_all(cache);
    EXPECT(list.items.size() == 2 && list.items[0].name == "Prison" && list.items[1].name == "Dime" &&
           list.TotalGamerscore() == 0); // a name the language lacks: English
    achievements::List xbox;
    xbox.items = { { .id = 87, .gamerscore = 15, .imageId = 5 }, { .id = 1, .gamerscore = 50 } };
    achievements::AddRewards(list, xbox);
    EXPECT(list.items.size() == 2 && list.TotalGamerscore() == 15 && list.items[1].imageId == 5);
    EXPECT(!achievements::WriteCache(cache, "k", std::map<std::string, achievements::List>()));

    std::tm noon{};
    noon.tm_year = 126;
    noon.tm_mon = 9;
    noon.tm_mday = 28;
    noon.tm_hour = 12;
    noon.tm_isdst = -1; // 2026-10-28 12:00 local
    int64_t now = int64_t(std::mktime(&noon));
    EXPECT(FormatPlayTime(0) == "less than a minute" && FormatPlayTime(59) == "less than a minute" &&
           FormatPlayTime(60) == "1 min");
    EXPECT(FormatPlayTime(34 * 60 + 59) == "34 min" && FormatPlayTime(3600) == "1 h 00" &&
           FormatPlayTime(12 * 3600 + 34 * 60) == "12 h 34");
    EXPECT(FormatLastPlayed(now - 3600, now) == "today" && FormatLastPlayed(now - 86400, now) == "yesterday");
    EXPECT(FormatLastPlayed(now - 3 * 86400, now) == "3 days ago" &&
           FormatLastPlayed(now - 40 * 86400, now) == "2026-09-18");
    EXPECT(FormatDate(now) == "2026-10-28");
    i18n::SetLanguage("fr");
    EXPECT(FormatPlayTime(90) == "1 min" && FormatLastPlayed(now - 86400, now) == "hier");
    i18n::SetLanguage("en");
    printf("Achievements and play time: rows, hidden ones and the play time checked\n");
    return g_failures - before;
}

// Measure the actual rendered card's controls, including the last action beyond the clip rectangle. Each language
// runs in its own offscreen process with disposable paths, without a disc or an installer. Compare the submitted
// device and panel rectangles against the ordinary game page at every supported capture size.
static void InstallCardChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    // A hang's bound, not a speed bar: two CI runs sharing a Mac with emulated jobs took a child past 2 minutes.
    const uint64_t timeoutMs = 10 * 60000;
    auto scenario = [&](const char* language, const char* size) {
        int g_failures = 0; // Each child contributes its own result after it has finished.
        const fs::path root = scratch / "install-card" / language / size;
        fs::create_directories(root / "home");
        const fs::path shots = root / "shots";
        SDL_Environment* environment = CreateGameEnvironment({ { "HOME", (root / "home").string() },
            { "CFFIXED_USER_HOME", (root / "home").string() }, { "SDL_VIDEO_DRIVER", "offscreen" },
            { "SDL_AUDIO_DRIVER", "dummy" }, { "ARKEYAN_DATA", (root / "data").string() },
            { "ARKEYAN_LAUNCHER_DATA", (root / "launcher").string() },
            { "ARKEYAN_COLLECTION", (root / "collection").string() }, { "ARKEYAN_SAVE_DIR", (root / "save").string() },
            { "ARKEYAN_LAUNCHER_INI", (root / "launcher.ini").string() },
            { "ARKEYAN_SETTINGS", (root / "settings.ini").string() }, { "ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1" },
            { "ARKEYAN_LAUNCHER_SHOTS", shots.string() }, { "ARKEYAN_LAUNCHER_LANGUAGE", language },
            { "ARKEYAN_LAUNCHER_TEST_SIZE", size }, { "ARKEYAN_LAUNCHER_TEST_INSTALL", "layout" },
            { "ARKEYAN_LAUNCHER_TEST_DROP", "" } });
        SDL_IOStream* log = SDL_IOFromFile((root / "output.log").string().c_str(), "wb");
        const char* arguments[] = { LAUNCHER_TEST_EXE, nullptr };
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments);
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, log);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        SDL_DestroyEnvironment(environment);
        EXPECT(process != nullptr);
        int exitCode = -1;
        bool ended = false;
        if (process != nullptr)
        {
            ended = TestWaitChild(process, timeoutMs, &exitCode);
            SDL_DestroyProcess(process);
        }
        if (log != nullptr)
            SDL_CloseIO(log);
        EXPECT(ended && exitCode == 0);
        const std::string output = ReadLogTail(root / "output.log");
        if (output.find("FAIL") != std::string::npos)
            fprintf(stderr, "%s\n", output.c_str());
        EXPECT(output.find("FAIL") == std::string::npos);
        auto anchors = [&](const char* state) {
            const std::string prefix = std::string("install anchors: ") + state + " ";
            const size_t start = output.find(prefix);
            EXPECT(start != std::string::npos);
            if (start == std::string::npos)
                return std::string();
            const size_t begin = start + prefix.size();
            return output.substr(begin, output.find('\n', begin) - begin);
        };
        const std::string normal = anchors("control-game");
        for (const char* state : { "11-installing", "12-install-checklist", "13-install-details", "14-install-failed",
                 "17-install-interrupted", "18-first-interrupted", "19-failed-details", "20-interrupted-details",
                 "21-tools", "22-starting", "23-finished", "24-start-failed", "25-long-log", "control-update" })
        {
            const std::string actual = anchors(state);
            if (actual != normal)
                fprintf(stderr, "FAIL install anchors: %s (%s, %s)\n  normal: %s\n  actual: %s\n", state, language,
                    size, normal.c_str(), actual.c_str());
            EXPECT(!normal.empty() && actual == normal);
        }
        EXPECT(output.find("install play: ready without updating") != std::string::npos);
        EXPECT(fs::exists(shots / "26-play-without-update.png"));
        for (const char* state : { "14-install-failed", "17-install-interrupted", "18-first-interrupted",
                 "19-failed-details", "20-interrupted-details", "25-long-log" })
        {
            EXPECT(fs::exists(shots / (std::string(state) + ".png")));
            EXPECT(output.find(std::string("install actions fit: ") + state) != std::string::npos);
        }
        return g_failures;
    };
    std::vector<std::future<int>> pending;
    for (const char* language : { "en", "fr" })
        for (const char* size : { "1024x680", "1080x720", "1600x1000" })
        {
            pending.push_back(std::async(std::launch::async, scenario, language, size));
#if defined(_WIN32)
            const size_t atOnce = 1; // a second window started beside the first reports nothing there
#else
            const size_t atOnce = 2;
#endif
            if (pending.size() == atOnce)
            {
                for (auto& result : pending)
                    g_failures += result.get();
                pending.clear();
            }
        }
    for (auto& result : pending)
        g_failures += result.get();
    printf("Install card: actions fit; device pills and portal panel keep their game-page rectangles in both languages "
           "at three sizes\n");
}

static void SourceFailureChecks(const std::filesystem::path& scratch)
{
    printf("Wrong inputs:\n");
    EXPECT(Check(scratch / "missing.iso") == GameSourceStatus::NotFound);

    std::filesystem::create_directories(scratch / "extracted");
    WriteFile(scratch / "extracted" / "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2));
    EXPECT(Check(scratch / "extracted") == GameSourceStatus::Folder);

    WriteFile(scratch / "empty.iso", {});
    EXPECT(Check(scratch / "empty.iso") == GameSourceStatus::NotXboxDisc);
    WriteFile(scratch / "random.iso", RandomBytes(1 << 20));
    EXPECT(Check(scratch / "random.iso") == GameSourceStatus::NotXboxDisc);

    WriteDiscImage(scratch / "original_xbox.iso", "default.xbe", RandomBytes(4096));
    EXPECT(Check(scratch / "original_xbox.iso") == GameSourceStatus::NotXbox360Game);
    WriteDiscImage(scratch / "not_a_xex.iso", "default.xex", RandomBytes(4096));
    EXPECT(Check(scratch / "not_a_xex.iso") == GameSourceStatus::Damaged);
    WriteDiscImage(scratch / "cut_short.iso", "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2), 4096);
    EXPECT(Check(scratch / "cut_short.iso") == GameSourceStatus::Damaged);
    WriteDiscImage(scratch / "other_game.iso", "default.xex", FakeXex(0x4D5307E6, 0x11111111, 0));
    EXPECT(Check(scratch / "other_game.iso") == GameSourceStatus::WrongGame);
    WriteDiscImage(scratch / "other_region.iso", "default.xex", FakeXex(0x415608AB, 0x12345678, 0x00000100));
    EXPECT(Check(scratch / "other_region.iso") == GameSourceStatus::WrongVersion);
    {
        // The disc's details: the game, its ids, the region from the security info, default.xex's size and SHA-256, the
        // image's size and the launcher's version; no path, no file name.
        std::vector<uint8_t> xex = FakeXex(0x415608AB, 0x12345678, 0x00000100);
        xex.resize(0x300);
        Put32BE(&xex[0x10], 0x100); // the security info
        Put32BE(&xex[0x100 + 0x178], 0x00FF0000); // its region: Europe and Australia
        const std::filesystem::path image = scratch / "other_edition.iso";
        WriteDiscImage(image, "default.xex", xex);
        GameSourceCheck check = CheckGameSource(image.string(), *FindGame("ssa"));
        EXPECT(check.status == GameSourceStatus::WrongVersion);
        const std::string expected = "Arkeyan Launcher " + LauncherVersion() +
                                     ": a disc edition it doesn't know\n"
                                     "Game: " +
                                     std::string(FindGame("ssa")->name) +
                                     " (ssa)\nTitle ID: 415608AB\nMedia ID: 12345678\nVersion: 0.0.1.0\n"
                                     "Region: 00FF0000 (Europe and Australia)\nLanguages: not known\n"
                                     "default.xex: 768 bytes, SHA-256 " +
                                     Sha256Hex(xex) +
                                     "\nLoaded image: not readable\n"
                                     "Disc image: " +
                                     std::to_string(std::filesystem::file_size(image)) + " bytes\n";
        EXPECT(check.discDetails == expected);
        if (check.discDetails != expected)
            fprintf(stderr, "disc details:\n%s", check.discDetails.c_str());
        EXPECT(check.discDetails.find("other_edition") == std::string::npos &&
               check.discDetails.find(scratch.string()) == std::string::npos);
        // No security info: the region is not known; a supported disc has no details.
        GameSourceCheck plain = CheckGameSource((scratch / "other_region.iso").string(), *FindGame("ssa"));
        EXPECT(plain.discDetails.find("Region: not known\n") != std::string::npos);
    }
    WriteDiscImage(scratch / "modified.iso", "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2));
    EXPECT(Check(scratch / "modified.iso") == GameSourceStatus::Damaged);

    {
        // "Ask for this version": the form filled in with the summary, short enough for a browser's address. This disc's
        // code can't be read: the file still says what its files are.
        const GameInfo& game = *FindGame("ssa");
        GameSourceCheck check = CheckGameSource((scratch / "other_edition.iso").string(), game);
        const EditionFile file = MakeEditionFile((scratch / "other_edition.iso").string(), check.discDetails);
        EXPECT(file.summary.starts_with(check.discDetails + "Disc files: 1 files, 768 bytes, SHA-256 ") &&
               file.text == file.summary && file.text.find(scratch.string()) == std::string::npos);
        EditionFileJob job; // the page's: the same file, taken once; nothing once cancelled
        job.Start((scratch / "other_edition.iso").string(), check.discDetails);
        std::optional<EditionFile> taken;
        for (; !taken; taken = job.Take())
            SDL_Delay(1);
        EXPECT(taken->text == file.text && !job.Running() && !job.Take());
        job.Start((scratch / "other_edition.iso").string(), check.discDetails);
        job.Cancel();
        for (taken.reset(); !taken; taken = job.Take())
            SDL_Delay(1);
        EXPECT(taken->text.empty());
        const std::string url = EditionIssueUrl(game, file.summary);
        EXPECT(url.find("/issues/new?template=new_disc_edition.yml&title=New%20disc%20edition") != std::string::npos);
        EXPECT(url.find("&details=Arkeyan%20Launcher%20") != std::string::npos &&
               url.find("Media%20ID%3A%2012345678%0A") != std::string::npos && url.size() < 2000);
    }
}

#include "launcher_control_checks.h"
#include "install_checks.h"
#include "hd_textures_checks.h"
#include "languages_checks.h"
#include "persistence_checks.h"
#include "migration_checks.h"
#include "copy_checks.h"

#include "launcher_review_checks.h"
#include "android_package_checks.h"
#include "wiiu_checks.h"
#include "console_file_checks.h"

static void RacingChecks(const std::filesystem::path& scratch, const std::string& self)
{
    namespace fs = std::filesystem;
    using enum GameSourceStatus;
    const GameInfo* game = FindGame("racing");
    EXPECT(game != nullptr);
    if (game == nullptr)
        return;
    const fs::path root = scratch / "racing";
    fs::create_directories(root);
    EXPECT(game->platform == GamePlatform::Wii && game->releases.empty() &&
           std::string(game->runtime) == "Skylanders SuperChargers Racing" &&
           std::string(game->name) == "Skylanders: SuperChargers Racing" && std::string(game->discId) == "SKNP52");
    EXPECT(std::string(g_games[0].id) == "ssa" && std::string(g_games[1].id) == "ssa_wiiu" &&
           std::string(g_games[3].id) == "swapforce" && std::string(g_games[4].id) == "swapforce_wiiu" &&
           std::string(g_games[5].id) == "trapteam" && std::string(g_games[6].id) == "trapteam_wiiu" &&
           std::string(g_games[7].id) == "superchargers" && std::string(g_games[8].id) == "superchargers_wiiu" &&
           std::string(g_games[9].id) == "racing" && std::string(g_games[10].id) == "imaginators" &&
           std::string(g_games[11].id) == "imaginators_wiiu");
    EXPECT(GameVideoSection("racing") == "racing.video" && datadir::GameFolderName("racing") == "Racing");
    EXPECT(LauncherTheme::StyleOf("racing").fill == LauncherTheme::SuperChargersStyle.fill);
    const auto& catalogue = collection::Catalogue::Get();
    const collection::Game* figures = catalogue.FindGame("racing");
    EXPECT(figures != nullptr && figures->seats.size() == catalogue.FindGame("superchargers")->seats.size());
    EXPECT(catalogue.Accepts("racing", 14) && catalogue.Accepts("racing", 3233) && !catalogue.Accepts("racing", 601));

    // Only container metadata and an invented disc-header copy: no compressed data or game files.
    std::vector<uint8_t> header(0x124);
    memcpy(header.data(), "RVZ\x01", 4);
    Put32BE(header.data() + 4, 0x01000000);
    Put32BE(header.data() + 8, 0x01000000);
    Put32BE(header.data() + 0x0C, 0xDC);
    Put32BE(header.data() + 0x48, 2);
    memcpy(header.data() + 0x58, "SKNP52", 6);
    Put32BE(header.data() + 0x70, 0x5D1C9EA3);
    EXPECT(ReadRvzDiscId(header) == "SKNP52");
    for (size_t length = 0; length < 0xD8; length++)
        EXPECT(ReadRvzDiscId(std::span(header).first(length)).empty());
    const fs::path disc = root / "synthetic disc.rvz";
    WriteFile(disc, header);
    auto check = CheckGameSource(disc.string(), *game);
    EXPECT(check.status == Ok && check.xexSha256 == "rvz-SKNP52" && check.discDetails.empty());
    for (const GameInfo& xbox : g_games)
        if (xbox.platform == GamePlatform::Xbox360)
        {
            const auto wrong = CheckGameSource(disc.string(), xbox);
            EXPECT(wrong.status == WrongGame && wrong.otherGame == "racing");
        }
    auto variant = header;
    memcpy(variant.data() + 0x58, "SKNE52", 6);
    variant[0x5F] = 1; // the disc header's revision
    WriteFile(root / "other-edition.rvz", variant);
    const auto other = CheckGameSource((root / "other-edition.rvz").string(), *game);
    EXPECT(other.status == WrongVersion &&
           other.discDetails == "Arkeyan Launcher " + LauncherVersion() +
                                    ": a disc edition it doesn't know\nGame: Skylanders: SuperChargers Racing\n"
                                    "Disc ID: SKNE52\nRevision: 1\n");
    memcpy(variant.data() + 0x58, "ABCP01", 6);
    WriteFile(root / "wrong-game.rvz", variant);
    EXPECT(CheckGameSource((root / "wrong-game.rvz").string(), *game).status == WrongGame);
    for (size_t offset : { size_t(0x0C), size_t(0x48), size_t(0x58), size_t(0x70) })
    {
        variant = header;
        variant[offset] = 0xFF;
        if (offset == 0x0C)
            Put32BE(variant.data() + offset, 0);
        WriteFile(root / "damaged.rvz", variant);
        EXPECT(ReadRvzDiscId(variant).empty());
        EXPECT(CheckGameSource((root / "damaged.rvz").string(), *game).status == Damaged);
    }
    WriteFile(root / "truncated.rvz", std::vector<uint8_t>(header.begin(), header.begin() + 0x5E));
    EXPECT(CheckGameSource((root / "truncated.rvz").string(), *game).status == Damaged);
    variant = header;
    variant[0] = 'X';
    EXPECT(ReadRvzDiscId(variant).empty());
    EXPECT(CheckGameSource((root / "absent.rvz").string(), *game).status == NotFound);
    EXPECT(CheckGameSource(root.string(), *game).status == Folder);
    WriteDiscImage(root / "xbox.iso", "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2));
    const auto xbox = CheckGameSource((root / "xbox.iso").string(), *game);
    EXPECT(xbox.status == WrongGame && xbox.otherGame == "ssa");

    // A folder of discs (Home's "Choose your discs"): one image per game, the first by name; nothing else.
    const fs::path discs = root / "discs";
    fs::create_directories(discs / "inner");
    WriteFile(discs / "b racing.rvz", header);
    WriteFile(discs / "c racing.rvz", header);
    WriteDiscImage(discs / "spyro.ISO", "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2));
    WriteFile(discs / "a notes.iso", std::vector<uint8_t>(4096));
    WriteFile(discs / "readme.txt", header);
    WriteFile(discs / "inner" / "a racing.rvz", header);
    const std::vector<FoundDisc> found = FindDiscs(discs.string());
    EXPECT(found.size() == 2 && found[0].game == "racing" && fs::path(found[0].path).filename() == "b racing.rvz" &&
           found[1].game == "ssa" && fs::path(found[1].path).filename() == "spyro.ISO");
    EXPECT(FindDiscs((root / "absent").string()).empty());

    // The RVZ path goes through the same builder, progress, installed-path and recovery contracts.
    const auto originalKit = InstallKitIn(LAUNCHER_FAKE_KIT);
    EXPECT(originalKit.has_value());
    const fs::path kitFolder = root / "kit";
    fs::create_directories(kitFolder);
    if (originalKit)
    {
        fs::copy_file(originalKit->builder, kitFolder / originalKit->builder.filename());
        std::ofstream(kitFolder / "kit.txt") << "version=0.0\nbuild=racing-test\ngames=ssa,racing\n";
        EXPECT(!originalKit->Builds("racing"));
    }
    const auto kit = InstallKitIn(kitFolder);
    EXPECT(kit.has_value() && kit->Builds("racing") && !kit->Builds("giants"));
    if (kit)
    {
        TestSetEnv("FAKE_ARKEYAN_BUILDER_DELAY", "0");
        GameInstaller installer;
        auto wait = [&] {
            const uint64_t deadline = SDL_GetTicks() + 10000;
            while (installer.Running() && SDL_GetTicks() < deadline)
                SDL_Delay(5);
            EXPECT(!installer.Running());
            if (installer.Running())
                installer.Cancel();
            return installer.Snapshot();
        };
        EXPECT(installer.Start(kit, disc.string(), root / "built"));
        const auto built = wait();
        EXPECT(built.state == InstallProgress::State::Done && !built.hdTextures && !built.steps.empty());
        EXPECT(fs::path(built.runtime).stem() == game->runtime);
        EXPECT(ReadLogTail(root / "built" / "install.log").find(disc.string()) != std::string::npos);
        LauncherConfig config;
        config["racing"]["iso"] = disc.string();
        config["video"]["fps_limit"] = "60";
        config["racing.video"]["fps_limit"] = "30";
        RecordInstalledGame(config, check.xexSha256, built.runtime, kit->version);
        const fs::path ini = root / "launcher.ini";
        EXPECT(SaveLauncherConfig(ini.string(), config));
        EXPECT(FindInstalledGame(LoadLauncherConfig(ini.string()), check.xexSha256).runtime == built.runtime);
        GameLaunch launch = PrepareGameLaunch(*game, config, ini.string(), built.runtime);
        EXPECT(launch.runtime == built.runtime && launch.error.empty());
        EXPECT(LoadLauncherConfig(ini.string())["racing"]["iso"] == disc.string());
        EXPECT(config["video"]["fps_limit"] == "60");
        EXPECT(std::find(launch.variables.begin(), launch.variables.end(),
                   std::pair<std::string, std::string>{ "ARKEYAN_SETTINGS", ini.string() }) != launch.variables.end());
        // A real subprocess refuses any argument and checks that it received the saved Racing source.
        launch.runtime = self;
        launch.variables.emplace_back("ARKEYAN_RACING_LAUNCH_CHECK", disc.string());
        GameSession session({ "racing" }, [](const std::string&) { return false; });
        std::string error;
        EXPECT(session.Start("racing", launch, disc.string(), error));
        std::optional<GameSession::Ended> ended;
        const uint64_t deadline = SDL_GetTicks() + 10000;
        while (!ended && SDL_GetTicks() < deadline)
        {
            ended = session.Poll(SDL_GetTicks());
            SDL_Delay(5);
        }
        EXPECT(ended && ended->ours && ended->exitCode == 0);
        TestSetEnv("FAKE_ARKEYAN_BUILDER_FAIL_STEP", "2");
        EXPECT(installer.Start(kit, disc.string(), root / "failed"));
        EXPECT(wait().state == InstallProgress::State::Failed);
        TestUnsetEnv("FAKE_ARKEYAN_BUILDER_FAIL_STEP");
        TestUnsetEnv("FAKE_ARKEYAN_BUILDER_DELAY");
    }
    const std::string active(ActiveGame());
    SetActiveGame("racing");
    EXPECT(GameInstallFolder(check.xexSha256) == GameFilesFolder("racing"));
    EXPECT(GameDataFolder("racing").filename() == "Racing");
    EXPECT(FoldersOf("racing").saves == savebackup::Root("racing"));
    if (figures)
        EXPECT(datadir::FromText(launcher_ui::SessionFile(*figures)) == savebackup::Root("racing") / "portal.txt");
    SetActiveGame(active);
    std::map<std::string, std::optional<std::string>> savedPaths;
    for (const char* key : { "ARKEYAN_SAVE_DIR", "ARKEYAN_PROFILE_DIR", "ARKEYAN_GAMES_DIR" })
    {
        const char* value = std::getenv(key);
        savedPaths[key] = value != nullptr ? std::optional<std::string>(value) : std::nullopt;
        TestUnsetEnv(key);
    }
    EXPECT(savebackup::Root("racing") == datadir::Game("racing") / "saves");
    const fs::path profile = root / "profile", games = root / "games", saves = root / "save-override";
    TestSetEnv("ARKEYAN_PROFILE_DIR", profile.string().c_str());
    TestSetEnv("ARKEYAN_GAMES_DIR", games.string().c_str());
    EXPECT(savebackup::Root("racing") / "nand" == profile / "Racing" / "saves" / "nand");
    EXPECT(datadir::GameFiles("racing") == games / "Racing");
    if (figures)
        EXPECT(datadir::FromText(launcher_ui::SessionFile(*figures)) == profile / "Racing" / "portal.txt");
    TestSetEnv("ARKEYAN_SAVE_DIR", saves.string().c_str());
    EXPECT(savebackup::Root("racing") / "nand" == saves / "nand");
    if (figures)
        EXPECT(datadir::FromText(launcher_ui::SessionFile(*figures)) == saves / "portal.txt");
    for (const auto& [key, value] : savedPaths)
        if (value)
            TestSetEnv(key.c_str(), value->c_str());
        else
            TestUnsetEnv(key.c_str());
    // Racing never wears SuperChargers' pictures: its logo and scenes are its own disc's, read from its RVZ by the launcher
    // itself, before any kit is there. With ARKEYAN_LAUNCHER_TEST_RACING_RVZ (the player's disc, read only) they are read,
    // and the disc is checked against its own hashes.
    const char* oldData = std::getenv("ARKEYAN_DATA");
    const std::optional<std::string> data = oldData != nullptr ? std::optional<std::string>(oldData) : std::nullopt;
    TestSetEnv("ARKEYAN_DATA", (root / "data").string().c_str());
    const fs::path superchargers = art::CacheFolder("superchargers");
    fs::create_directories(superchargers);
    std::ofstream(superchargers / "logo.png", std::ios::binary) << "\x89PNG\r\n\x1a\n";
    EXPECT(LauncherAssets::Cached("superchargers", LauncherAssets::Role::Logo).valid);
    EXPECT(!LauncherAssets::Cached("racing", LauncherAssets::Role::Logo).valid);
    EXPECT(art::CachedScene("racing", "MENU_LoadingRace_BoneyPit_D").empty());
    if (const char* rvz = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_RACING_RVZ"))
    {
        DiscFileSystem disc;
        EXPECT(disc.Open(rvz) && disc.Wii() != nullptr);
        LauncherAssets::Provider pictures;
        pictures.Init("racing");
        pictures.ExtractFromDisc(disc, {});
        EXPECT(LauncherAssets::Cached("racing", LauncherAssets::Role::Logo).valid);
        // The figures' pictures too, at the same disc check: before the game is installed.
        EXPECT(fs::exists(art::PortraitFolder("racing") / "ICON_Portrait_Whirlwind_S1_Large_DA.png"));
        EXPECT(art::ExtractScenes("racing", art::ReadFrom(disc)) > 0);
        EXPECT(!art::CachedScene("racing", "MENU_LoadingRace_BoneyPit_D").empty());
        const disccheck::Digest digest = disccheck::ComputeDigest(rvz);
        printf("Racing's disc: %s %llu files, %llu bytes%s%s\n", digest.sha256.c_str(),
            (unsigned long long)digest.files, (unsigned long long)digest.bytes, digest.file.empty() ? "" : ", ",
            digest.file.c_str());
        EXPECT(disccheck::Compare(*game, "rvz-SKNP52", digest).verdict == disccheck::Verdict::Matches);
    }
    if (data)
        TestSetEnv("ARKEYAN_DATA", data->c_str());
    else
        TestUnsetEnv("ARKEYAN_DATA");
}

#include "ctr_checks.h"

static int RunChecks(int argc, char** argv)
{
    if (const char* game = std::getenv("ARKEYAN_CTR_LAUNCH_CHECK"))
    {
        const char* settings = std::getenv("ARKEYAN_SETTINGS");
        return argc == 1 && settings != nullptr && LoadLauncherConfig(settings)[game]["iso"] == "synthetic.3ds" ? 0 : 2;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--ctr")
    {
        CtrChecks(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[0]).string());
        printf("3DS checks: %d failures\n", g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (const char* expected = std::getenv("ARKEYAN_RACING_LAUNCH_CHECK"))
    {
        const char* settings = std::getenv("ARKEYAN_SETTINGS");
        return argc == 1 && settings != nullptr && LoadLauncherConfig(settings)["racing"]["iso"] == expected ? 0 : 2;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--channel-switch")
    {
        ChannelSwitchChecks(std::filesystem::path(argv[2]));
        printf("%d channel switch failures\n", g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (argc >= 3 && getenv("ARKEYAN_LAUNCHER_TEST_LEVEL_NAMES_ONLY") != nullptr)
    {
        int failures = LevelNameChecks(argv[2]) + LuxImageChecks();
        if (std::string_view(argv[1]) != "--no-disc")
            failures += LevelNameDiscChecks();
        return failures == 0 ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--portal-probe" &&
        std::getenv("ARKEYAN_FAKE_PROBE_CLOSED_OUTPUT") != nullptr)
    {
        std::fclose(stdout);
        std::fclose(stderr);
        SDL_Delay(5000);
        return 2;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--portal-toys" && std::getenv("ARKEYAN_FAKE_PORTAL_TOYS") == nullptr)
    {
        // The launcher's own loop, as ArkeyanLauncher --portal-toys runs it, for shell_test.cpp's check alone and on the
        // fake portal only: a test never opens a real one plugged into the machine, and the page tests show no toys.
        const char* portal = std::getenv("ARKEYAN_PORTAL");
        if (std::getenv("ARKEYAN_TEST_PORTAL_TOYS") != nullptr && portal != nullptr &&
            std::string_view(portal) == "fake-real")
            return PortalToysMain();
        printf("{\"error\":\"no portal transport\"}\n");
        return 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--portal-toys" && std::getenv("ARKEYAN_FAKE_PORTAL_TOYS") != nullptr)
    {
        // A runtime's --portal-toys with one blank toy in slot 2: each write is taken as sent (shell_test.cpp).
        const std::string blank(2048, '0');
        printf("[portal] a log line\n{\"portal\":\"fake\"}\n{\"placed\":2,\"data\":\"%s\"}\n", blank.c_str());
        fflush(stdout);
        char line[4200];
        while (fgets(line, sizeof(line), stdin) != nullptr)
        {
            int slot = -1;
            char hex[2049] = {};
            if (sscanf(line, "write %d %2048s", &slot, hex) == 2)
                printf("{\"wrote\":%d,\"ok\":true,\"data\":\"%s\"}\n", slot, hex);
            else if (std::string_view(line).starts_with("quit"))
                return 0;
            fflush(stdout);
        }
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--android-packages")
    {
        AndroidPackageChecks(std::filesystem::absolute(argv[2]));
        return g_failures == 0 ? 0 : 1;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--wiiu")
    {
        WiiUChecks(std::filesystem::absolute(argv[2]));
        return g_failures == 0 ? 0 : 1;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--console-files")
    {
        ConsoleFileChecks(std::filesystem::absolute(argv[2]));
        return g_failures == 0 ? 0 : 1;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--which-console") // of a real file: nothing of it is written
    {
        const auto file = ReadConsoleFile(argv[2]);
        printf("%s, %s: %s\n", file ? ConsoleName(file->platform) : "not recognised",
            file && file->game != nullptr ? file->game->id : "no game of ours", NotPlayableText(argv[2]).c_str());
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--ui-render")
        return UiRenderChecks(argv[2]) == 0 ? 0 : 1;
    if (argc == 4 && std::string_view(argv[1]) == "--review-ui")
        return launcher_ui::ReviewChecks::Run(std::filesystem::absolute(argv[2]), argv[3]);
    if (argc == 3 && std::string_view(argv[1]) == "--review-shell")
    {
        std::filesystem::create_directories(argv[2]);
        return ShellChecks(std::filesystem::absolute(argv[2])) == 0 ? 0 : 1;
    }
    if (argc == 4 && std::string_view(argv[1]) == "--game-pages")
    {
        const std::string id = argv[3];
        const std::filesystem::path root = std::filesystem::absolute(argv[2]);
        std::filesystem::create_directories(root);
        auto set = [&](const char* key, const std::string& value) { TestSetEnv(key, value.c_str()); };
        set("SDL_VIDEO_DRIVER", "offscreen");
        set("SDL_AUDIO_DRIVER", "dummy");
        set("ARKEYAN_DATA", (root / "data").string());
        set("ARKEYAN_LAUNCHER_DATA", (root / "launcher").string());
        set("ARKEYAN_COLLECTION", (root / "collection").string());
        set("ARKEYAN_SAVE_DIR", (root / "saves").string());
        set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
        set("ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string());
        set("ARKEYAN_LAUNCHER_TEST_GAMETABS", id);
        const std::string ini = (root / "launcher.ini").string();
        set("ARKEYAN_LAUNCHER_INI", ini);
        set("ARKEYAN_SETTINGS", ini);
        LauncherConfig config;
        config["launcher"]["music"] = "0";
        EXPECT(SaveLauncherConfig(ini, config));
        launcher_ui::App app(*FindGame(id), ini, config);
        app.Run();
        const bool ctr = IsCtrGame(id), tabs = ctr || FindGame(id)->platform == GamePlatform::WiiU;
        for (const char* page : { "-00-manage.png", "-01-disc.png", "-02-saves.png", "-03-repair.png" })
            EXPECT(tabs || std::filesystem::is_regular_file(root / "shots" / ("tabs-" + id + page)));
        for (const char* page : { "-00-picture.png", "-04-extras.png", "-05-manage.png", "-08-repair.png" })
            EXPECT(!tabs || std::filesystem::is_regular_file(root / "shots" / ("tabs-" + id + page)) !=
                                (ctr && std::string_view(page) == "-04-extras.png")); // a 3DS game has no Extras
        return g_failures == 0 ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--identity-runtime")
        return 23; // synthetic executable, no game code
    // Isolated real-page check. Each invocation gets a fresh process and a fresh ImGui context.
    if (argc == 5 && std::string_view(argv[1]) == "--fps-fallback-page")
    {
        const std::filesystem::path root = std::filesystem::absolute(argv[2]);
        std::filesystem::create_directories(root);
        const GameInfo* game = FindGame(argv[3]);
        if (game == nullptr)
            return 2;
        auto set = [&](const char* key, const std::string& value) { TestSetEnv(key, value.c_str()); };
        set("SDL_VIDEO_DRIVER", "offscreen");
        set("SDL_AUDIO_DRIVER", "dummy");
        set("SDL_AUDIO_DISK_OUTPUT_FILE", "/dev/null");
        set("ARKEYAN_DATA", (root / "data").string());
        set("ARKEYAN_LAUNCHER_DATA", (root / "launcher").string());
        set("ARKEYAN_COLLECTION", (root / "collection").string());
        set("ARKEYAN_SAVE_DIR", (root / "save").string());
        set("ARKEYAN_LOG", (root / "game.log").string());
        set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
        set("ARKEYAN_LAUNCHER_LANGUAGE", argv[4]);
        set("ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string());
        set("ARKEYAN_LAUNCHER_TEST_FPS_FALLBACK", "1");
        const std::string ini = (root / "launcher.ini").string();
        set("ARKEYAN_LAUNCHER_INI", ini);
        set("ARKEYAN_SETTINGS", ini);
        LauncherConfig config;
        config["launcher"]["experimental_superchargers"] = "1";
        config["launcher"]["frame_rates"] = "1";
        config[GameVideoSection(game->id)]["fps_limit"] = "60";
        config[GameVideoSection(game->id)]["fps_auto_fallback"] = "1";
        EXPECT(SaveLauncherConfig(ini, config));
        launcher_ui::App app(*game, ini, config);
        app.Run();
        const LauncherConfig saved = LoadLauncherConfig(ini);
        EXPECT(launcher_ui::SettingGet(saved, GameVideoSection(game->id), "fps_auto_fallback") == "0");
        EXPECT(launcher_ui::SettingGet(saved, GameVideoSection(game->id), "fps_limit") == "60");
        EXPECT(std::filesystem::exists(root / "shots" / (std::string("fps-fallback-") + game->id + ".png")));
        printf("Fallback page %s %s: %d failures\n", game->id, argv[4], g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    // The Video tab's graphics API row (Windows only): the real page, its write, the page captured. `gpu-backend-<game>.png`.
    if (argc == 4 && std::string_view(argv[1]) == "--gpu-backend-page")
    {
        const std::filesystem::path root = std::filesystem::absolute(argv[2]);
        std::filesystem::create_directories(root);
        const GameInfo* game = FindGame(argv[3]);
        if (game == nullptr)
            return 2;
        auto set = [&](const char* key, const std::string& value) { TestSetEnv(key, value.c_str()); };
        set("SDL_VIDEO_DRIVER", "offscreen");
        set("SDL_AUDIO_DRIVER", "dummy");
        set("SDL_AUDIO_DISK_OUTPUT_FILE", "/dev/null");
        set("ARKEYAN_DATA", (root / "data").string());
        set("ARKEYAN_LAUNCHER_DATA", (root / "launcher").string());
        set("ARKEYAN_COLLECTION", (root / "collection").string());
        set("ARKEYAN_SAVE_DIR", (root / "save").string());
        set("ARKEYAN_LOG", (root / "game.log").string());
        set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
        set("ARKEYAN_LAUNCHER_LANGUAGE", "en");
        set("ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string());
        set("ARKEYAN_LAUNCHER_TEST_GPU_BACKEND", "vulkan");
        const std::string ini = (root / "launcher.ini").string();
        set("ARKEYAN_LAUNCHER_INI", ini);
        set("ARKEYAN_SETTINGS", ini);
        LauncherConfig config;
        config["launcher"]["experimental_superchargers"] = "1";
        config[GameVideoSection(game->id)]["fps_limit"] = "30";
        EXPECT(SaveLauncherConfig(ini, config));
        launcher_ui::App app(*game, ini, config);
        app.Run();
        const LauncherConfig saved = LoadLauncherConfig(ini);
        const std::string value = launcher_ui::SettingGet(saved, GameVideoSection(game->id), "gpu_backend", "none");
        EXPECT(value == (launcher_ui::GpuBackendShown ? "vulkan" : "none")); // written where shown, never elsewhere
        EXPECT(std::filesystem::exists(root / "shots" / (std::string("gpu-backend-") + game->id + ".png")));
        printf("Graphics API page %s (%s): %d failures\n", game->id, launcher_ui::GpuBackendShown ? "shown" : "hidden",
            g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    // A phone whose GPU has no BC textures: hd_textures=1 in the file, and nothing offers or makes them.
    if (argc == 4 && std::string_view(argv[1]) == "--no-bc-page")
    {
        const std::filesystem::path root = std::filesystem::absolute(argv[2]);
        std::filesystem::create_directories(root);
        const GameInfo* game = FindGame(argv[3]);
        if (game == nullptr)
            return 2;
        auto set = [&](const char* key, const std::string& value) { TestSetEnv(key, value.c_str()); };
        set("SDL_VIDEO_DRIVER", "offscreen");
        set("SDL_AUDIO_DRIVER", "dummy");
        set("ARKEYAN_DATA", (root / "data").string());
        set("ARKEYAN_LAUNCHER_DATA", (root / "launcher").string());
        set("ARKEYAN_COLLECTION", (root / "collection").string());
        set("ARKEYAN_SAVE_DIR", (root / "save").string());
        set("ARKEYAN_LOG", (root / "game.log").string());
        set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
        set("ARKEYAN_LAUNCHER_LANGUAGE", "en");
        set("ARKEYAN_LAUNCHER_SHOTS", (root / "shots").string());
        set("ARKEYAN_LAUNCHER_TEST_NO_BC", "1");
        set("ARKEYAN_LAUNCHER_TEST_HDTEX", game->id);
        const std::string ini = (root / "launcher.ini").string();
        set("ARKEYAN_LAUNCHER_INI", ini);
        set("ARKEYAN_SETTINGS", ini);
        LauncherConfig config;
        config["launcher"]["music"] = "0";
        config[game->id]["hd_textures"] = "1";
        EXPECT(SaveLauncherConfig(ini, config));
        launcher_ui::App app(*game, ini, config);
        app.Run();
        EXPECT(app.TestFailures() == 0);
        EXPECT(launcher_ui::SettingGet(LoadLauncherConfig(ini), game->id, "hd_textures") == "1"); // the choice is kept
        EXPECT(std::filesystem::exists(root / "shots" / (std::string("hdtex-") + game->id + "-no-bc.png")));
        printf("No BC textures page %s: %d failures\n", game->id, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--fake-game")
        return fake_game::Run();
    if (argc >= 2 &&
        std::string_view(argv[1]) == "--export-portable") // the owner's proof: a real installed game exported
        return ExportPortableTool(argc, argv);
    if (argc >= 3 &&
        std::string_view(argv[1]) == "--accents") // started by the run below: the accented folder checks alone
        return AccentChecks(std::filesystem::path(argv[2])) == 0 ? 0 : 1;
    // --no-disc <scratch dir>: only the checks that need no disc image (what tools/ci/run.sh runs).
    const bool noDisc = argc >= 3 && std::string_view(argv[1]) == "--no-disc";
    if (argc < 3)
    {
        fprintf(stderr, "usage: ArkeyanLauncherTest <game disc .iso> <scratch dir> [<damaged copy of the image>...]\n"
                        "       ArkeyanLauncherTest --no-disc <scratch dir>\n");
        return 2;
    }
    // The text the windows are checked against is English, whatever language the computer is in (ARKEYAN_LAUNCHER_TEST_LANGUAGE=fr
    // only takes screenshots in another language: the text checks then fail).
    const char* testLanguage = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_LANGUAGE");
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_LANGUAGE",
        testLanguage != nullptr && *testLanguage != 0 ? testLanguage : "en", true);
    std::filesystem::path iso = noDisc ? std::filesystem::path() : std::filesystem::path(argv[1]);
    std::filesystem::path scratch = std::filesystem::path(argv[2]) / "launcher_test";
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch / "tmp");
    TestSetEnv("TMPDIR", std::filesystem::absolute(scratch / "tmp").string().c_str());
    // Recorded 0.7.3/0.6.1/beta paths and renamed bundles, with a synthetic
    // runtime.
    for (const auto& identity : g_games)
    {
        if (identity.legacyRuntime == nullptr)
            continue; // a game that never had another executable name
        for (const std::string suffix : { "", ".exe", ".app" })
        {
            auto folder = scratch / std::filesystem::path(u8"identité's folder") / identity.id /
                          (suffix.empty() ? "unix" : suffix.substr(1));
            auto current = folder / (std::string(identity.runtime) + suffix);
            auto legacy = folder / (std::string(identity.legacyRuntime) + suffix);
            auto executable = [&](const auto& file) {
                return suffix == ".app" ? file / "Contents" / "MacOS" / file.stem() : file;
            };
#if defined(_WIN32)
            const bool native = suffix == ".exe";
#elif defined(__APPLE__)
            const bool native = suffix == ".app";
#else
            const bool native = suffix.empty();
#endif
            auto make = [&](const auto& file) {
                std::filesystem::create_directories(file.parent_path());
                if (native && suffix == ".exe") // Windows refuses to remove a link to a running program
                    std::filesystem::copy_file(std::filesystem::absolute(argv[0]), file);
                else if (native)
                    std::filesystem::create_hard_link(std::filesystem::absolute(argv[0]), file);
                else
                    std::ofstream(file).put('x');
            };
            auto text = [](const auto& file) {
                auto utf8 = file.u8string();
                return std::string(utf8.begin(), utf8.end());
            };
            make(executable(legacy));
            EXPECT(FindRuntimeInFolder(identity, folder) == text(executable(legacy)));
            LauncherConfig installed;
            RecordInstalledGame(installed, "identity", text(legacy), "0.7.3");
            if (native)
            {
                TestSetEnv("ARKEYAN_LAUNCHER_LOG_DIR", text(folder / "logs").c_str());
                const auto run = RunGame(FindInstalledGame(installed, "identity").runtime, "--identity-runtime");
                EXPECT(run.started && run.exitCode == 23);
            }
            ShortcutSpec shortcut;
            shortcut.gameId = identity.id;
            shortcut.gameName = identity.name;
            shortcut.launcher = std::filesystem::absolute(argv[0]);
            shortcut.folder = folder / "desktop";
            const auto link = WriteMacApp(shortcut);
            EXPECT(link.ok);
            EXPECT(FindInstalledGame(installed, "identity").runtime == text(executable(legacy)));
            make(executable(current));
            EXPECT(FindRuntimeInFolder(identity, folder) == text(executable(current)));
            // An existing recorded path still wins even if the new executable is
            // present.
            EXPECT(FindInstalledGame(installed, "identity").runtime == text(executable(legacy)));
            std::filesystem::remove_all(legacy);
            if (native)
            {
                const auto run = RunGame(FindInstalledGame(installed, "identity").runtime, "--identity-runtime");
                EXPECT(run.started && run.exitCode == 23);
                TestUnsetEnv("ARKEYAN_LAUNCHER_LOG_DIR");
            }
            EXPECT(std::filesystem::exists(link.file / "Contents" / "MacOS" / "launch"));
            std::string shortcutScript;
            {
                // Closed before the folder is removed below: Windows can't remove a folder holding an open file.
                std::ifstream shortcutFile(link.file / "Contents" / "MacOS" / "launch");
                shortcutScript.assign(std::istreambuf_iterator<char>(shortcutFile), std::istreambuf_iterator<char>());
            }
            EXPECT(shortcutScript == MacLaunchScript(shortcut.launcher, identity.id));
            EXPECT(FindInstalledGame(installed, "identity").runtime == text(executable(current)));
            RecordInstalledGame(installed, "identity", text(executable(legacy)), "beta");
            EXPECT(FindInstalledGame(installed, "identity").runtime == text(executable(current)));
            TestSetEnv("ARKEYAN_LAUNCHER_RUNTIME", text(current).c_str());
            EXPECT(FindRuntime(identity, {}, true) == text(executable(current)));
            TestUnsetEnv("ARKEYAN_LAUNCHER_RUNTIME");
            RecordInstalledGame(installed, "identity", text(current), "beta");
            std::filesystem::remove_all(current);
            make(executable(legacy));
            EXPECT(FindInstalledGame(installed, "identity").runtime == text(executable(legacy)));
            std::filesystem::remove_all(folder);
            EXPECT(FindRuntimeInFolder(identity, folder).empty());
        }
    }
    const GameInfo& game = *FindGame("ssa");
    using Clock = std::chrono::steady_clock;
    auto milliseconds = [](Clock::time_point start) {
        return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    };

    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_I18N_ONLY") != nullptr) // only the languages (quick to rerun)
    {
        int failures = I18nChecks();
        return failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_NAVIGATION_ONLY") !=
        nullptr) // only the navigation model and the pad walk (quick to rerun)
    {
        int failures = NavigationChecks() + PadInputChecks();
        PadWalkChecks(scratch, noDisc ? std::string() : iso.string());
        HideChecks(scratch);
        PhoneChecks(scratch);
        PhoneChecks(scratch, true);
        return failures + g_failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_MUSIC_ONLY") != nullptr) // only the game music (quick to rerun)
        return MusicChecks(scratch) == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_PROFILES_ONLY") != nullptr) // only the player profiles (quick to rerun)
        return ProfilesChecks(scratch) == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_ONLINE_UI_ONLY") != nullptr)
        return OnlineUiChecks(scratch / "online-ui") == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_ONLINE_ONLY") != nullptr) // only the online room (quick to rerun)
        return OnlineChecks(scratch / "online") == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_SHELL_ONLY") != nullptr)
        return ShellChecks(scratch) == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_SETTINGS_ONLY") != nullptr)
        return SettingsChecks(scratch / "settings") == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_PERSISTENCE_ONLY") != nullptr)
    {
        SourceFailureChecks(scratch);
        ConfigPersistenceChecks(scratch);
        FolderMigrationChecks(scratch);
        SyntheticCopyChecks(scratch);
        return g_failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_COLLECTION_ONLY") != nullptr)
    {
        CollectionChecks(scratch);
        SweepChecks(scratch);
        StarterPackChecks();
        return g_failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_TOYBOX_ONLY") !=
        nullptr) // only the Toy Box window's link (quick to rerun)
        return ToyboxLinkChecks(scratch / "toybox-link") == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_INSTANCE_ONLY") !=
        nullptr) // only one launcher per data folder (quick to rerun)
        return SingleInstanceChecks(scratch / "instance") == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_PORTABLE_ONLY") !=
        nullptr) // only "Export a portable copy" (quick to rerun)
        return PortableChecks(scratch) == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_SAVES_ONLY") != nullptr) // only the saves' export and import
        return SaveTransferChecks(scratch) == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_UNINSTALL_ONLY") !=
        nullptr) // only "Uninstall everything" (quick to rerun)
    {
        int failures = UninstallChecks(scratch);
        printf("%d failures\n", failures);
        return failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_COPY_ONLY") != nullptr) // only "Copy the game data" (quick to rerun)
    {
        int failures = CopyChecks(scratch, iso.string(),
            arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO") != nullptr
                ? arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO")
                : "");
        printf("%d failures\n", failures);
        return failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_KIT_ONLY") !=
        nullptr) // only "The kit follows the launcher" (quick to rerun)
    {
        KitFlowChecks(scratch, iso.string(),
            arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO") != nullptr
                ? arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO")
                : "");
        printf("%d failures\n", g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_UPGRADE_EDITOR_ONLY") != nullptr)
    {
        UpgradeSheetChecks(scratch);
        return g_failures == 0 ? 0 : 1;
    }
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_TASKS_ONLY") != nullptr)
    {
        TasksChecks(scratch);
        g_failures += BuildRoomChecks(scratch);
        return g_failures == 0 ? 0 : 1;
    }
    {
        // In a child: its launcher would fix the collection's folder for the checks below.
        const std::string folder = std::filesystem::absolute(scratch / "tasks-child").string();
        const char* arguments[] = { argv[0], "--no-disc", folder.c_str(), nullptr };
        TestSetEnv("ARKEYAN_LAUNCHER_TEST_TASKS_ONLY", "1");
        SDL_Process* process = SDL_CreateProcess(arguments, false);
        TestUnsetEnv("ARKEYAN_LAUNCHER_TEST_TASKS_ONLY");
        int code = -1;
        EXPECT(process != nullptr);
        if (process != nullptr)
        {
            EXPECT(TestWaitChild(process, TestChildLimitMs, &code) && code == 0);
            SDL_DestroyProcess(process);
        }
    }
    g_failures += ShaderPrepareChecks(scratch);
    SourceFailureChecks(scratch);
    InstallLifecycleChecks(scratch);
    HdTexturesChecks(scratch);
    LanguagesChecks(scratch);
    ConfigPersistenceChecks(scratch);
    FolderMigrationChecks(scratch);
    SyntheticCopyChecks(scratch);
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_LIFECYCLE_ONLY") != nullptr)
        return g_failures == 0 ? 0 : 1;
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_AUDIT_ONLY") == nullptr)
        InstallCardChecks(scratch);
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_INSTALL_CARD_ONLY") != nullptr)
        return g_failures == 0 ? 0 : 1;
    CollectionChecks(scratch);
    SwapperPairChecks();
    SweepChecks(scratch);
    StarterPackChecks();
    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_AUDIT_ONLY") != nullptr)
        return g_failures == 0 ? 0 : 1;
    PictureChecks(scratch);
    HoldChecks();
    EditChecks();
    UpgradeSheetChecks(scratch);
    PortalChecks(scratch);
    CtrChecks(scratch / "ctr", std::filesystem::absolute(argv[0]).string());
    RacingChecks(scratch, std::filesystem::absolute(argv[0]).string());
    AndroidPackageChecks(scratch);
    WiiUChecks(scratch);
    ConsoleFileChecks(scratch);
    InstallChecks(scratch, noDisc ? "synthetic.iso" : iso.string());
    PrepareChecks(scratch, noDisc ? std::string() : iso.string());
    g_failures += ShellChecks(scratch);
    {
        // A fresh process keeps the collection's fixed location and every data override inside its own scratch folder.
        const std::string folder = std::filesystem::absolute(scratch).string();
        const char* arguments[] = { argv[0], "--channel-switch", folder.c_str(), nullptr };
        SDL_Process* process = SDL_CreateProcess(arguments, false);
        int code = -1;
        if (process == nullptr)
            printf("Online room checks: cannot start %s: %s\n", argv[0], SDL_GetError());
        else
        {
            TestWaitChild(process, TestChildLimitMs, &code);
            SDL_DestroyProcess(process);
        }
        EXPECT(code == 0);
    }
    LauncherControlChecks(scratch);
#if !defined(_WIN32)
    ChildLimitChecks();
    PadWalkChecks(scratch, noDisc ? std::string() : iso.string());
    HideChecks(scratch);
    PhoneChecks(scratch);
    PhoneChecks(scratch, true);
#else
    printf(
        "Pad walk: not run on Windows (its child launcher is started through a POSIX shell); macOS and Linux run it\n");
#endif
    g_failures += SettingsChecks(scratch / "settings");
    g_failures += UninstallChecks(scratch);
    g_failures += PortableChecks(scratch);
    g_failures += SaveTransferChecks(scratch);
    g_failures += VfsChecks(scratch);
    g_failures += DiscCheckChecks(scratch);
    g_failures += RunEditionFileTests();
    LoopingDiscStartChecks(scratch);
    g_failures += LuxImageChecks();
    g_failures += LevelNameChecks(scratch);
    g_failures += ChestsChecks(scratch / "chests");
    g_failures += SingleInstanceChecks(scratch / "instance");
    g_failures += ToyboxLinkChecks(scratch / "toybox-link");
    g_failures += I18nChecks();
    g_failures += TextFitChecks();
    g_failures += SeatRowsChecks();
    g_failures += NameRowChecks();
    g_failures += PadKeyChecks();
    g_failures += UiRenderChecks(scratch / "ui-render");
    g_failures += NavigationChecks();
    g_failures += PadInputChecks();
    g_failures += AccentChecksInChild(argv[0], scratch);
    g_failures += MusicChecks(scratch);
    g_failures += ProfilesChecks(scratch);
    {
        // A denied listening socket must not let a room assertion abort unrelated checks.
        SDL_Environment* environment = SDL_CreateEnvironment(true);
        SDL_SetEnvironmentVariable(environment, "ARKEYAN_LAUNCHER_TEST_ONLINE_ONLY", "1", true);
        const std::string folder = (scratch / "online").string();
        const char* arguments[] = { argv[0], "--no-disc", folder.c_str(), nullptr };
        const SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments);
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        SDL_DestroyEnvironment(environment);
        int code = -1;
        if (process != nullptr)
        {
            TestWaitChild(process, TestChildLimitMs, &code);
            SDL_DestroyProcess(process);
        }
        if (code != 0)
            printf("Online room checks: child exited %d\n", code);
        EXPECT(code == 0);
    }
    g_failures += OnlineUiChecks(scratch / "online-ui");
    g_failures += AchievementChecks();
    SceneChecks(scratch);

    // FIPS 180-4 examples, covering one- and two-block padding.
    auto sha256 = [](std::string_view text) {
        return Sha256Hex({ reinterpret_cast<const uint8_t*>(text.data()), text.size() });
    };
    EXPECT(sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
           "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    EXPECT(sha256(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    printf("Game table: %zu game(s); \"ssa\" = %s, %zu release(s)\n", g_games.size(), game.name, game.releases.size());
    EXPECT(FindGame("unknown") == nullptr);
    // A profile's game hands back only what it changed: an install finished while it ran stays, its own video setting
    // comes back, a key it removed goes.
    {
        const LauncherConfig given = { { "video", { { "scale", "1" }, { "fps", "30" } } },
            { "ssa", { { "iso", "a" } } } };
        LauncherConfig now = given;
        now["install.abc"]["runtime"] = "built";
        now["ssa"]["iso"] = "b";
        const LauncherConfig ended = { { "video", { { "scale", "2" } } }, { "ssa", { { "iso", "a" } } } };
        MergeGameChanges(now, given, ended);
        EXPECT(now["video"]["scale"] == "2" && !now["video"].contains("fps") &&
               now["install.abc"]["runtime"] == "built" && now["ssa"]["iso"] == "b");
    }
    // Cloud Patrol is in the table and the sidebar on a computer, a phone game like Battlegrounds.
    {
        const auto catalog = LauncherGameCatalog({});
        const auto cloud = std::find_if(catalog.begin(), catalog.end(),
            [](const LauncherGameEntry& entry) { return std::string(entry.id) == "cloudpatrol"; });
        const auto battle = std::find_if(catalog.begin(), catalog.end(),
            [](const LauncherGameEntry& entry) { return std::string(entry.id) == "battlegrounds"; });
        EXPECT(FindGame("cloudpatrol") != nullptr && cloud != catalog.end() && battle != catalog.end() &&
               cloud->enabled == battle->enabled && IsPhoneGame("cloudpatrol"));
    }
    const GameInfo* giants = FindGame("giants");
    EXPECT(g_games.size() == 20 && giants != nullptr && std::string(giants->runtime) == "Skylanders Giants" &&
           giants->releases.size() == 1);
    const GameInfo* swapForce = FindGame("swapforce");
    EXPECT(swapForce != nullptr && std::string(swapForce->runtime) == "Skylanders Swap Force" &&
           swapForce->releases.size() == 2 && swapForce->releases[0].titleId == 0x415608E9 &&
           std::string(swapForce->releases[0].defaultXexSha256).size() == 64);
    EXPECT(std::string(
               LauncherTheme::StyleOf("swapforce").fill == LauncherTheme::SwapForceStyle.fill ? "own" : "launcher") ==
               "own" &&
           LauncherTheme::StyleOf("swapforce").fill != LauncherTheme::StyleOf("giants").fill);
    EXPECT(giants != nullptr && giants->releases[0].titleId == 0x415608DA &&
           std::string(giants->releases[0].defaultXexSha256).size() == 64);

    const GameInfo* trapTeam = FindGame("trapteam");
    EXPECT(trapTeam != nullptr && std::string(trapTeam->runtime) == "Skylanders Trap Team" &&
           trapTeam->releases.size() == 2);
    EXPECT(std::string(trapTeam->name) == "Skylanders: Trap Team" &&
           std::string(trapTeam->releases[0].defaultXexSha256) ==
               "f1d2373e4507e21cc371e6f22d02e909602a1b5bc4704896c3c099cc64002a35" &&
           trapTeam->releases[1].mediaId == 0x3AF0B6AF);
    const GameInfo* superChargers = FindGame("superchargers");
    EXPECT(superChargers != nullptr && std::string(superChargers->runtime) == "Skylanders SuperChargers" &&
           std::string(superChargers->name) == "Skylanders: SuperChargers" && superChargers->releases.size() == 2 &&
           superChargers->releases[0].titleId == 0x4156091F &&
           std::string(superChargers->releases[0].defaultXexSha256) ==
               "02ff6672d460c9aaa54e69d584af67a7138c6c93cde5e04b0da4284207be7c61" &&
           superChargers->releases[1].titleId == 0x4156091F && superChargers->releases[1].mediaId == 0x504D9445 &&
           std::string(superChargers->releases[1].label) == "Europe (Fr, Nl)");
    const GameInfo* imaginators = FindGame("imaginators");
    EXPECT(imaginators != nullptr && std::string(imaginators->runtime) == "Skylanders Imaginators" &&
           std::string(imaginators->name) == "Skylanders: Imaginators" && imaginators->releases.size() == 1 &&
           imaginators->releases[0].titleId == 0x41560930 && imaginators->releases[0].mediaId == 0x0133F901 &&
           std::string(imaginators->releases[0].defaultXexSha256) ==
               "1c6d7e05ef6d30ba0b86ff3a810ba115bef3050998254471230cd8c07641d0ac");
    // Every game of the table is shown, and only those; the old SuperChargers switch, on or off, changes nothing.
    LauncherConfig shown;
    auto countEnabled = [](const LauncherConfig& config) {
        size_t count = 0;
        for (const LauncherGameEntry& entry : LauncherGameCatalog(config))
        {
            EXPECT(entry.enabled == (FindEnabledGame(entry.id, config) != nullptr));
            count += entry.enabled ? 1 : 0;
        }
        return count;
    };
    EXPECT(countEnabled(shown) == 10 && FindEnabledGame("superchargers", shown) == superChargers &&
           FindEnabledGame("imaginators", shown) == imaginators &&
           FindEnabledGame("racing", shown) == FindGame("racing"));
    for (const char* old : { "0", "1" })
    {
        shown["launcher"]["experimental_superchargers"] = old;
        const std::string oldIni = (scratch / "experimental.ini").string();
        EXPECT(SaveLauncherConfig(oldIni, shown));
        const LauncherConfig loaded = LoadLauncherConfig(oldIni);
        EXPECT(countEnabled(loaded) == 10 && FindEnabledGame("superchargers", loaded) == superChargers);
    }
    // [launcher] hidden_games: those games leave the catalog and FindEnabledGame; the start falls back on a shown game,
    // and a list hiding every game hides none.
    {
        LauncherConfig hidden;
        hidden["launcher"]["hidden_games"] = "giants,racing";
        const auto catalog = LauncherGameCatalog(hidden);
        EXPECT(catalog.size() == 8 && countEnabled(hidden) == 8 && FindEnabledGame("giants", hidden) == nullptr &&
               FindEnabledGame("racing", hidden) == nullptr && FindEnabledGame("ssa", hidden) == FindGame("ssa") &&
               DefaultGame(hidden) == FindGame("ssa"));
        hidden["launcher"]["hidden_games"] = "ssa";
        EXPECT(DefaultGame(hidden) == FindGame("giants") && FindEnabledGame("ssa", hidden) == nullptr);
        std::string all;
        for (const GameInfo& game : g_games)
            all += std::string(all.empty() ? "" : ",") + game.id;
        hidden["launcher"]["hidden_games"] = all;
        EXPECT(countEnabled(hidden) == 10 && DefaultGame(hidden) == FindGame("ssa"));
        hidden["launcher"]["hidden_games"] = "giants,racing";
        EXPECT(HiddenGamesWith(hidden, "ssa", true) == "ssa,giants,racing" &&
               HiddenGamesWith(hidden, "giants", false) == "racing" && HiddenGamesWith({}, "giants", true) == "giants");
        // One switch for a game's editions, listed under the first one's id.
        hidden["launcher"]["hidden_games"] = "superchargers";
        EXPECT(countEnabled(hidden) == 9 && FindEnabledGame("superchargers", hidden) == nullptr &&
               FindEnabledGame("superchargers_wiiu", hidden) == nullptr &&
               HiddenGamesWith({}, "superchargers_wiiu", true) == "superchargers" &&
               HiddenGamesWith(hidden, "superchargers_wiiu", false).empty());
    }
    EXPECT(datadir::GameFolderName("superchargers") == "SuperChargers" &&
           datadir::GameFolderName("imaginators") == "Imaginators");
    EXPECT(LauncherTheme::StyleOf("superchargers").fill == LauncherTheme::SuperChargersStyle.fill &&
           LauncherTheme::StyleOf("imaginators").fill == LauncherTheme::ImaginatorsStyle.fill);
    EXPECT(!GameKeys("imaginators").empty() &&
           !GameKeys("superchargers").empty()); // each its own list (settings_test.cpp)
    EXPECT(LauncherTheme::StyleOf("trapteam").fill == LauncherTheme::TrapTeamStyle.fill);
    EXPECT(datadir::GameFolderName("trapteam") == "TrapTeam");
    EXPECT(datadir::GameFolderName("lostislands") == "LostIslands");
    EXPECT(datadir::GameFolderName("cloudpatrol") == "CloudPatrol");

    // The per-game video contract round-trips the fallback without changing another game's choice.
    {
        LauncherConfig fallback;
        for (const char* id : { "ssa", "giants", "swapforce", "trapteam" })
        {
            const std::string section = GameVideoSection(id);
            EXPECT(
                launcher_ui::ParseBool(launcher_ui::SettingGet(fallback, section.c_str(), "fps_auto_fallback", "1")));
            fallback[section]["fps_limit"] = "60";
            fallback[section]["fps_auto_fallback"] = "0";
        }
        const auto path = scratch / "fps-fallback.ini";
        EXPECT(SaveLauncherConfig(path.string(), fallback));
        EXPECT(LoadLauncherConfig(path.string()) == fallback);
        fallback[GameVideoSection("ssa")]["fps_auto_fallback"] = "1";
        EXPECT(fallback[GameVideoSection("giants")]["fps_auto_fallback"] == "0");
    }

    TestUnsetEnv("ARKEYAN_LAUNCHER_WINDOW_TITLE");
    EXPECT(LauncherWindowTitle() == "Arkeyan Launcher");
    TestSetEnv("ARKEYAN_LAUNCHER_WINDOW_TITLE", "Arkeyan Launcher - 123");
    EXPECT(LauncherWindowTitle() == "Arkeyan Launcher - 123");
    TestSetEnv("ARKEYAN_LAUNCHER_WINDOW_TITLE", "");
    EXPECT(LauncherWindowTitle() == "Arkeyan Launcher");
    TestUnsetEnv("ARKEYAN_LAUNCHER_WINDOW_TITLE");

    // The Controller list: Automatic or Separated, writing the [input] device the game reads, and read back from it;
    // the values from before 0.10.0 read as one of the two.
    {
        using launcher_ui::DeviceChoice, launcher_ui::DeviceChoiceSettings;
        using Settings = std::vector<std::pair<std::string, std::string>>;
        EXPECT(std::size(launcher_ui::DeviceChoices) == 2 &&
               launcher_ui::DeviceChoices[0].value == std::string("auto") &&
               launcher_ui::DeviceChoices[1].value == std::string("separated"));
        EXPECT((DeviceChoiceSettings("auto") == Settings{ { "device", "auto" }, { "keyboard_player", "shared" } }));
        EXPECT((DeviceChoiceSettings("separated") ==
                Settings{ { "device", "separated" }, { "keyboard_player", "shared" } }));
        EXPECT(DeviceChoice("auto", "shared") == "auto" && DeviceChoice("auto", "") == "auto");
        EXPECT(DeviceChoice("separated", "shared") == "separated");
        // The two-player entries.
        EXPECT(DeviceChoice("auto", "player1") == "separated" && DeviceChoice("auto", "player2") == "separated");
        // One device: Automatic, which reads it too.
        EXPECT(DeviceChoice("keyboard", "shared") == "auto" && DeviceChoice("gamepad", "player2") == "auto");
        EXPECT(DeviceChoice("bad", "shared") == "auto");
    }

    if (!noDisc)
        g_failures += LevelNameDiscChecks();
    if (noDisc)
    {
        for (const char* mode : { "backups", "sheet", "drag", "trophy", "vehicle", "swapper-edit", "seat-add",
                 "add-later", "sort", "pictures", "notes", "migration", "catalogue", "data", "uninstall", "paths",
                 "select", "shelf-refresh", "portal-toys-page", "recomplauncher" })
        {
            const std::string root = (scratch / "review-ui" / mode).string();
            const char* arguments[] = { argv[0], "--review-ui", root.c_str(), mode, nullptr };
            SDL_Process* process = SDL_CreateProcess(arguments, false);
            int code = -1;
            EXPECT(process != nullptr);
            if (process != nullptr)
            {
                EXPECT(TestWaitChild(process, TestChildLimitMs, &code) && code == 0);
                SDL_DestroyProcess(process);
            }
        }
        for (const std::string id :
            { "ssa_wiiu", "superchargers_wiiu", "ssa_3ds", "racing", "battlegrounds", "lostislands" })
        {
            const std::string root = (scratch / (id + "-pages")).string();
            const char* arguments[] = { argv[0], "--game-pages", root.c_str(), id.c_str(), nullptr };
            SDL_Process* process = SDL_CreateProcess(arguments, false);
            int code = -1;
            EXPECT(process != nullptr);
            if (process != nullptr)
            {
                EXPECT(TestWaitChild(process, TestChildLimitMs, &code) && code == 0);
                SDL_DestroyProcess(process);
            }
        }
        // The graphics API row on the real Video tab, then the tab on a GPU without BC textures, each in a child (one
        // ImGui context per process).
        for (const char* page : { "--gpu-backend-page", "--no-bc-page" })
        {
            const std::string root = (scratch / (page + 2)).string();
            const char* arguments[] = { argv[0], page, root.c_str(), "trapteam", nullptr };
            SDL_Process* process = SDL_CreateProcess(arguments, false);
            int code = -1;
            EXPECT(process != nullptr);
            if (process != nullptr)
            {
                EXPECT(TestWaitChild(process, TestChildLimitMs, &code) && code == 0);
                SDL_DestroyProcess(process);
            }
        }
        std::filesystem::remove_all(scratch);
        printf(g_failures == 0 ? "All launcher checks passed (no disc image)\n"
                               : "%d launcher check(s) failed (no disc image)\n",
            g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    printf("Player's disc image:\n");
    auto start = Clock::now();
    EXPECT(Check(iso) == GameSourceStatus::Ok);
    EXPECT(CheckGameSource(iso.string(), game).xexSha256 == game.releases[0].defaultXexSha256);
    {
        art::DiscLanguages held = CheckGameSource(iso.string(), game).languages;
        printf("Spyro's Adventure languages: text %s, voices %s\n", art::JoinLanguages(held.text).c_str(),
            art::JoinLanguages(held.voice).c_str());
        EXPECT(held.text.size() == 10 && held.voice.size() == 10);
    }
    if (const char* europeIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_SWAPFORCE_EU_ISO");
        europeIso != nullptr && FindGame("swapforce") != nullptr)
    {
        GameSourceCheck europe = CheckGameSource(europeIso, *FindGame("swapforce"));
        printf("Swap Force (Europe) languages: text %s, voices %s\n", art::JoinLanguages(europe.languages.text).c_str(),
            art::JoinLanguages(europe.languages.voice).c_str());
        EXPECT(europe.status == GameSourceStatus::Ok && art::JoinLanguages(europe.languages.text) == "es,it" &&
               art::JoinLanguages(europe.languages.voice) == "es,it");
    }
    // A Trap Team disc (ARKEYAN_LAUNCHER_TEST_TRAPTEAM_ISO) and the languages it holds (ARKEYAN_LAUNCHER_TEST_TRAPTEAM_LANGUAGES, "fr,nl"):
    // the text and the voices, read from the entries of its archives.
    if (const char* trapIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_TRAPTEAM_ISO");
        trapIso != nullptr && FindGame("trapteam") != nullptr)
    {
        GameSourceCheck trap = CheckGameSource(trapIso, *FindGame("trapteam"));
        printf("Trap Team languages: text %s, voices %s\n", art::JoinLanguages(trap.languages.text).c_str(),
            art::JoinLanguages(trap.languages.voice).c_str());
        const char* expected = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_TRAPTEAM_LANGUAGES");
        EXPECT(trap.status == GameSourceStatus::Ok && expected != nullptr &&
               art::JoinLanguages(trap.languages.text) == expected &&
               art::JoinLanguages(trap.languages.voice) == expected);
    }
    // SuperChargers' European disc (ARKEYAN_LAUNCHER_TEST_SUPERCHARGERS_ISO) holds English and German, its French and Dutch
    // one (ARKEYAN_LAUNCHER_TEST_SUPERCHARGERS_FR_NL_ISO, a release of its own) and Imaginators' French and Dutch one
    // (ARKEYAN_LAUNCHER_TEST_IMAGINATORS_ISO) French and Dutch: archives/<name>_<code>.pak, text and voices.
    for (const auto& [variable, id, expected, release] :
        { std::tuple{ "ARKEYAN_LAUNCHER_TEST_SUPERCHARGERS_ISO", "superchargers", "en,de", size_t(0) },
            std::tuple{ "ARKEYAN_LAUNCHER_TEST_SUPERCHARGERS_FR_NL_ISO", "superchargers", "fr,nl", size_t(1) },
            std::tuple{ "ARKEYAN_LAUNCHER_TEST_IMAGINATORS_ISO", "imaginators", "fr,nl", size_t(0) } })
        if (const char* later = arkeyanenv::Get(variable))
        {
            GameSourceCheck check = CheckGameSource(later, *FindGame(id));
            printf("%s: %s, text %s, voices %s\n", id, check.message.empty() ? "verified" : check.message.c_str(),
                art::JoinLanguages(check.languages.text).c_str(), art::JoinLanguages(check.languages.voice).c_str());
            EXPECT(check.status == GameSourceStatus::Ok && release < FindGame(id)->releases.size() &&
                   check.xexSha256 == FindGame(id)->releases[release].defaultXexSha256 &&
                   art::JoinLanguages(check.languages.text) == expected &&
                   art::JoinLanguages(check.languages.voice) == expected);
        }
    printf("  verified in %lld ms\n", milliseconds(start));

    {
        // Another edition of the same game code: the player's default.xex under another media ID, version and region.
        DiscFileSystem source;
        EXPECT(source.Open(iso.string().c_str()));
        std::vector<uint8_t> xex = source.ReadAll("default.xex");
        auto be32 = [&](size_t at) {
            return uint32_t(xex[at]) << 24 | uint32_t(xex[at + 1]) << 16 | uint32_t(xex[at + 2]) << 8 | xex[at + 3];
        };
        size_t info = 0;
        for (uint32_t i = 0; i < be32(0x14); i++)
            if (be32(0x18 + i * 8) == 0x00040006)
                info = be32(0x18 + i * 8 + 4);
        EXPECT(info != 0);
        Put32BE(&xex[info], 0x1234ABCD);
        Put32BE(&xex[info + 4], 0x0000000E);
        Put32BE(&xex[be32(0x10) + 0x178], 0x000000FF);
        const std::filesystem::path edition = scratch / "header_only_edition.iso";
        WriteDiscImage(edition, "default.xex", xex);
        GameSourceCheck accepted = CheckGameSource(edition.string(), game);
        EXPECT(accepted.status == GameSourceStatus::Ok && accepted.xexSha256 == Sha256Hex(xex) &&
               accepted.languages.text.empty());
        // The same header over other code (one byte of its data changed): refused, its details say the code differs.
        xex[be32(0x08) + (xex.size() - be32(0x08)) / 2] ^= 0x5A;
        WriteDiscImage(edition, "default.xex", xex);
        GameSourceCheck refused = CheckGameSource(edition.string(), game);
        EXPECT(refused.status == GameSourceStatus::WrongVersion &&
               refused.discDetails.find("Loaded image: ") != std::string::npos);
        std::filesystem::remove(edition);
        printf("A header-only edition is accepted; other code is refused\n");
    }

    DiscFileSystem disc;
    EXPECT(disc.Open(iso.string().c_str()));
    start = Clock::now();
    TitleMetadata metadata = ReadTitleMetadata(disc.ReadAll("default.xex"));
    const std::vector<uint8_t>& png = metadata.iconPng;
    bool isPng = png.size() > 24 && memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8) == 0;
    EXPECT(!metadata.name.empty());
    EXPECT(metadata.titleId == 0x415608AB);
    EXPECT(isPng);
    if (isPng)
    {
        auto be32 = [&](size_t offset) {
            return uint32_t(png[offset]) << 24 | png[offset + 1] << 16 | png[offset + 2] << 8 | png[offset + 3];
        };
        printf("  XDBF title name \"%s\", icon PNG %ux%u (%zu bytes), read in %lld ms (kept in memory only)\n",
            metadata.name.c_str(), be32(16), be32(20), png.size(), milliseconds(start));
    }

    // The game's pictures (shared/art/game_art.h), into a scratch data folder: logo, background, title icon, portraits.
    auto artChecks = [&](const char* id, const std::string& image, int minimumPortraits, size_t achievementCount) {
        DiscFileSystem gameDisc;
        EXPECT(gameDisc.Open(image.c_str()));
        TitleMetadata meta = ReadTitleMetadata(gameDisc.ReadAll("default.xex"));
        LauncherAssets::Provider provider;
        provider.Init(id);
        auto began = Clock::now();
        provider.ExtractFromDisc(gameDisc, meta);
        long long first = milliseconds(began);
        art::Extraction found = art::Extract(id, art::ReadFrom(gameDisc), {}, art::Portraits);
        printf("  %s: logo %s, background %s, title icon %s, %d portraits, read in %lld ms\n", id,
            provider.Get(LauncherAssets::Role::Logo).valid ? "yes" : "NO",
            provider.Get(LauncherAssets::Role::HeroBackground).valid ? "yes" : "NO",
            provider.Get(LauncherAssets::Role::TitleIcon).valid ? "yes" : "NO", found.portraits, first);
        EXPECT(
            provider.Get(LauncherAssets::Role::Logo).valid && provider.Get(LauncherAssets::Role::HeroBackground).valid);
        EXPECT(provider.Get(LauncherAssets::Role::TitleIcon).valid &&
               LauncherAssets::Cached(id, LauncherAssets::Role::Logo).valid);
        EXPECT(found.portraits >= minimumPortraits);
        // The cards' element icons, which the collection then finds (a disc in the element's colour until then).
        const int icons = art::Extract(id, art::ReadFrom(gameDisc), {}, art::Icons).icons;
        printf("  %s: %d card icons\n", id, icons);
        EXPECT(icons >= 8 && !collection::ElementIconPath(id, collection::Element::Fire).empty());
        // The scenes of the launcher's backgrounds: every one of the manifest's is on the disc, read once.
        auto scenesBegan = Clock::now();
        art::ExtractScenes(id, art::ReadFrom(gameDisc));
        size_t cachedScenes = 0;
        for (const std::string& name : art::SceneNames(id))
            cachedScenes += !art::CachedScene(id, name).empty();
        printf("  %s: %zu of %zu scenes, read in %lld ms\n", id, cachedScenes, art::SceneNames(id).size(),
            milliseconds(scenesBegan));
        EXPECT(cachedScenes == art::SceneNames(id).size() && art::ScenesRead(id));
        // The achievements the disc check caches (game_progress.h), then what the game recorded: its own data folder, not ARKEYAN_SAVE_DIR.
        {
            const char* saveDir = getenv("ARKEYAN_SAVE_DIR");
            std::string savedSaveDir = saveDir != nullptr ? saveDir : "";
            TestUnsetEnv("ARKEYAN_SAVE_DIR");
            std::filesystem::path cache = AchievementCacheFolder(id);
            std::vector<uint8_t> xex = gameDisc.ReadAll("default.xex");
            EXPECT(!cache.empty() && !achievements::CacheIsCurrent(cache, "k") &&
                   achievements::WriteCache(cache, "k", xex) && achievements::CacheIsCurrent(cache, "k"));
            GameProgress fresh = ReadGameProgress(id, "en");
            size_t pictures = std::count_if(
                fresh.rows.begin(), fresh.rows.end(), [](const AchievementRow& row) { return !row.image.empty(); });
            printf("  %s: %zu achievements, gamerscore %u, %zu pictures\n", id, fresh.rows.size(),
                fresh.totalGamerscore, pictures);
            EXPECT(fresh.hasList && fresh.rows.size() == achievementCount && fresh.totalGamerscore == 1000 &&
                   fresh.unlocked == 0 && pictures == achievementCount);
            EXPECT(fresh.play.totalSeconds == 0 && fresh.play.sessions == 0);
            if (fresh.rows.size() >= 3)
            {
                std::filesystem::path folder = progress::Folder(id);
                EXPECT(progress::WriteUnlock(folder, fresh.rows[0].id, 1000) &&
                       progress::WriteUnlock(folder, fresh.rows[2].id, 2000));
                EXPECT(progress::WritePlayTime(folder, { 3700, 5000, 2 }));
                GameProgress played = ReadGameProgress(id, "en");
                EXPECT(played.unlocked == 2 && played.rows[0].unlocked && played.rows[0].time == 1000 &&
                       !played.rows[1].unlocked && played.rows[2].unlocked);
                EXPECT(played.gamerscore == fresh.rows[0].gamerscore + fresh.rows[2].gamerscore &&
                       played.play.totalSeconds == 3700 && played.play.sessions == 2);
                EXPECT(played.rows[0].description == fresh.rows[0].description || !played.rows[0].description.empty());
                GameProgress french = ReadGameProgress(id, "fr");
                size_t differ = 0;
                for (size_t i = 0; i < french.rows.size() && i < played.rows.size(); i++)
                    differ += french.rows[i].name != played.rows[i].name;
                EXPECT(french.rows.size() == achievementCount && french.unlocked == 2 && differ > 0);
            }
            if (!savedSaveDir.empty())
                TestSetEnv("ARKEYAN_SAVE_DIR", savedSaveDir.c_str());
        }
        if (std::string_view(id) == "swapforce")
            return;
        // The upgrades' names, read with the pictures (shared/collection/upgrades.h): Spyro's list from the disc.
        collection::UpgradeTable spyro = collection::Upgrades(*collection::Catalogue::Get().Find(16), id, "fr");
        printf("  %s: upgrades from the disc %s, Spyro's first: %s\n", id, spyro.fromDisc ? "yes" : "NO",
            spyro.upgrades.empty() ? "-" : spyro.upgrades[0].name.c_str());
        EXPECT(spyro.fromDisc && spyro.upgrades.size() >= 11 &&
               spyro.upgrades[0].bit == collection::UpgradePathChosenBit + 2);
        // The disc's other languages are kept too: the launcher asks in its own (German differs from English and French).
        std::string english = collection::Upgrades(*collection::Catalogue::Get().Find(16), id, "en").upgrades[0].name;
        for (const char* language : { "de", "es", "it", "nl", "sv", "no", "da", "fi", "pt" })
        {
            if (std::string_view(language) == "pt" && std::string_view(id) != "giants")
                continue; // Giants' disc is the one with Portuguese
            collection::UpgradeTable other = collection::Upgrades(*collection::Catalogue::Get().Find(16), id, language);
            printf("  %s: upgrades in %s: %s\n", id, language,
                other.upgrades.empty() ? "-" : other.upgrades[0].name.c_str());
            EXPECT(!other.upgrades.empty() && other.upgrades[0].name != english);
        }
    };
    printf("Disc pictures:\n");
    std::string dataBefore = getenv("ARKEYAN_DATA") != nullptr ? getenv("ARKEYAN_DATA") : "";
    TestSetEnv("ARKEYAN_DATA", (scratch / "art-data").string().c_str());
    artChecks("ssa", iso.string(), 70, 38);
    if (const char* giantsIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO"); giantsIso != nullptr)
    {
        artChecks("giants", giantsIso, 123, 45);
        // The rule for a toy: the newest cached game's picture, independent of the viewed game.
        const collection::Toy* eruptor = collection::Catalogue::Get().Find(9);
        const collection::Toy* jetVac = collection::Catalogue::Get().Find(100);
        EXPECT(eruptor != nullptr && jetVac != nullptr);
        if (eruptor != nullptr && jetVac != nullptr)
        {
            EXPECT(collection::PortraitPath("ssa", *eruptor).ends_with("eruptor.png"));
            EXPECT(collection::PortraitPath("giants", *eruptor).ends_with("eruptor.png"));
            EXPECT(collection::PortraitPath("giants", *eruptor, 0x1206).ends_with("eruptor_lightcore.png"));
            EXPECT(collection::PortraitPath("ssa", *jetVac).ends_with("eagle.png"));
        }
    }
    if (const char* swapIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_SWAPFORCE_ISO"); swapIso != nullptr)
    {
        artChecks("swapforce", swapIso, 150, 39);
        // Swap Force's own toys have cached art here.
        const collection::Toy* doomTop = collection::Catalogue::Get().Find(2003);
        EXPECT(doomTop != nullptr && !collection::PortraitPath("swapforce", *doomTop).empty());
        EXPECT(
            std::filesystem::exists(scratch / "art-data" / "SwapForce" / "portraits")); // the data folder is SwapForce/
        // A swapper's movement icon as the game's HUD shows it: the black symbol on the yellow hexagon.
        for (const char* name : { "swap_climber", "swap_bouncer", "swap_teleporter" })
        {
            collection::Image icon =
                collection::LoadPng((art::IconFolder("swapforce") / (std::string(name) + ".png")).string());
            size_t opaque = 0, yellow = 0, black = 0;
            for (uint32_t pixel : icon.rgba)
            {
                if ((pixel >> 24) < 128)
                    continue;
                const uint32_t r = pixel & 0xFF, g = pixel >> 8 & 0xFF, b = pixel >> 16 & 0xFF;
                opaque++;
                yellow += r > 140 && g > 120 && b < 120;
                black += r < 64 && g < 64 && b < 64;
            }
            printf("  swapforce: %s %dx%d, %zu opaque, %zu yellow, %zu black\n", name, icon.width, icon.height, opaque,
                yellow, black);
            EXPECT(!icon.Empty() && opaque * 10 >= icon.rgba.size() * 4 && yellow * 10 >= opaque * 3 &&
                   black * 20 >= opaque);
        }
    }
    if (const char* imaginatorsIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_IMAGINATORS_ISO");
        imaginatorsIso != nullptr)
    {
        DiscFileSystem gameDisc;
        EXPECT(gameDisc.Open(imaginatorsIso));
        // Imaginators' logo is one solid piece: no see-through gap across the words (the cut that broke
        // the lower word left the background showing between and under its letters).
        art::Image logo;
        EXPECT(art::ReadLogo("imaginators", art::ReadFrom(gameDisc), logo) && logo.width > 100 && logo.height > 50);
        size_t band = 0, solid = 0;
        for (uint32_t y = logo.height * 2 / 5; y < logo.height * 9 / 10; y++)
            for (uint32_t x = logo.width * 3 / 20; x < logo.width * 17 / 20; x++)
                band++, solid += (logo.rgba[size_t(y) * logo.width + x] >> 24) == 0xFF;
        printf("  imaginators: logo %ux%u, %zu of %zu pixels of the words' band opaque\n", logo.width, logo.height,
            solid, band);
        EXPECT(band > 0 && solid * 100 >= band * 98);
        // A Sensei's class icon is the badge's glyph alone: nothing of the badge's lit rim past the dark ring around the
        // glyph, nor of the frame's grey highlight inside it (an arc at the top left).
        EXPECT(art::Extract("imaginators", art::ReadFrom(gameDisc), {}, art::Icons).icons >= 11);
        for (const char* name : { "class_ninja", "class_knight", "class_sorcerer", "class_quickshot" })
        {
            collection::Image icon =
                collection::LoadPng((art::IconFolder("imaginators") / (std::string(name) + ".png")).string());
            size_t rim = 0, glyph = 0, arc = 0;
            for (int y = 0; y < icon.height; y++)
                for (int x = 0; x < icon.width; x++)
                {
                    if ((icon.rgba[size_t(y) * icon.width + x] >> 24) <= 32)
                        continue;
                    const float dx = float(x) + 0.5f - float(icon.width) / 2,
                                dy = float(y) + 0.5f - float(icon.height) / 2;
                    const float distance = std::sqrt(dx * dx + dy * dy) / (float(icon.width) / 2);
                    (distance > 0.64f ? rim : glyph)++;
                    arc += distance >= 0.49f && dx < 0 && dy < 0 && std::fabs(dx - dy) < float(icon.width) / 5;
                }
            printf("  imaginators: %s %dx%d, %zu glyph, %zu rim and %zu arc pixels\n", name, icon.width, icon.height,
                glyph, rim, arc);
            EXPECT(!icon.Empty() && glyph > 100 && rim == 0 && arc < 60);
        }
    }
    if (dataBefore.empty())
        TestUnsetEnv("ARKEYAN_DATA");
    else
        TestSetEnv("ARKEYAN_DATA", dataBefore.c_str());

    WriteFile(scratch / "locked.iso", RandomBytes(4096));
    std::filesystem::permissions(scratch / "locked.iso", std::filesystem::perms::none);
    EXPECT(Check(scratch / "locked.iso") == GameSourceStatus::Unreadable);
    std::filesystem::permissions(scratch / "locked.iso", std::filesystem::perms::owner_all);

    printf("Damaged copies of the player's image:\n");
    for (int i = 3; i < argc; i++)
    {
        GameSourceStatus status = Check(argv[i]);
        EXPECT(status != GameSourceStatus::Ok);
    }

    // The Giants disc (optional: ARKEYAN_LAUNCHER_TEST_GIANTS_ISO): its own game accepts it, Spyro's Adventure says it is another game.
    if (const char* giantsIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO");
        giantsIso != nullptr && giants != nullptr)
    {
        printf("Giants disc image:\n");
        GameSourceCheck own = CheckGameSource(giantsIso, *giants);
        EXPECT(own.status == GameSourceStatus::Ok && own.xexSha256 == giants->releases[0].defaultXexSha256);
        EXPECT(CheckGameSource(giantsIso, game).status == GameSourceStatus::WrongGame);
        EXPECT(CheckGameSource(iso.string(), *giants).status == GameSourceStatus::WrongGame);
        printf("Giants languages: text %s, voices %s\n", art::JoinLanguages(own.languages.text).c_str(),
            art::JoinLanguages(own.languages.voice).c_str());
        EXPECT(own.languages.text.size() == 12 && own.languages.voice.size() == 12);
        printf("Switching games in the window:\n");
        SwitchChecks(scratch, iso.string(), giantsIso);
        printf("The sidebar line through an install and an update:\n");
        SidebarChecks(scratch, iso.string(), giantsIso);
    }
    if (const char* swapIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_SWAPFORCE_ISO");
        swapIso != nullptr && swapForce != nullptr)
    {
        printf("Swap Force disc image:\n");
        GameSourceCheck own = CheckGameSource(swapIso, *swapForce);
        EXPECT(own.status == GameSourceStatus::Ok && own.xexSha256 == swapForce->releases[0].defaultXexSha256);
        printf("Swap Force (USA) languages: text %s, voices %s\n", art::JoinLanguages(own.languages.text).c_str(),
            art::JoinLanguages(own.languages.voice).c_str());
        EXPECT(art::JoinLanguages(own.languages.text) == "en,fr" && art::JoinLanguages(own.languages.voice) == "en,fr");
        EXPECT(CheckGameSource(swapIso, game).status == GameSourceStatus::WrongGame);
        if (giants != nullptr)
            EXPECT(CheckGameSource(swapIso, *giants).status == GameSourceStatus::WrongGame);
        EXPECT(CheckGameSource(iso.string(), *swapForce).status == GameSourceStatus::WrongGame);
        if (const char* giantsIso = arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO"); giantsIso != nullptr)
            EXPECT(CheckGameSource(giantsIso, *swapForce).status == GameSourceStatus::WrongGame);
        printf("  accepted by its own game, refused by the others\n");
    }
    printf("The kit follows the launcher:\n");
    KitFlowChecks(scratch, iso.string(),
        arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO") != nullptr
            ? arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO")
            : "");
    printf("Copy the game data:\n");
    g_failures += CopyChecks(scratch, iso.string(),
        arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO") != nullptr
            ? arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_GIANTS_ISO")
            : "");
    printf("The seats' X in the window:\n");
    SeatXChecks(scratch);
    NavChecks(scratch, iso.string());
    RunningChecks(scratch, iso.string());
    printf("Command line without UI:\n");
    EXPECT(ResolveHeadless({ iso.string() }) == iso.string());
    EXPECT(ResolveHeadless({ "--select-iso", iso.string() }) == iso.string());
    EXPECT(ResolveHeadless({}).empty());
    EXPECT(ResolveHeadless({ (scratch / "random.iso").string() }).empty());

    printf("Launcher catalog and display helpers:\n");
    auto catalog = LauncherGameCatalog();
    EXPECT(catalog.size() == 10); // the nine playable games and Cloud Patrol
    EXPECT(std::string(catalog.front().id) == "ssa");
    EXPECT(catalog.front().enabled);
    EXPECT(std::string(catalog.front().name) == "Spyro's Adventure");
    size_t enabledEntries = 0;
    for (const LauncherGameEntry& entry : catalog)
    {
        EXPECT(entry.id != nullptr && *entry.id != '\0');
        EXPECT(entry.name != nullptr && *entry.name != '\0');
        EXPECT(entry.accent != 0);
        enabledEntries += entry.enabled ? 1 : 0;
    }
    EXPECT(enabledEntries == 9);

    LauncherConfig helperConfig;
    // The game reads "[ssa] language" / "voice_language" (codes); the labels name them, unknown codes stay as they are.
    EXPECT(LauncherLanguageLabel(helperConfig, game) == "English");
    EXPECT(LauncherVoiceLabel(helperConfig, game) == "English");
    helperConfig["ssa"]["language"] = "fr";
    EXPECT(LauncherLanguageLabel(helperConfig, game) == "Français");
    helperConfig["ssa"]["voice_language"] = "sv";
    EXPECT(LauncherVoiceLabel(helperConfig, game) == "Svenska");
    helperConfig["ssa"]["language"] = "pt-BR";
    EXPECT(LauncherLanguageLabel(helperConfig, game) == "pt-BR");
    helperConfig["ssa"]["language"] = "fr";
    helperConfig["ssa"]["voice_language"].clear();
    EXPECT(LauncherVoiceLabel(helperConfig, game) == "Français"); // nothing chosen: the voices follow the text
    helperConfig["ssa"]["language"].clear();
    // Giants: twelve languages on its disc; its voices follow the text until one is chosen.
    const GameInfo& giantsGame = *FindGame("giants");
    EXPECT(LauncherVoiceLabel(helperConfig, giantsGame) == "English");
    helperConfig["giants"]["language"] = "es-419";
    EXPECT(LauncherLanguageLabel(helperConfig, giantsGame) == "Español (Latinoamérica)" &&
           LauncherVoiceLabel(helperConfig, giantsGame) == "Español (Latinoamérica)");
    helperConfig["giants"]["voice_language"] = "pt";
    EXPECT(LauncherVoiceLabel(helperConfig, giantsGame) == "Português");
    helperConfig["giants"]["language"].clear();
    helperConfig["giants"]["voice_language"].clear();
    const char* const giantsCodes[] = { "en", "fr", "de", "es", "es-419", "it", "nl", "pt", "sv", "no", "da", "fi" };
    EXPECT(std::size(launcher_ui::GiantsLanguageChoices) == std::size(giantsCodes));
    for (size_t i = 0; i < std::size(giantsCodes); i++)
        EXPECT(std::string(launcher_ui::GiantsLanguageChoices[i].value) == giantsCodes[i]);
    // Widescreen: the values the game reads for [video] aspect, auto first (the default).
    const char* const aspectValues[] = { "auto", "fill", "16:9" };
    EXPECT(std::size(launcher_ui::AspectChoices) == std::size(aspectValues));
    for (size_t i = 0; i < std::min(std::size(aspectValues), std::size(launcher_ui::AspectChoices)); i++)
        EXPECT(std::string(launcher_ui::AspectChoices[i].value) == aspectValues[i]);

    EXPECT(!LauncherFullscreen(helperConfig));
    helperConfig["launcher"]["fullscreen"] = "YES";
    EXPECT(LauncherFullscreen(helperConfig));
    helperConfig["launcher"]["fullscreen"] = "0";
    EXPECT(!LauncherFullscreen(helperConfig));
    helperConfig["launcher"]["fullscreen"].clear();
    helperConfig[""]["fullscreen"] = "on";
    EXPECT(LauncherFullscreen(helperConfig));

    EXPECT(LauncherFormatSize(0) == "0 bytes");
    EXPECT(LauncherFormatSize(1023) == "1023 bytes");
    EXPECT(LauncherFormatSize(1024) == "1 KB");
    EXPECT(LauncherFormatSize(5 * 1024) == "5 KB");
    EXPECT(LauncherFormatSize(5ull * 1024 * 1024) == "5 MB");
    EXPECT(LauncherFormatSize(2ull * 1024 * 1024 * 1024) == "2.0 GB");
    EXPECT(LauncherFormatSize(8738846720ull) == "8.1 GB");

    EXPECT(LauncherMiddleEllipsis("hello", 10) == "hello");
    EXPECT(LauncherMiddleEllipsis("hello", 5) == "hello");
    EXPECT(LauncherMiddleEllipsis("abcdefghij", 3) == "abc");
    EXPECT(LauncherMiddleEllipsis("abcdefghij", 7) == "ab...ij");
    EXPECT(LauncherMiddleEllipsis("d\xc3\xa9j\xc3\xa0 vu's.iso", 9) == "d\xc3\xa9j...iso");
    std::string longPath = "/Volumes/USB disk/Giants [Disc] #1 = a very long name.iso";
    std::string shortened = LauncherMiddleEllipsis(longPath, 20);
    EXPECT(shortened.size() < longPath.size());
    EXPECT(shortened.find("...") != std::string::npos);
    EXPECT(shortened.rfind(".iso") == shortened.size() - 4);

    EXPECT(LauncherDisplayName("Skylanders: Spyro's Adventure", game) == "Skylanders: Spyro's Adventure");
    EXPECT(LauncherDisplayName("", game) == game.name);

    printf("Settings file:\n");
    LauncherConfig config;
    config[""]["version"] = "1";
    config["ssa"]["iso"] = iso.string();
    config["giants"]["iso"] = "/Volumes/USB disk/Giants [Disc] #1 = d\xc3\xa9j\xc3\xa0 vu's.iso";
    std::filesystem::path settings = scratch / "launcher.ini";
    EXPECT(SaveLauncherConfig(settings.string(), config));
    EXPECT(LoadLauncherConfig(settings.string()) == config);
    std::ifstream saved(settings);
    printf("%s", std::string(std::istreambuf_iterator<char>(saved), {}).c_str());

    std::string handEdited =
        "# comment\r\n  [ ssa ]  \r\n\r\n iso = /a b/c.iso \r\n; other\r\nnot a pair\r\n[empty]\r\n";
    WriteFile(scratch / "edited.ini", { handEdited.begin(), handEdited.end() });
    LauncherConfig edited = LoadLauncherConfig((scratch / "edited.ini").string());
    EXPECT(edited.size() == 1 && edited["ssa"].size() == 1 && edited["ssa"]["iso"] == "/a b/c.iso");
    EXPECT(LoadLauncherConfig((scratch / "missing.ini").string()).empty());
    {
        std::ofstream((scratch / "bom.ini").string(), std::ios::binary) << "\xEF\xBB\xBF[launcher]\nlanguage=fr\n";
    }
    EXPECT(LoadLauncherConfig((scratch / "bom.ini").string())["launcher"]["language"] ==
           "fr"); // a byte order mark hides nothing

    LauncherConfig video;
    video["video"]["aspect"] = "16:9";
    video["video"]["texture_packs"] = "0";
    video["video"]["texture_dump"] = "1";
    EXPECT(SaveLauncherConfig(settings.string(), video));
    LauncherConfig videoBack = LoadLauncherConfig(settings.string());
    EXPECT(videoBack["video"]["aspect"] == "16:9" && videoBack["video"]["texture_packs"] == "0" &&
           videoBack["video"]["texture_dump"] == "1");

    if (arkeyanenv::Get("ARKEYAN_LAUNCHER_TEST_KEEP") == nullptr)
        std::filesystem::remove_all(scratch);
    printf(g_failures == 0 ? "All launcher checks passed\n" : "%d launcher check(s) failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}

int main(int argc, char** argv)
{
    // Unbuffered: a check that ends the process early still leaves every line before it in the log.
    setvbuf(stdout, nullptr, _IONBF, 0);
    // The Windows Defender notice would hold every scripted install and update on Windows (defender_notice.cpp).
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_NO_DEFENDER_NOTICE", "1", true);
    // The graphics card check starts the launcher again: this program is not it (gpu_warning.cpp).
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_NO_GPU_CHECK", "1", true);
    try
    {
        return RunChecks(argc, argv);
    }
    catch (const std::exception& error)
    {
        // A check that throws (a file system call on one system) says what threw instead of ending the process silently.
        fprintf(stderr, "FAIL: uncaught exception: %s\n", error.what());
        return 1;
    }
}

#include "online_ui_test.cpp"
