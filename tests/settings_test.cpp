// ArkeyanLauncherTest's checks for the settings split: each game's own video settings, the command line, the desktop shortcut
// files of every system, and what delete data and uninstall remove. Scratch folders only: nothing here touches the real
// data folder or the real Desktop. Called from launcher_test.cpp's main; returns the number of failures.
#include "test_env.h"
#include "launcher/env.h"
#include "launcher/game_install.h"
#include "launcher/game_keys.h"
#include "launcher/i18n.h"
#include "launcher/game_run.h"
#include "launcher/game_settings.h"
#include "shared/cheats.h"
#include "launcher/games_folder.h"
#include "launcher/i18n.h"
#include "launcher/launcher.h"
#include "launcher/report.h"
#include "launcher/shortcut.h"
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/window_size.h"
#include "shared/collection/datadir.h"
#include "shared/collection/save_backup.h"
#include "shared/collection/game_data.h"
#include <atomic>
#if !defined(_WIN32)
#include <unistd.h>
#endif
#include <set>
#include <SDL3/SDL.h>
#include <stb_image_write.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    int g_settingsFailures = 0;

#define SETTINGS_EXPECT(condition)                                                                                     \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__, __LINE__, #condition);                                  \
            g_settingsFailures++;                                                                                      \
        }                                                                                                              \
    } while (0)

    void Write(const fs::path& file, const std::string& data)
    {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary | std::ios::trunc) << data;
    }

    std::string Read(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    // The first bytes of a PNG: its signature and an IHDR of this size (all the shortcut files look at).
    std::vector<uint8_t> PngOf(uint32_t size)
    {
        std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R' };
        for (uint32_t value : { size, size })
            for (int shift = 24; shift >= 0; shift -= 8)
                png.push_back(uint8_t(value >> shift));
        for (int i = 0; i < 40; i++)
            png.push_back(uint8_t(i));
        return png;
    }

    // The launcher reads some variables through SDL and the shared folder code through the C library: set both.
    void SetEnv(const char* name, const std::string& value)
    {
        if (value.empty())
        {
            SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
            TestUnsetEnv(name);
        }
        else
        {
            SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value.c_str(), true);
            TestSetEnv(name, value.c_str());
        }
    }

    // ---- Frame rates of an older file ----------------------------------------------------------------------------------------

    void FrameRateMigration(const fs::path& scratch)
    {
        LauncherConfig config;
        config["video"]["fps_limit"] = "0";
        config["ssa.video"]["fps_limit"] = "144";
        config["giants.video"]["fps_limit"] = "30";
        config["swapforce.video"]["fps_limit"] = "60";
        config["other"]["fps_limit"] = "240"; // not a video section
        MigrateFrameRates(config);
        SETTINGS_EXPECT(config["video"]["fps_limit"] == "60" && config["ssa.video"]["fps_limit"] == "60");
        SETTINGS_EXPECT(config["giants.video"]["fps_limit"] == "30" && config["swapforce.video"]["fps_limit"] == "60");
        SETTINGS_EXPECT(config["other"]["fps_limit"] == "240" && config["launcher"]["frame_rates"] == "1");
        // A choice made afterwards stays, through a save and a load.
        config["ssa.video"]["fps_limit"] = "120";
        config["video"]["fps_limit"] = "0";
        fs::path file = scratch / "frame-rates.ini";
        SETTINGS_EXPECT(SaveLauncherConfig(datadir::Text(file), config));
        LauncherConfig again = LoadLauncherConfig(datadir::Text(file));
        MigrateFrameRates(again);
        SETTINGS_EXPECT(again["ssa.video"]["fps_limit"] == "120" && again["video"]["fps_limit"] == "0");
        fs::remove(file);
        // A file with no marker and no frame rate gets the marker only.
        LauncherConfig fresh;
        MigrateFrameRates(fresh);
        SETTINGS_EXPECT(fresh["launcher"]["frame_rates"] == "1" && fresh.count("video") == 0);
    }

    // ---- Giants' cap ---------------------------------------------------------------------------------------------------------

    void GiantsCap()
    {
        // 0.9.4: 30 and 60 only, for every game.
        for (const char* id : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
        {
            SETTINGS_EXPECT(MaxFrameRate(id) == 60 && launcher_ui::FrameRateChoices(id).size() == 2);
            SETTINGS_EXPECT(std::string(launcher_ui::FrameRateChoices(id)[0].value) == "30" &&
                            std::string(launcher_ui::FrameRateChoices(id)[1].value) == "60");
        }
        // Of the phone games, Lost Islands has both rates, made for 30.
        SETTINGS_EXPECT(MadeForSixty("ssa_wiiu") && std::string(DefaultFrameRate("ssa_wiiu")) == "60");
        SETTINGS_EXPECT(FrameRateOffered("lostislands") && std::string(DefaultFrameRate("lostislands")) == "30");
        SETTINGS_EXPECT(!FrameRateOffered("battlegrounds") && !FrameRateOffered("racing"));
        // A file from 0.9.3 (both earlier passes done) with a rate above 60 chosen since, "display" or no limit: 60, once.
        {
            LauncherConfig config;
            config["launcher"]["frame_rates"] = "1";
            config["launcher"]["giants_cap"] = "1";
            config["ssa.video"]["fps_limit"] = "144";
            config["swapforce.video"]["fps_limit"] = "display";
            config["trapteam.video"]["fps_limit"] = "30";
            config["video"]["fps_limit"] = "0";
            MigrateFrameRates(config);
            SETTINGS_EXPECT(config["ssa.video"]["fps_limit"] == "60" && config["swapforce.video"]["fps_limit"] == "60");
            SETTINGS_EXPECT(config["trapteam.video"]["fps_limit"] == "30" && config["video"]["fps_limit"] == "60");
            SETTINGS_EXPECT(config["launcher"]["frame_rates_cap"] == "1");
            // A hand-edited value afterwards shows as 60 on the page (the runtime reads it as 60).
            config["ssa.video"]["fps_limit"] = "240";
            MigrateFrameRates(config);
            SETTINGS_EXPECT(config["ssa.video"]["fps_limit"] == "240");
            SETTINGS_EXPECT(launcher_ui::ChoiceIndex(
                                launcher_ui::FrameRateChoices("ssa"), config["ssa.video"]["fps_limit"], 0) == 1);
        }
        // A file from the version before the cap (frame rates already migrated): Giants' higher values become 60, once.
        for (const char* old : { "0", "120", "144", "240" })
        {
            LauncherConfig config;
            config["launcher"]["frame_rates"] = "1";
            config["launcher"]["frame_rates_cap"] = "1"; // the giants_cap pass alone
            config["giants.video"]["fps_limit"] = old;
            config["ssa.video"]["fps_limit"] = old;
            config["swapforce.video"]["fps_limit"] = old;
            MigrateFrameRates(config);
            SETTINGS_EXPECT(config["giants.video"]["fps_limit"] == "60" && config["ssa.video"]["fps_limit"] == old &&
                            config["swapforce.video"]["fps_limit"] == old);
            config["giants.video"]["fps_limit"] = "30";
            MigrateFrameRates(config);
            SETTINGS_EXPECT(config["giants.video"]["fps_limit"] == "30" && config["launcher"]["giants_cap"] == "1");
        }
        LauncherConfig kept; // a Giants copy already at 30 or 60, or none, is left as it is
        kept["giants.video"]["fps_limit"] = "30";
        MigrateFrameRates(kept);
        SETTINGS_EXPECT(kept["giants.video"]["fps_limit"] == "30");
        LauncherConfig none;
        MigrateFrameRates(none);
        SETTINGS_EXPECT(none.count("giants.video") == 0);
    }

    // ---- Per-game video settings ---------------------------------------------------------------------------------------

    void VideoChecks(const fs::path& root)
    {
        LauncherConfig config;
        config["video"]["fps_limit"] = "60";
        config["video"]["vsync"] = "0";
        config["video"]["custom"] = "kept"; // not a game key: never copied
        SeedGameVideo(config, "ssa");
        SeedGameVideo(config, "giants");
        SETTINGS_EXPECT(config["ssa.video"]["fps_limit"] == "60" && config["giants.video"]["vsync"] == "0");
        SETTINGS_EXPECT(config["ssa.video"].count("custom") == 0);

        // Trap Team has its own controls: LT is its tag team, RB an attack like B, LB one like Y (issue #51).
        bool tagTeam = false, rightBumper = false, leftBumper = false;
        for (const GameKey& key : GameKeys("trapteam"))
        {
            tagTeam = tagTeam || (std::string_view(key.action) == "lt" &&
                                     std::string_view(key.label) == "Switch Skylander / Villain");
            rightBumper =
                rightBumper || (std::string_view(key.action) == "rb" && std::string_view(key.label) == "Attack 2");
            leftBumper =
                leftBumper || (std::string_view(key.action) == "lb" && std::string_view(key.label) == "Attack 3");
        }
        SETTINGS_EXPECT(tagTeam && rightBumper && leftBumper);

        // Every game's list: unique actions, one row per pad button, SuperChargers' driving on the triggers.
        for (const char* game : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
        {
            std::set<std::string> actions, pads;
            for (const GameKey& key : GameKeys(game))
                SETTINGS_EXPECT(
                    actions.insert(key.action).second &&
                    (std::string_view(key.pad).find("stick") != std::string_view::npos || pads.insert(key.pad).second));
        }
        for (const char* game : { "superchargers" })
        {
            bool accelerate = false, drift = false;
            for (const GameKey& key : GameKeys(game))
            {
                accelerate = accelerate || (std::string_view(key.action) == "rt" &&
                                               std::string_view(key.label) == "Accelerate (vehicle)");
                drift =
                    drift || (std::string_view(key.action) == "lb" && std::string_view(key.label) == "Drift (vehicle)");
            }
            SETTINGS_EXPECT(accelerate && drift);
        }
        for (const GameKey& key : GameKeys("imaginators")) // no vehicles
            SETTINGS_EXPECT(std::string_view(key.label).find("vehicle") == std::string_view::npos &&
                            std::string_view(key.action) != "rt");
        SeedGameVideo(config, "trapteam");
        SETTINGS_EXPECT(config["trapteam.video"]["fps_limit"] == "30" && config["trapteam.video"]["vsync"] == "0");
        config["trapteam.video"]["fps_limit"] = "60";
        SeedGameVideo(config, "trapteam");
        SETTINGS_EXPECT(config["trapteam.video"]["fps_limit"] == "60");
        LauncherConfig freshTrapTeam;
        SeedGameVideo(freshTrapTeam, "trapteam");
        SETTINGS_EXPECT(freshTrapTeam["trapteam.video"]["fps_limit"] == "30");

        // Giants gets its own limit and no vsync line; SSA stays as it was.
        config["giants.video"]["fps_limit"] = "30";
        config["giants.video"].erase("vsync");
        SeedGameVideo(config, "giants"); // never overwrites a game's copy
        SETTINGS_EXPECT(config["giants.video"]["fps_limit"] == "30");
        ApplyGameVideo(config, "giants");
        SETTINGS_EXPECT(config["video"]["fps_limit"] == "30" && config["video"].count("vsync") == 0 &&
                        config["video"]["custom"] == "kept");
        ApplyGameVideo(config, "ssa");
        SETTINGS_EXPECT(config["video"]["fps_limit"] == "60" && config["video"]["vsync"] == "0");
        // A game with no frame rate yet gets its default: 60 for Giants and Swap Force, 30 for SSA.
        config["swapforce.video"]["vsync"] = "1";
        ApplyGameVideo(config, "swapforce");
        SETTINGS_EXPECT(config["video"]["fps_limit"] == "60" && config["video"]["vsync"] == "1");
        LauncherConfig none;
        for (auto [id, rate] :
            { std::pair<const char*, const char*>{ "ssa", "30" }, { "giants", "60" }, { "swapforce", "60" } })
        {
            none["video"]["fps_limit"] = "120"; // another game's leftover
            ApplyGameVideo(none, id);
            SETTINGS_EXPECT(none["video"]["fps_limit"] == rate && std::string(DefaultFrameRate(id)) == rate);
        }
        // A saved value is left alone, whatever the default: SSA's 60, Giants' 30, Swap Force's "display" and 144.
        for (auto [id, saved] : { std::pair<const char*, const char*>{ "ssa", "60" }, { "giants", "30" },
                 { "swapforce", "display" }, { "ssa", "144" } })
        {
            LauncherConfig kept;
            kept[GameVideoSection(id)]["fps_limit"] = saved;
            ApplyGameVideo(kept, id);
            SETTINGS_EXPECT(kept["video"]["fps_limit"] == saved && kept[GameVideoSection(id)]["fps_limit"] == saved);
        }

        // The runtime changes [video] while the game runs: kept as that game's, the other game's copy untouched.
        config["video"]["resolution_scale"] = "3";
        StoreGameVideo(config, "ssa");
        SETTINGS_EXPECT(
            config["ssa.video"]["resolution_scale"] == "3" && config["giants.video"].count("resolution_scale") == 0);
        SETTINGS_EXPECT(GameVideoSection("giants") == "giants.video" && GameVideoKeys().size() == 17);

        // The window size (issue #135): PLAY passes the game's own, an empty one (Last used) leaves [video] without it.
        config["ssa.video"]["window_size"] = "1600x900";
        ApplyGameVideo(config, "ssa");
        SETTINGS_EXPECT(config["video"]["window_size"] == "1600x900");
        config["ssa.video"].erase("window_size");
        ApplyGameVideo(config, "ssa");
        SETTINGS_EXPECT(config["video"].count("window_size") == 0);
        {
            int width = 0, height = 0;
            SETTINGS_EXPECT(WindowSizeOf("1600x900", width, height) && width == 1600 && height == 900);
            SETTINGS_EXPECT(WindowSizeOf("300x200", width, height) && width == 640 && height == 360);
            for (const char* odd : { "", "0x0", "abc", "1600", "x900", "1600x", "-1x5", "1600x900x1" })
                SETTINGS_EXPECT(!WindowSizeOf(odd, width, height));
        }
        // Custom picked in one game's Picture tab stays that game's: another game on a preset shows the preset.
        {
            using launcher_ui::ShowsCustomWindowSize;
            launcher_ui::WindowSizeCustom custom;
            SETTINGS_EXPECT(!ShowsCustomWindowSize(custom, "ssa", "1920x1080"));
            custom.chosen = true; // Custom picked for SSA, still on a preset value
            SETTINGS_EXPECT(ShowsCustomWindowSize(custom, "ssa", "1920x1080"));
            SETTINGS_EXPECT(!ShowsCustomWindowSize(custom, "giants", "1920x1080"));
            SETTINGS_EXPECT(!ShowsCustomWindowSize(custom, "giants", "")); // Last used
            SETTINGS_EXPECT(ShowsCustomWindowSize(custom, "giants", "1700x950")); // no preset matches
            SETTINGS_EXPECT(!ShowsCustomWindowSize(custom, "ssa", "1920x1080")); // back on SSA: its saved preset
            SETTINGS_EXPECT(
                launcher_ui::IsPresetWindowSize("2560x1440") && !launcher_ui::IsPresetWindowSize("1700x950"));
        }

        // A resolution scale the page does not offer (hand-edited) is shown as Auto and the game gets Auto too (issue #9, S-26).
        SETTINGS_EXPECT(ResolutionScaleOf("3") == 3 && ResolutionScaleOf("10") == 10 &&
                        ResolutionScaleOf("auto") == 0 && ResolutionScaleOf("") == 0);
        SETTINGS_EXPECT(ResolutionScaleOf("999") == 0 && ResolutionScaleOf("11") == 0 && ResolutionScaleOf("0") == 0 &&
                        ResolutionScaleOf("-2") == 0 && ResolutionScaleOf("3.5") == 0 && ResolutionScaleOf("x3") == 0 &&
                        ResolutionScaleOf("007") == 0 && ResolutionScaleOf("1e9") == 0);
        for (const char* odd : { "999", "0", "-1", "2x", "" })
        {
            LauncherConfig wild;
            wild["ssa.video"]["resolution_scale"] = odd;
            ApplyGameVideo(wild, "ssa");
            SETTINGS_EXPECT(
                wild["video"].count("resolution_scale") == 0 || wild["video"]["resolution_scale"] == "auto");
        }
        for (const char* fine : { "auto", "1", "10" })
        {
            LauncherConfig kept;
            kept["ssa.video"]["resolution_scale"] = fine;
            ApplyGameVideo(kept, "ssa");
            SETTINGS_EXPECT(kept["video"]["resolution_scale"] == fine);
        }

        // Original resolution (Swap Force): kept in [swapforce.video], put in [video] when it plays, absent for the other games.
        config["swapforce.video"]["original_resolution"] = "1";
        ApplyGameVideo(config, "swapforce");
        SETTINGS_EXPECT(config["video"]["original_resolution"] == "1");
        config["video"]["original_resolution"] = "0";
        StoreGameVideo(config, "swapforce");
        SETTINGS_EXPECT(config["swapforce.video"]["original_resolution"] == "0");
        ApplyGameVideo(config, "ssa");
        SETTINGS_EXPECT(
            config["video"].count("original_resolution") == 0 && config["ssa.video"].count("original_resolution") == 0);

        // Edge smoothing (Swap Force, Trap Team): the same way, a key of the game's copy.
        config["trapteam.video"]["edge_smoothing"] = "off";
        ApplyGameVideo(config, "trapteam");
        SETTINGS_EXPECT(config["video"]["edge_smoothing"] == "off");
        config["video"]["edge_smoothing"] = "light";
        StoreGameVideo(config, "trapteam");
        SETTINGS_EXPECT(config["trapteam.video"]["edge_smoothing"] == "light");
        ApplyGameVideo(config, "ssa");
        SETTINGS_EXPECT(
            config["video"].count("edge_smoothing") == 0 && config["ssa.video"].count("edge_smoothing") == 0);

        // The graphics API (0.9.5, Windows only): [<game>.video] gpu_backend, Direct3D 12 by default, a key of the game's copy.
        {
            using namespace launcher_ui;
            SETTINGS_EXPECT(std::size(GpuBackendChoices) == 2 &&
                            std::string_view(GpuBackendChoices[0].value) == "d3d12" &&
                            std::string_view(GpuBackendChoices[1].value) == "vulkan");
            SETTINGS_EXPECT(
                std::string_view(GpuBackendChoices[ChoiceIndex(GpuBackendChoices, "", 0)].value) == "d3d12");
            SETTINGS_EXPECT(
                std::string_view(GpuBackendChoices[ChoiceIndex(GpuBackendChoices, "opengl", 0)].value) == "d3d12");
#if defined(_WIN32)
            SETTINGS_EXPECT(GpuBackendShown);
#else
            SETTINGS_EXPECT(!GpuBackendShown);
#endif
            const auto keys = GameVideoKeys();
            SETTINGS_EXPECT(std::find(keys.begin(), keys.end(), std::string_view("gpu_backend")) != keys.end());
            config["trapteam.video"]["gpu_backend"] = "vulkan";
            ApplyGameVideo(config, "trapteam");
            SETTINGS_EXPECT(config["video"]["gpu_backend"] == "vulkan");
            ApplyGameVideo(config, "ssa");
            SETTINGS_EXPECT(config["video"].count("gpu_backend") == 0 && config["ssa.video"].count("gpu_backend") == 0);
            SETTINGS_EXPECT(config["trapteam.video"]["gpu_backend"] == "vulkan");
        }

        // FSR and the speakers (0.9.4), for every game: [<game>.video] upscaler, fsr_quality and fsr_frame_generation, [<game>.audio] speakers. The page
        // reads them as below (an unknown value shows the default), writes the game's sections, and the game reads them from the file.
        for (const char* id : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
        {
            using namespace launcher_ui;
            const std::string video = GameVideoSection(id), audio = std::string(id) + ".audio";
            auto upscaler = [&](const LauncherConfig& c) {
                return UpscalerChoices[ChoiceIndex(UpscalerChoices, SettingGet(c, video, "upscaler"), 0)].value;
            };
            auto quality = [&](const LauncherConfig& c) {
                const std::span<const Choice> list = FsrQualityChoicesOf(upscaler(c));
                return list[ChoiceIndex(list, SettingGet(c, video, "fsr_quality"), FsrQualityDefault(upscaler(c)))]
                    .value;
            }; // the page's default, Quality
            auto frameGeneration = [&](const LauncherConfig& c) {
                return SettingGet(c, video, "fsr_frame_generation", "off") == "on" ? "on" : "off";
            };
            auto speakers = [&](const LauncherConfig& c) {
                return SpeakerChoices[ChoiceIndex(SpeakerChoices, SettingGet(c, audio, "speakers"), 0)].value;
            };

            // Defaults: a new settings file shows off, quality, auto, and PLAY passes no key (the game's defaults are the same).
            LauncherConfig fresh;
            SeedGameVideo(fresh, id);
            SETTINGS_EXPECT(upscaler(fresh) == std::string("off") && quality(fresh) == std::string("quality") &&
                            speakers(fresh) == std::string("auto"));
            ApplyGameVideo(fresh, id);
            SETTINGS_EXPECT(fresh["video"].count("upscaler") == 0 && fresh["video"].count("fsr_quality") == 0);
            SETTINGS_EXPECT(
                frameGeneration(fresh) == std::string("off") && fresh["video"].count("fsr_frame_generation") == 0);

            // Written by the page, through the file and back, and into [video] by PLAY; another game's PLAY drops them.
            for (const char* preset : { "native", "quality", "balanced", "performance", "ultra_performance" })
                for (const char* output : { "auto", "stereo", "5.1" })
                {
                    LauncherConfig page = fresh;
                    page[video]["upscaler"] = "fsr3";
                    page[video]["fsr_quality"] = preset;
                    page[audio]["speakers"] = output;
                    page[video]["fsr_frame_generation"] = std::string_view(output) == "stereo" ? "off" : "on";
                    fs::path file = root / "fsr.ini";
                    SETTINGS_EXPECT(SaveLauncherConfig(file.string(), page));
                    LauncherConfig back = LoadLauncherConfig(file.string());
                    SETTINGS_EXPECT(upscaler(back) == std::string("fsr3") && quality(back) == std::string(preset) &&
                                    speakers(back) == std::string(output));
                    SETTINGS_EXPECT(back[video]["fsr_quality"] == preset && back[audio]["speakers"] == output);
                    ApplyGameVideo(back, id);
                    SETTINGS_EXPECT(back["video"]["upscaler"] == "fsr3" && back["video"]["fsr_quality"] == preset);
                    SETTINGS_EXPECT(back["video"]["fsr_frame_generation"] == page[video]["fsr_frame_generation"]);
                    const char* other = std::string_view(id) == "ssa" ? "giants" : "ssa";
                    ApplyGameVideo(back, other);
                    SETTINGS_EXPECT(back["video"].count("upscaler") == 0 && back["video"].count("fsr_quality") == 0);
                    SETTINGS_EXPECT(back["video"].count("fsr_frame_generation") == 0);
                    SETTINGS_EXPECT(back[GameVideoSection(other)].count("upscaler") == 0 &&
                                    back[std::string(other) + ".audio"].count("speakers") == 0);
                    fs::remove(file);
                }
            // FSR 1 (#876): its presets without Native AA; a saved native shows as Quality (what the game runs), and
            // switching back to FSR 3 finds it again. FSR 3 keeps its value and its five presets.
            for (const char* preset : { "native", "quality", "balanced", "performance", "ultra_performance" })
            {
                LauncherConfig page = fresh;
                page[video]["upscaler"] = "fsr1";
                page[video]["fsr_quality"] = preset;
                SETTINGS_EXPECT(upscaler(page) == std::string("fsr1"));
                SETTINGS_EXPECT(
                    quality(page) == std::string(std::string_view(preset) == "native" ? "quality" : preset));
                page[video]["upscaler"] = "fsr3";
                SETTINGS_EXPECT(upscaler(page) == std::string("fsr3") && quality(page) == std::string(preset));
            }
            SETTINGS_EXPECT(FsrQualityChoicesOf("fsr1").size() == 4 && FsrQualityChoicesOf("fsr3").size() == 5);
            SETTINGS_EXPECT(std::string(UpscalerChoices[0].value) == "off" &&
                            std::string(UpscalerChoices[1].value) == "fsr1" &&
                            std::string(UpscalerChoices[2].value) == "fsr3");

            // Turned off again: the preset stays for the next time, the game reads off.
            LauncherConfig off = fresh;
            off[video]["fsr_quality"] = "performance";
            off[video]["upscaler"] = "off";
            SETTINGS_EXPECT(upscaler(off) == std::string("off") && quality(off) == std::string("performance"));

            // An older launcher.ini (0.9.3) has none of the keys: the defaults, and saving does not add them.
            fs::path old = root / "old.ini";
            Write(old, "[" + video + "]\nfps_limit=30\nvsync=1\n[" + audio + "]\nvolume=80\n");
            LauncherConfig before = LoadLauncherConfig(old.string());
            SeedGameVideo(before, id);
            SETTINGS_EXPECT(upscaler(before) == std::string("off") && quality(before) == std::string("quality") &&
                            speakers(before) == std::string("auto"));
            SETTINGS_EXPECT(SaveLauncherConfig(old.string(), before));
            const std::string text = Read(old);
            SETTINGS_EXPECT(
                text.find("upscaler") == std::string::npos && text.find("fsr_quality") == std::string::npos &&
                text.find("speakers") == std::string::npos && text.find("fsr_frame_generation") == std::string::npos);
            SETTINGS_EXPECT(LoadLauncherConfig(old.string())[audio]["volume"] == "80");
            fs::remove(old);

            // A hand-edited value the page does not offer shows the default.
            LauncherConfig odd;
            odd[video]["upscaler"] = "fsr2";
            odd[video]["fsr_quality"] = "ultra";
            odd[audio]["speakers"] = "7.1";
            odd[video]["fsr_frame_generation"] = "2x";
            SETTINGS_EXPECT(frameGeneration(odd) == std::string("off"));
            // Offered where the game can run it: every game, never on Windows (D3D12 not proven yet).
#if defined(_WIN32)
            SETTINGS_EXPECT(!FrameGenerationOffered("giants") && !FrameGenerationOffered("swapforce"));
#else
            SETTINGS_EXPECT(FrameGenerationOffered("giants") && FrameGenerationOffered("ssa") &&
                            FrameGenerationOffered("swapforce"));
#endif
            SETTINGS_EXPECT(upscaler(odd) == std::string("off") && quality(odd) == std::string("quality") &&
                            speakers(odd) == std::string("auto"));
        }

        // "Nightmare from the start" on the games whose Nightmare waits for the story's end; SuperChargers offers it at
        // once, Spyro's Adventure and Giants have none.
        for (std::string_view id : { "swapforce", "trapteam", "imaginators" })
            SETTINGS_EXPECT(NightmareFromStartOffered(id));
        for (std::string_view id : { "ssa", "giants", "superchargers", "" })
            SETTINGS_EXPECT(!NightmareFromStartOffered(id));

        // "Shared pickups" on Spyro's Adventure only: the later games share gold, experience and food themselves.
        SETTINGS_EXPECT(SharePickupsOffered("ssa"));
        for (std::string_view id : { "giants", "swapforce", "trapteam", "superchargers", "imaginators", "" })
            SETTINGS_EXPECT(!SharePickupsOffered(id));
        SETTINGS_EXPECT(FourPlayersOffered("ssa"));
        SETTINGS_EXPECT(FourPlayersOffered("trapteam"));
        for (std::string_view id : { "giants", "swapforce", "superchargers", "imaginators", "racing", "" })
            SETTINGS_EXPECT(!FourPlayersOffered(id));
        // Revive on the portal where the game's hooks bring a Skylander back.
        SETTINGS_EXPECT(cheats::Parse("revive") == cheats::Revive);
        for (std::string_view id : { "ssa", "swapforce", "superchargers", "imaginators" })
            SETTINGS_EXPECT((CheatsOffered(id) & cheats::Revive) != 0);
        for (std::string_view id : { "giants", "trapteam", "racing", "" })
            SETTINGS_EXPECT((CheatsOffered(id) & cheats::Revive) == 0);
        // The XP and gold multipliers: 0.10.3's one key stands for both until each is chosen.
        LauncherConfig gains;
        SETTINGS_EXPECT(CheatFactor(gains, "ssa", "cheat_xp") == 1);
        gains["ssa"]["cheat_multiplier"] = "5";
        gains["ssa"]["cheat_xp"] = "0";
        SETTINGS_EXPECT(CheatFactor(gains, "ssa", "cheat_xp") == 0 && CheatFactor(gains, "ssa", "cheat_gold") == 5);
        gains["ssa"]["cheat_gold"] = "3"; // not a choice
        SETTINGS_EXPECT(CheatFactor(gains, "ssa", "cheat_gold") == 5 && CheatFactor(gains, "giants", "cheat_xp") == 1);
        // They are offered where the game's hooks know the gains.
        for (std::string_view id : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
            SETTINGS_EXPECT((CheatsOffered(id) & cheats::Multiplier) != 0);
        for (std::string_view id : { "racing", "" })
            SETTINGS_EXPECT((CheatsOffered(id) & cheats::Multiplier) == 0);
        for (std::string_view id :
            { "giants", "trapteam" }) // only the multiplier: the rest lives in the disc's scripts
            SETTINGS_EXPECT(CheatsOffered(id) == cheats::Multiplier);
        for (std::string_view id : { "ssa_wiiu", "superchargers", "superchargers_wiiu", "imaginators_wiiu" })
            SETTINGS_EXPECT(CheatsOffered(id) == (cheats::All & ~cheats::Levels));
        SETTINGS_EXPECT(CheatsOffered("trapteam_wiiu") == (cheats::Gold | cheats::Invincible | cheats::Multiplier));
        SETTINGS_EXPECT(HudEdgeOffered("ssa"));
        for (std::string_view id : { "giants", "swapforce", "trapteam", "superchargers", "imaginators", "racing", "" })
            SETTINGS_EXPECT(!HudEdgeOffered(id));

        // Through the settings file, sections with a dot included.
        fs::path scratch = root / "video.ini";
        SETTINGS_EXPECT(SaveLauncherConfig(scratch.string(), config));
        LauncherConfig back = LoadLauncherConfig(scratch.string());
        SETTINGS_EXPECT(back["giants.video"]["fps_limit"] == "30" && back["ssa.video"]["resolution_scale"] == "3");
        fs::remove(scratch);
        // A first start: the data folder does not exist yet (a fresh Windows PC), and its path has accents.
        fs::path fresh = root / "fresh" / u8"Données élève";
        fs::remove_all(fresh.parent_path());
        std::string freshIni = datadir::Text(fresh / "launcher.ini");
        SETTINGS_EXPECT(SaveLauncherConfig(freshIni, config));
        SETTINGS_EXPECT(LoadLauncherConfig(freshIni)["giants.video"]["fps_limit"] == "30");
        SETTINGS_EXPECT(!fs::exists(fresh / "launcher.ini.tmp"));
        fs::remove_all(fresh.parent_path());

        // The whole way of the two options a player turns on in a game's page (Video): the page writes the game's copy,
        // PLAY puts it into [video] on disk, which is what the game reads, and the game's end keeps it.
        {
            LauncherConfig page;
            page["video"]["fps_limit"] = "30"; // what an older launcher.ini held: the game's copy is what counts
            SeedGameVideo(page, "ssa");
            page["ssa.video"]["skip_intro_movies"] = "1";
            page["ssa.video"]["fps_limit"] = "60";
            SeedGameVideo(page, "ssa"); // the window seeds again on its next start
            SETTINGS_EXPECT(page["ssa.video"]["skip_intro_movies"] == "1" && page["ssa.video"]["fps_limit"] == "60");
            ApplyGameVideo(page, "ssa");
            fs::path played = root / "play.ini";
            SETTINGS_EXPECT(SaveLauncherConfig(played.string(), page));
            LauncherConfig game = LoadLauncherConfig(played.string()); // the runtime parses the same file
            SETTINGS_EXPECT(game["video"]["skip_intro_movies"] == "1" && game["video"]["fps_limit"] == "60");
            StoreGameVideo(game, "ssa");
            SETTINGS_EXPECT(game["ssa.video"]["skip_intro_movies"] == "1" && game["ssa.video"]["fps_limit"] == "60");
            fs::remove(played);

            // A section that was only looked at (empty) does not stop the seeding from the player's older [video].
            LauncherConfig looked;
            looked["video"]["fps_limit"] = "60";
            looked["ssa.video"];
            SeedGameVideo(looked, "ssa");
            SETTINGS_EXPECT(looked["ssa.video"]["fps_limit"] == "60");
        }
        printf("Settings: each game's video settings are its own, [video] follows the game that plays\n");
    }

    // ---- Per-game keyboard keys ------------------------------------------------------------------------------------------

    bool HasRow(std::string_view game, std::string_view action, std::string_view label)
    {
        for (const GameKey& key : GameKeys(game))
            if (action == key.action && label == key.label)
                return true;
        return false;
    }

    void KeyChecks(const fs::path& root)
    {
        // Each game lists the actions it uses, named as it names them; a button it ignores has no row.
        SETTINGS_EXPECT(HasRow("ssa", "a", "1st Power / Accept") && HasRow("ssa", "x", "2nd Power") &&
                        HasRow("ssa", "y", "Use / Talk"));
        SETTINGS_EXPECT(HasRow("ssa", "b", "Special Power / Back") && HasRow("ssa", "start", "Pause") &&
                        HasRow("ssa", "right_up", "Shake / Insert / Swing"));
        SETTINGS_EXPECT(HasRow("giants", "a", "Attack 1 / Accept") && HasRow("giants", "x", "Attack 2") &&
                        HasRow("giants", "y", "Action"));
        SETTINGS_EXPECT(
            HasRow("giants", "b", "Attack 3 / Back") && !HasRow("giants", "right_up", "Shake / Insert / Swing"));
        SETTINGS_EXPECT(HasRow("swapforce", "a", "Jump") && HasRow("swapforce", "x", "Attack 1") &&
                        HasRow("swapforce", "back", "Skylanders Stats"));
        SETTINGS_EXPECT(HasRow("swapforce", "b", "Attack 2") && HasRow("swapforce", "y", "Attack 3") &&
                        HasRow("swapforce", "lt", "Interact"));
        SETTINGS_EXPECT(GameKeys("giants").size() == 10 && GameKeys("ssa").size() == 14 &&
                        GameKeys("swapforce").size() == 14 && GameKeys("nothing").empty());
        for (const char* game : { "ssa", "giants", "swapforce" })
            for (const GameKey& key : GameKeys(game))
            {
                bool known = false;
                for (const char* action : InputActions())
                    known = known || std::string_view(action) == key.action;
                SETTINGS_EXPECT(known && key.pad != nullptr && *key.pad != 0);
            }

        // A key name is shown in the player's language; the stored value stays SDL's English name.
        i18n::SetLanguage("fr");
        SETTINGS_EXPECT(KeyDisplayName("Space") == "Espace" && KeyDisplayName("Backspace") == "Retour arrière" &&
                        KeyDisplayName("W") == "W");
        SETTINGS_EXPECT(std::string(i18n::Tr("L stick")) == "stick gauche" &&
                        std::string(i18n::Tr("R stick up")) == "stick droit haut");
        i18n::SetLanguage("en");
        SETTINGS_EXPECT(KeyDisplayName("Space") == "Space");

        // Keys are places (scancodes): a captured key stores its place's name, which reads back as the same place, and is
        // shown with the letter the layout prints there (the test's default layout is US: W shows as W).
        for (SDL_Scancode place :
            { SDL_SCANCODE_W, SDL_SCANCODE_Q, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_RETURN, SDL_SCANCODE_1 })
            SETTINGS_EXPECT(SDL_GetScancodeFromName(CapturedKeyName(place).c_str()) == place);
        SETTINGS_EXPECT(CapturedKeyName(SDL_SCANCODE_W) == "W" && KeyDisplayName("W") == "W" &&
                        KeyDisplayName("Return") == "Return");
        for (const char* game : { "ssa", "giants", "swapforce" }) // the defaults are places too
            for (const GameKey& key : GameKeys(game))
                SETTINGS_EXPECT(
                    SDL_GetScancodeFromName(GameKeyName(LauncherConfig{}, game, key).c_str()) == key.fallback);

        // The pad's button names follow the pad in use (a fixed glyph style wins), by place on a Switch.
        auto row = [](std::string_view action) -> const GameKey* {
            for (const GameKey& key : GameKeys("ssa"))
                if (action == key.action)
                    return &key;
            return nullptr;
        };
        const GameKey *a = row("a"), *ssaBack = row("back"), *ssaStart = row("start");
        SETTINGS_EXPECT(a != nullptr && ssaBack != nullptr && ssaStart != nullptr);
        const GameKey& ssaA = *a;
        SETTINGS_EXPECT(
            PadButtonName(ssaA, PadFamily::Xbox360) == "A" && PadButtonName(ssaA, PadFamily::PlayStation) == "Cross");
        SETTINGS_EXPECT(
            PadButtonName(ssaA, PadFamily::Nintendo) == "B" && PadButtonName(ssaA, PadFamily::XboxOne) == "A");
        SETTINGS_EXPECT(PadButtonName(*ssaBack, PadFamily::XboxOne) == "View" &&
                        PadButtonName(*ssaStart, PadFamily::XboxOne) == "Menu");
        SETTINGS_EXPECT(PadButtonName(*ssaBack, PadFamily::PlayStation) == "Touchpad" &&
                        PadButtonName(*ssaStart, PadFamily::PlayStation) == "Options");
        SETTINGS_EXPECT(PadButtonName(*ssaBack, PadFamily::PlayStation3) == "Select" &&
                        PadButtonName(*ssaStart, PadFamily::Nintendo) == "+");
        SETTINGS_EXPECT(PadButtonName(*row("left_up"), PadFamily::PlayStation) == "L stick");
        SETTINGS_EXPECT(PadFamilyOf(SDL_GAMEPAD_TYPE_PS5) == PadFamily::PlayStation &&
                        PadFamilyOf(SDL_GAMEPAD_TYPE_PS3) == PadFamily::PlayStation3);
        SETTINGS_EXPECT(PadFamilyOf(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO) == PadFamily::Nintendo &&
                        PadFamilyOf(SDL_GAMEPAD_TYPE_XBOXONE) == PadFamily::XboxOne);
        SETTINGS_EXPECT(PadFamilyOf(SDL_GAMEPAD_TYPE_STANDARD) == PadFamily::Xbox360);
        SETTINGS_EXPECT(PadFamilyFor("auto", PadFamily::Nintendo) == PadFamily::Nintendo &&
                        PadFamilyFor("playstation", PadFamily::Nintendo) == PadFamily::PlayStation);
        SETTINGS_EXPECT(PadFamilyFor("xbox", PadFamily::PlayStation) == PadFamily::Xbox360 &&
                        PadFamilyFor("xbox", PadFamily::XboxOne) == PadFamily::XboxOne);
        i18n::SetLanguage("fr");
        SETTINGS_EXPECT(PadButtonName(ssaA, PadFamily::PlayStation) == "Croix" &&
                        PadButtonName(*ssaBack, PadFamily::PlayStation) == "Pavé tactile");
        SETTINGS_EXPECT(PadButtonName(ssaA, PadFamily::Xbox360) == "A");
        i18n::SetLanguage("en");

        auto find = [](std::string_view game, std::string_view action) -> const GameKey& {
            for (const GameKey& key : GameKeys(game))
                if (action == key.action)
                    return key;
            return GameKeys(game)[0];
        };
        const char* const games[] = { "ssa", "ssa_wiiu", "giants", "swapforce", "swapforce_wiiu", "trapteam",
            "trapteam_wiiu", "superchargers", "superchargers_wiiu", "imaginators", "imaginators_wiiu", "ssa_3ds",
            "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds" };

        // "All games": the actions every game has (the moves, Back, Pause), the same words in each but Back's, which the
        // Controls tab calls "Stats / Info".
        for (const char* game : games)
            for (const GameKey& key : GameKeys(game))
                if (SharedAction(key.action) && std::string_view(key.action) != "back")
                    SETTINGS_EXPECT(std::string_view(key.label) == find("ssa", key.action).label);
        for (const char* game : games)
            SETTINGS_EXPECT(std::string_view(find(game, "back").action) == "back");
        SETTINGS_EXPECT(SharedAction("left_up") && SharedAction("start") && SharedAction("back") &&
                        !SharedAction("a") && !SharedAction("right_up"));

        // The global layout: [input] is what every game inherits, a game's own line wins, a key equal to the global one is
        // no line (the game follows the global layout again); the device and the glyphs stay.
        LauncherConfig config;
        config["input"] = { { "device", "keyboard" }, { "key_left_up", "Up" }, { "glyphs", "keyboard" } };
        const GameKey& up = find("ssa", "left_up");
        for (const char* game : games)
            SETTINGS_EXPECT(GameKeyName(config, game, find(game, "left_up")) == "Up" &&
                            !GameKeyOwn(config, game, find(game, "left_up")));
        SetGameKey(config, "ssa", up, "Z");
        SETTINGS_EXPECT(GameKeyName(config, "ssa", up) == "Z" && GameKeyOwn(config, "ssa", up) &&
                        GameKeyName(config, "giants", find("giants", "left_up")) == "Up");
        SetGameKey(config, "ssa", up, "up");
        SETTINGS_EXPECT(!GameKeyOwn(config, "ssa", up) && config["ssa.input"].count("key_left_up") == 0);
        SetGlobalKey(config, up, "T");
        SETTINGS_EXPECT(config["input"]["key_left_up"] == "T" && GlobalKeyName(config, up) == "T" &&
                        GameKeyName(config, "imaginators", find("imaginators", "left_up")) == "T");
        SETTINGS_EXPECT(config["input"]["device"] == "keyboard" && config["input"]["glyphs"] == "keyboard");
        // A game's own action: its line, back to its default; Reset to defaults takes every line of the game: a shared
        // row has the global key again, a game's own row its default.
        SetGameKey(config, "ssa", find("ssa", "a"), "J");
        SETTINGS_EXPECT(
            GameKeyName(config, "ssa", find("ssa", "a")) == "J" && GameKeyOwn(config, "ssa", find("ssa", "a")));
        ClearGameKey(config, "ssa", find("ssa", "a"));
        SETTINGS_EXPECT(GameKeyName(config, "ssa", find("ssa", "a")) == "Space");
        SetGameKey(config, "giants", find("giants", "a"), "K");
        SetGameKey(config, "giants", find("giants", "left_up"), "W");
        SetGlobalKey(config, find("ssa", "back"), "Delete");
        SetGameKey(config, "giants", find("giants", "back"), "Tab");
        SETTINGS_EXPECT(GameKeyName(config, "giants", find("giants", "back")) == "Tab" &&
                        GameKeyName(config, "ssa", find("ssa", "back")) == "Delete");
        ResetGameKeys(config, "giants");
        SETTINGS_EXPECT(GameKeyName(config, "giants", find("giants", "a")) == "Space" &&
                        GameKeyName(config, "giants", find("giants", "left_up")) == "T" &&
                        GameKeyName(config, "giants", find("giants", "back")) == "Delete");
        config["input"].erase("key_back");

        // Two rows of one game on the same key are a conflict, in that game only; a global row conflicts with a game that
        // inherits it.
        config["giants.input"]["key_y"] = "X";
        const std::span<const GameKey> giants = GameKeys("giants");
        int conflicts = 0;
        for (const GameKey& key : giants)
            conflicts += GameKeyConflict(config, "giants", key) ? 1 : 0;
        SETTINGS_EXPECT(conflicts == 2);
        for (const GameKey& key : GameKeys("ssa"))
            SETTINGS_EXPECT(!GameKeyConflict(config, "ssa", key) || std::string_view(key.action) != "y");
        const GameKey& pause = find("ssa", "start");
        SETTINGS_EXPECT(!GlobalKeyConflict(config, pause));
        SetGlobalKey(config, pause, "Space"); // every game's A
        SETTINGS_EXPECT(GlobalKeyConflict(config, pause) && GameKeyConflict(config, "giants", find("giants", "a")));
        for (const char* game : games)
            SetGameKey(config, game, find(game, "start"), "P");
        SETTINGS_EXPECT(!GlobalKeyConflict(config, pause)); // no game uses it now
        SetGlobalKey(config, pause, "Return");

        // The upgrade from an older launcher: PLAY had copied the last game's keys into [input]. "ssa" was seeded (its
        // Move up as [input] had it, X changed), "giants" never, "swapforce" moved up with W. Nobody's keys change.
        {
            LauncherConfig old;
            old["input"] = { { "device", "auto" }, { "key_a", "Z" }, { "key_left_up", "Up" }, { "key_start", "P" },
                { "key_back", "Delete" }, { "mouse", "1" }, { "key_toybox", "O" } };
            old["ssa.input"] = { { "seeded", "1" }, { "key_left_up", "Up" }, { "key_x", "F" }, { "mouse", "0" },
                { "rumble_p1", "normal" }, { "key_back", "Delete" }, { "pad_back", "back" } };
            old["swapforce.input"] = { { "seeded", "1" }, { "key_left_up", "W" } };
            SETTINGS_EXPECT(MigrateInput(old));
            SETTINGS_EXPECT(
                old["input"]["global"] == "1" && old["input"]["device"] == "auto" && old["input"]["key_toybox"] == "O");
            SETTINGS_EXPECT(old["input"].count("key_a") == 0 && old["input"].count("mouse") == 0 &&
                            old["input"]["key_left_up"] == "Up" && old["input"]["key_start"] == "P");
            // The game's copy equal to [input] goes; a different key stays; the default it played with is its own now.
            SETTINGS_EXPECT(old["ssa.input"].count("key_left_up") == 0 && old["ssa.input"]["key_x"] == "F" &&
                            old["ssa.input"]["key_start"] == "Return" && old["ssa.input"].count("seeded") == 0 &&
                            old["ssa.input"].count("mouse") == 0 && old["ssa.input"].count("rumble_p1") == 0);
            SETTINGS_EXPECT(GameKeyName(old, "ssa", find("ssa", "left_up")) == "Up" &&
                            GameKeyName(old, "ssa", find("ssa", "a")) == "Space" &&
                            GameKeyName(old, "ssa", find("ssa", "x")) == "F" &&
                            GameKeyName(old, "ssa", find("ssa", "start")) == "Return");
            // Never seeded: it would have started from [input].
            SETTINGS_EXPECT(GameKeyName(old, "giants", find("giants", "a")) == "Z" &&
                            GameKeyName(old, "giants", find("giants", "start")) == "P" &&
                            !GameKeyOwn(old, "giants", find("giants", "start")));
            SETTINGS_EXPECT(old["swapforce.input"]["key_left_up"] == "W" && !GameMouseOn(old, "ssa"));
            // Back is shared like Pause: [input]'s is the global key, a game's equal line goes, the default a seeded game
            // played with is its own line, a game never seeded inherits it.
            SETTINGS_EXPECT(old["input"]["key_back"] == "Delete" && old["ssa.input"].count("key_back") == 0 &&
                            old["ssa.input"].count("pad_back") == 0 &&
                            old["swapforce.input"]["key_back"] == "Backspace");
            SETTINGS_EXPECT(GameKeyName(old, "ssa", find("ssa", "back")) == "Delete" &&
                            GameKeyName(old, "giants", find("giants", "back")) == "Delete" &&
                            !GameKeyOwn(old, "giants", find("giants", "back")) &&
                            GameKeyName(old, "swapforce", find("swapforce", "back")) == "Backspace");
            SETTINGS_EXPECT(!MigrateInput(old)); // once
            // An older launcher then seeds a game again and puts its keys in [input]: that section is done again.
            old["ssa.input"]["seeded"] = "1";
            old["ssa.input"]["key_left_up"] = "Up";
            old["input"]["key_a"] = "Space";
            SETTINGS_EXPECT(MigrateInput(old));
            SETTINGS_EXPECT(old["ssa.input"].count("key_left_up") == 0 && old["input"].count("key_a") == 0 &&
                            old["ssa.input"].count("seeded") == 0 && old["ssa.input"]["key_x"] == "F");
        }

        // The mouse: off by default (no button anywhere), on: attack 1 and 2 on the clicks, one button per action; the switch
        // and a hand-edited mouse_ line in [input], a game's own lines over them. The Toy Box keys: [input], F6 F7 F8 by default.
        {
            LauncherConfig mice;
            for (const char* game : { "ssa", "giants", "swapforce", "trapteam" })
            {
                SETTINGS_EXPECT(!GameMouseOn(mice, game));
                for (const GameKey& key : GameKeys(game))
                    SETTINGS_EXPECT(GameMouseName(mice, game, key).empty());
            }
            SetGameMouseOn(mice, "swapforce", true);
            SETTINGS_EXPECT(GameMouseOn(mice, "swapforce") && !GameMouseOn(mice, "giants"));
            SETTINGS_EXPECT(GameMouseName(mice, "swapforce", find("swapforce", "x")) == "Mouse Left" &&
                            GameMouseName(mice, "swapforce", find("swapforce", "b")) == "Mouse Right" &&
                            GameMouseName(mice, "swapforce", find("swapforce", "a")).empty());
            SETTINGS_EXPECT(GameMouseName(mice, "ssa", find("ssa", "a")).empty()); // another game's switch is its own
            SetGameMouseButton(mice, "swapforce", find("swapforce", "a"), "Mouse Left"); // Jump takes the left button
            SETTINGS_EXPECT(GameMouseName(mice, "swapforce", find("swapforce", "a")) == "Mouse Left" &&
                            GameMouseName(mice, "swapforce", find("swapforce", "x")).empty() &&
                            mice["swapforce.input"]["mouse_x"] == "none");
            SetGameMouseButton(mice, "swapforce", find("swapforce", "left_up"), "Wheel Up");
            SETTINGS_EXPECT(
                mice["swapforce.input"]["mouse_left_up"] == "Wheel Up" && MouseDisplayName("Wheel Up") == "Wheel up");
            SETTINGS_EXPECT(CapturedMouseName(SDL_BUTTON_X1) == "Mouse 4" && CapturedMouseName(9).empty() &&
                            CapturedWheelName(-1) == "Wheel Down");
            ResetGameKeys(mice, "swapforce");
            SETTINGS_EXPECT(!GameMouseOn(mice, "swapforce") && mice["swapforce.input"].count("mouse_x") == 0);
            // The global switch: every game; a game's own switch wins; the global value again removes the game's line.
            SetGameMouseOn(mice, "", true);
            SETTINGS_EXPECT(GlobalMouseOn(mice) && GameMouseOn(mice, "giants") && GameMouseOn(mice, "swapforce") &&
                            GameMouseName(mice, "swapforce", find("swapforce", "x")) == "Mouse Left");
            SetGameMouseOn(mice, "giants", false);
            SETTINGS_EXPECT(!GameMouseOn(mice, "giants") && GameMouseOwn(mice, "giants"));
            SetGameMouseOn(mice, "giants", true);
            SETTINGS_EXPECT(GameMouseOn(mice, "giants") && !GameMouseOwn(mice, "giants"));
            // A mouse_ line in [input] (a hand-edited file) reaches every game; a game's own action on it takes it there only.
            mice["input"]["mouse_start"] = "Mouse Middle";
            SETTINGS_EXPECT(GameMouseName(mice, "giants", find("giants", "start")) == "Mouse Middle" &&
                            GameMouseName(mice, "swapforce", find("swapforce", "start")) == "Mouse Middle");
            SetGameMouseButton(mice, "swapforce", find("swapforce", "y"), "Mouse Middle");
            SETTINGS_EXPECT(GameMouseName(mice, "swapforce", find("swapforce", "y")) == "Mouse Middle" &&
                            GameMouseName(mice, "swapforce", find("swapforce", "start")).empty() &&
                            GameMouseName(mice, "giants", find("giants", "start")) == "Mouse Middle");
            SETTINGS_EXPECT(
                ToyboxKeys().size() == 5 && ToyboxKeyName(mice, ToyboxKeys()[0]) == "F6" &&
                ToyboxKeyName(mice, ToyboxKeys()[2]) == "F8" && ToyboxKeyName(mice, ToyboxKeys()[3]) == "F9" &&
                std::string(ToyboxKeys()[4].line) == "key_screens" && ToyboxKeyName(mice, ToyboxKeys()[4]) == "none");
            mice["input"]["key_toybox_add"] = "G";
            SETTINGS_EXPECT(ToyboxKeyName(mice, ToyboxKeys()[1]) == "G");
        }

        // The Toy Box keys are a conflict with each other and with any game's key (both flagged, none changed).
        {
            LauncherConfig keys;
            const std::span<const ToyboxKey> toybox = ToyboxKeys();
            for (const ToyboxKey& key : toybox)
                SETTINGS_EXPECT(!ToyboxKeyConflict(keys, key));
            keys["input"]["key_toybox_add"] = "F8";
            SETTINGS_EXPECT(ToyboxKeyConflict(keys, toybox[1]) && ToyboxKeyConflict(keys, toybox[2]) &&
                            !ToyboxKeyConflict(keys, toybox[0]));
            keys["input"]["key_toybox_add"] = "F7";
            keys["input"]["key_toybox"] = "W"; // SSA's Move up, and every game's
            SETTINGS_EXPECT(ToyboxKeyConflict(keys, toybox[0]));
            for (const char* game : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
                for (const GameKey& key : GameKeys(game))
                    SETTINGS_EXPECT(GameKeyConflict(keys, game, key) == (std::string_view(key.action) == "left_up"));
            keys["ssa.input"]["key_left_up"] = "Up";
            SETTINGS_EXPECT(ToyboxKeyConflict(keys, toybox[0])); // the other games still have W
            keys["ssa.input"]["key_a"] = "f7"; // whatever its case
            SETTINGS_EXPECT(GameKeyConflict(keys, "ssa", GameKeys("ssa")[4]) && ToyboxKeyConflict(keys, toybox[1]));
            SETTINGS_EXPECT(ToyboxKeyName(keys, toybox[1]) == "F7" && keys["ssa.input"]["key_a"] == "f7");
        }

        // "none": a key taken away. A game's none is its own line (the reset arrow brings the inherited key back) and stays
        // its own when [input] is none too; [input]'s none is every inheriting game's; none is never a conflict; a dash.
        {
            LauncherConfig keys;
            const std::span<const ToyboxKey> toybox = ToyboxKeys();
            const GameKey& jump = find("giants", "a");
            SetGameKey(keys, "giants", jump, "none");
            SETTINGS_EXPECT(keys["giants.input"]["key_a"] == "none" && GameKeyOwn(keys, "giants", jump) &&
                            GameKeyName(keys, "giants", jump) == "none");
            ClearGameKey(keys, "giants", jump);
            SETTINGS_EXPECT(GameKeyName(keys, "giants", jump) == "Space");
            const GameKey& up = find("ssa", "left_up");
            SetGlobalKey(keys, up, "none");
            for (const char* game : games)
                SETTINGS_EXPECT(GameKeyName(keys, game, find(game, "left_up")) == "none" &&
                                !GameKeyOwn(keys, game, find(game, "left_up")));
            SetGameKey(keys, "ssa", up, "none");
            SETTINGS_EXPECT(GameKeyOwn(keys, "ssa", up) && keys["ssa.input"]["key_left_up"] == "none");
            SetGameKey(keys, "giants", find("giants", "left_down"), "none");
            SetGameKey(keys, "giants", jump, "none");
            for (const GameKey& key : GameKeys("giants"))
                SETTINGS_EXPECT(!GameKeyConflict(keys, "giants", key));
            SETTINGS_EXPECT(!GlobalKeyConflict(keys, up));
            keys["input"]["key_toybox"] = "none";
            keys["input"]["key_toybox_add"] = "none";
            SETTINGS_EXPECT(ToyboxKeyName(keys, toybox[0]) == "none" && !ToyboxKeyConflict(keys, toybox[0]) &&
                            !ToyboxKeyConflict(keys, toybox[1]));
            SETTINGS_EXPECT(KeyDisplayName("none") == "\xE2\x80\x94");
        }

        // Through the settings file, sections with a dot included.
        fs::path scratch = root / "keys.ini";
        SETTINGS_EXPECT(SaveLauncherConfig(scratch.string(), config));
        LauncherConfig back = LoadLauncherConfig(scratch.string());
        SETTINGS_EXPECT(back["giants.input"]["key_y"] == "X" && back["input"]["key_left_up"] == "T");
        fs::remove(scratch);
        printf("Settings: the global layout and each game's own keys (its own actions and names), the upgrade, reset, "
               "conflicts\n");
    }

    // ---- The command line ------------------------------------------------------------------------------------------------

    // The Controller tab: what each pad button does (pad_<button> in [<game>.input]) and the rumble.
    void PadChecks()
    {
        LauncherConfig config;
        SETTINGS_EXPECT(PadButtons().size() == size_t(PadButtonTotal) && std::string_view(PadButtons()[5]) == "rb");
        // Nothing stored: every button does its own job; the rumble is normal.
        for (int button = 0; button < PadButtonTotal; button++)
            SETTINGS_EXPECT(PadTarget(config, "giants", button) == button);
        SETTINGS_EXPECT(RumbleLevel(config, "giants", 0) == "normal" && RumbleLevel(config, "giants", 1) == "normal");
        // RB does B's job: one line in the game's own section, and the other games and sections are not touched.
        SetPadTarget(config, "giants", 5, 1);
        SETTINGS_EXPECT(config["giants.input"]["pad_rb"] == "b" && PadTarget(config, "giants", 5) == 1);
        SETTINGS_EXPECT(
            PadTarget(config, "ssa", 5) == 5 && config.count("ssa.input") == 0 && config.count("input") == 0);
        SetPadTarget(config, "giants", 12, -1); // the D-pad's up turned off
        SETTINGS_EXPECT(config["giants.input"]["pad_dpad_up"] == "none" && PadTarget(config, "giants", 12) == -1);
        config["giants.input"]["pad_a"] = "nonsense"; // a value the runtime would refuse: the button keeps its own job
        SETTINGS_EXPECT(PadTarget(config, "giants", 0) == 0);
        // A button given back its own job loses its line.
        SetPadTarget(config, "giants", 5, 5);
        SETTINGS_EXPECT(config["giants.input"].count("pad_rb") == 0 && PadTarget(config, "giants", 5) == 5);
        // Reset to defaults: every pad_ and rumble_ line of the game goes, its keys stay.
        config["giants.input"]["key_a"] = "G";
        config["giants.input"]["rumble_p1"] = "strong";
        SetPadTarget(config, "giants", 1, 0);
        ResetPadMap(config, "giants");
        SETTINGS_EXPECT(PadTarget(config, "giants", 1) == 1 && PadTarget(config, "giants", 12) == 12);
        SETTINGS_EXPECT(config["giants.input"]["key_a"] == "G" && RumbleLevel(config, "giants", 0) == "normal");
        config["giants.input"]["rumble_p2"] = "mighty";
        SETTINGS_EXPECT(
            RumbleLevel(config, "giants", 1) == "normal"); // an unknown level reads as normal, as the runtime does
        // The global layout: [input]'s lines reach every game, a game's own wins, the global value again is no line.
        SETTINGS_EXPECT(SharedPadButton(8) && SharedPadButton(9) && SharedPadButton(10) && SharedPadButton(15) &&
                        !SharedPadButton(0) && !SharedPadButton(5));
        // Back does Start's job everywhere; Reset to defaults gives a game's Back the global job again, its A its own.
        SetGlobalPadTarget(config, 9, 8);
        SetPadTarget(config, "giants", 9, 0);
        SetPadTarget(config, "giants", 0, 1);
        ResetPadMap(config, "giants");
        SETTINGS_EXPECT(PadTarget(config, "giants", 9) == 8 && PadTarget(config, "giants", 0) == 0);
        SetGlobalPadTarget(config, 9, 9);
        SetGlobalPadTarget(config, 8, 9); // Start does Back's job everywhere
        SETTINGS_EXPECT(config["input"]["pad_start"] == "back" && PadTarget(config, "ssa", 8) == 9 &&
                        GlobalPadTarget(config, 8) == 9 && !PadOwn(config, "ssa", 8));
        SetPadTarget(config, "ssa", 8, 8);
        SETTINGS_EXPECT(PadOwn(config, "ssa", 8) && config["ssa.input"]["pad_start"] == "start" &&
                        PadTarget(config, "ssa", 8) == 8 && PadTarget(config, "giants", 8) == 9);
        SetPadTarget(config, "ssa", 8, 9);
        SETTINGS_EXPECT(!PadOwn(config, "ssa", 8));
        SetGlobalPadTarget(config, 8, 8);
        SETTINGS_EXPECT(config["input"].count("pad_start") == 0);
        SetRumbleLevel(config, "", 0, "low");
        SETTINGS_EXPECT(RumbleLevel(config, "ssa", 0) == "low" && GlobalRumbleLevel(config, 0) == "low" &&
                        !RumbleOwn(config, "ssa", 0));
        SetRumbleLevel(config, "ssa", 0, "off");
        SETTINGS_EXPECT(RumbleOwn(config, "ssa", 0) && RumbleLevel(config, "ssa", 0) == "off" &&
                        RumbleLevel(config, "giants", 0) == "low");
        SetRumbleLevel(config, "ssa", 0, "low");
        SETTINGS_EXPECT(!RumbleOwn(config, "ssa", 0));
        SETTINGS_EXPECT(std::string_view(RumbleLevels()[0]) == "off" && RumbleLevels().size() == 4);
        // Names: as the pad in use prints them, and the game's word for the button's job.
        SETTINGS_EXPECT(
            PadButtonLabel(5, PadFamily::Xbox360) == "RB" && PadButtonLabel(5, PadFamily::PlayStation) == "R1");
        SETTINGS_EXPECT(
            PadButtonLabel(10, PadFamily::PlayStation) == "L3" && PadButtonLabel(0, PadFamily::Nintendo) == "B");
        SETTINGS_EXPECT(
            PadButtonLabel(12, PadFamily::XboxOne) == "D-pad up" && PadButtonLabel(99, PadFamily::XboxOne).empty());
        SETTINGS_EXPECT(PadActionName("swapforce", 5) == "Attack 2" && PadActionName("swapforce", 4) == "Attack 3");
        SETTINGS_EXPECT(PadActionName("giants", 5).empty() && PadActionName("giants", 12).empty() &&
                        PadActionName("giants", 0) == "Attack 1 / Accept");
        printf("Pad buttons: remap, reset, rumble and names\n");
    }

    void ArgumentChecks()
    {
        const char* none[] = { "Skylauncher" };
        LauncherArguments empty = ParseLauncherArguments(1, none);
        SETTINGS_EXPECT(empty.game.empty() && !empty.play && !empty.help && empty.unknown.empty());
        const char* shortcut[] = { "Skylauncher", "--game", "giants", "--play" };
        LauncherArguments play = ParseLauncherArguments(4, shortcut);
        SETTINGS_EXPECT(play.game == "giants" && play.play && !play.help);
        SETTINGS_EXPECT(!play.afterUpdate);
        const char* restart[] = { "Skylauncher", "--after-update" };
        LauncherArguments updated = ParseLauncherArguments(2, restart);
        SETTINGS_EXPECT(updated.afterUpdate && updated.unknown.empty() && updated.game.empty());
        const char* equals[] = { "Skylauncher", "--game=ssa", "--bogus", "-h", "--game" };
        LauncherArguments mixed = ParseLauncherArguments(5, equals);
        SETTINGS_EXPECT(mixed.game == "ssa" && mixed.help && !mixed.play);
        SETTINGS_EXPECT(mixed.unknown.size() == 2 && mixed.unknown[0] == "--bogus" &&
                        mixed.unknown[1] == "--game"); // no value: unknown
        SETTINGS_EXPECT(std::string(LauncherUsage()).find("--play") != std::string::npos);
        printf("Command line: --game, --game=, --play, --help, --after-update; the rest listed\n");
    }

    // ---- The names of the environment variables ---------------------------------------------------------------------------

    void EnvironmentChecks()
    {
        const char* all[] = { "SKY_LAUNCHER_ZZ", "SKYLAUNCHER_ZZ", "SSA_LAUNCHER_ZZ", "SKY_ZZ", "SSA_ZZ", "SKY_YY",
            "SSA_YY", "SKYLAUNCHER_XX", "SKY_LAUNCHER_XX", "SSA_LAUNCHER_XX", "SKY_LAUNCHER_WW", "SKYLAUNCHER_WW",
            "SSA_LAUNCHER_WW", "ARKEYAN_LAUNCHER_ZZ", "ARKEYAN_ZZ", "ARKEYAN_YY", "ARKEYAN_LAUNCHER_XX",
            "ARKEYAN_LAUNCHER_WW", "ARKEYAN_VV", "SKY_VV", "SSA_VV" };
        auto clear = [&] {
            for (const char* name : all)
                SetEnv(name, "");
        };
        clear();
        // The launcher reads the new name, then SKYLAUNCHER_, then SSA_LAUNCHER_; a game's variable SKY_ then SSA_.
        SETTINGS_EXPECT(LauncherEnv("SKY_LAUNCHER_ZZ") == nullptr);
        SetEnv("SSA_LAUNCHER_ZZ", "c");
        SETTINGS_EXPECT(std::string(LauncherEnv("SKY_LAUNCHER_ZZ")) == "c");
        SetEnv("SKYLAUNCHER_ZZ", "b");
        SETTINGS_EXPECT(std::string(LauncherEnv("SKY_LAUNCHER_ZZ")) == "b");
        SetEnv("SKY_LAUNCHER_ZZ", "a");
        SETTINGS_EXPECT(std::string(LauncherEnv("SKY_LAUNCHER_ZZ")) == "a");
        SetEnv("SSA_ZZ", "game");
        SETTINGS_EXPECT(std::string(arkeyanenv::Get("SKY_ZZ")) == "game");

        // A game is started with both names of everything set: the older kits read SSA_, the newer ones SKY_. The launcher's own
        // environment is left as it is.
        clear();
        SetEnv("SKY_YY", "new");
        SetEnv("SSA_ZZ", "old");
        SetEnv("SKYLAUNCHER_XX", "launcher");
        SetEnv("SSA_LAUNCHER_WW", "oldest");
        SetEnv("SKY_LAUNCHER_ZZ", "kept");
        SetEnv("SSA_LAUNCHER_ZZ", "other"); // both set: neither is replaced
        SetEnv("RL_SESSION", "channel"); // RecompLauncher's, for the game (docs/recomplauncher.md)
        SDL_Environment* game = CreateGameEnvironment();
        SETTINGS_EXPECT(game != nullptr);
        auto var = [&](const char* name) {
            const char* value = SDL_GetEnvironmentVariable(game, name);
            return value != nullptr ? std::string(value) : std::string("<unset>");
        };
        auto own = [](const char* name) {
            const char* value = SDL_getenv(name);
            return value != nullptr ? std::string(value) : std::string("<unset>");
        };
        SETTINGS_EXPECT(var("SSA_YY") == "new" && var("SKY_YY") == "new");
        SETTINGS_EXPECT(var("SKY_ZZ") == "old" && var("SSA_ZZ") == "old");
        SETTINGS_EXPECT(var("SKY_LAUNCHER_XX") == "launcher" && var("SKYLAUNCHER_XX") == "launcher" &&
                        var("SSA_LAUNCHER_XX") == "launcher");
        SETTINGS_EXPECT(var("SKY_LAUNCHER_WW") == "oldest" && var("SKYLAUNCHER_WW") == "oldest" &&
                        var("SSA_LAUNCHER_WW") == "oldest");
        SETTINGS_EXPECT(var("SKY_LAUNCHER_ZZ") == "kept" && var("SSA_LAUNCHER_ZZ") == "other");
        SETTINGS_EXPECT(var("HOME") == own("HOME") && var("PATH") == own("PATH")); // everything else goes along
        SETTINGS_EXPECT(var("RL_SESSION") == "channel");
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "RL_SESSION");
        SETTINGS_EXPECT(own("SSA_YY") == "<unset>" && own("SKY_ZZ") == "<unset>" &&
                        own("SKY_LAUNCHER_XX") == "<unset>" &&
                        own("SSA_LAUNCHER_XX") == "<unset>"); // the launcher's own is unchanged
        // The ARKEYAN_ names too, and the data folder under both its names: a game from a kit before 0.10.0 would
        // otherwise use the Skylanders folder, renamed Arkeyan by the launcher.
        SETTINGS_EXPECT(
            var("ARKEYAN_YY") == "new" && var("ARKEYAN_ZZ") == "old" && var("ARKEYAN_LAUNCHER_XX") == "launcher");
        const std::string data = datadir::Text(datadir::Root());
        SETTINGS_EXPECT(!data.empty() && var("ARKEYAN_DATA") == data && var("SKYLANDERS_DATA") == data);
        SDL_DestroyEnvironment(game);
        SetEnv("ARKEYAN_VV", "now");
        game = CreateGameEnvironment();
        SETTINGS_EXPECT(game != nullptr);
        SETTINGS_EXPECT(var("ARKEYAN_VV") == "now" && var("SKY_VV") == "now" && var("SSA_VV") == "now");
        SDL_DestroyEnvironment(game);
        // Linux under Steam (issue #22): the game gets the system's library path, never Steam's runtime folders.
        SETTINGS_EXPECT(GameLibraryPath("/steam/ubuntu12_32/steam-runtime/lib:/usr/lib", "/opt/lib") == "/opt/lib");
        SETTINGS_EXPECT(GameLibraryPath("/steam/ubuntu12_32/steam-runtime/lib:/usr/lib", "").empty());
        SETTINGS_EXPECT(GameLibraryPath("/a/steam-runtime/pinned_libs_64:/usr/local/lib:/b/ubuntu12_64", nullptr) ==
                        "/usr/local/lib");
        SETTINGS_EXPECT(GameLibraryPath("/usr/lib::/opt/lib", nullptr) == "/usr/lib:/opt/lib");
        SETTINGS_EXPECT(GameLibraryPath(nullptr, nullptr).empty());
        // Set and unset under every name.
        SetGameVariable("SKY_LAUNCHER_WW", "forced");
        SETTINGS_EXPECT(own("SKY_LAUNCHER_WW") == "forced" && own("SKYLAUNCHER_WW") == "forced" &&
                        own("SSA_LAUNCHER_WW") == "forced");
        UnsetGameVariable("SKY_LAUNCHER_WW");
        SETTINGS_EXPECT(own("SKY_LAUNCHER_WW") == "<unset>" && own("SKYLAUNCHER_WW") == "<unset>" &&
                        own("SSA_LAUNCHER_WW") == "<unset>");
        clear();
        printf("Environment: new names first, older names still read, both names given to a game\n");
    }

    // ---- The desktop shortcut --------------------------------------------------------------------------------------------

    void ShortcutChecks(const fs::path& scratch)
    {
        SETTINGS_EXPECT(ShortcutFileName("Skylanders: Giants") == "Skylanders Giants");
        SETTINGS_EXPECT(ShortcutFileName("Skylanders: Spyro's Adventure") == "Skylanders Spyro's Adventure");
        SETTINGS_EXPECT(ShortcutFileName("  A/B*C?  ") == "A B C" && ShortcutFileName(":::") == "Skylanders");
        SETTINGS_EXPECT(ShortcutArguments("giants") == "--game giants --play");
        SETTINGS_EXPECT(ShortcutFileName("Skylanders: Swap Force") == "Skylanders Swap Force" &&
                        ShortcutArguments("swapforce") == "--game swapforce --play");
        SETTINGS_EXPECT(GameVideoSection("swapforce") == "swapforce.video");
        SETTINGS_EXPECT(ShellQuote("/Applications/My Apps/Sky'launcher") == "'/Applications/My Apps/Sky'\\''launcher'");
        SETTINGS_EXPECT(DesktopExecQuote("/opt/sky launcher/run") == "\"/opt/sky launcher/run\"");
        SETTINGS_EXPECT(DesktopExecQuote("/a\"b`c$d%e") == "\"/a\\\"b\\`c\\$d%%e\"");
        SETTINGS_EXPECT(DesktopExecQuote("C:\\x") == "\"C:\\\\\\\\x\"");

        // The icon formats hold the PNG as it is.
        std::vector<uint8_t> png = PngOf(64);
        std::vector<uint8_t> icns = MacIcns(png);
        SETTINGS_EXPECT(icns.size() == 16 + png.size() && std::string(icns.begin(), icns.begin() + 4) == "icns" &&
                        std::string(icns.begin() + 8, icns.begin() + 12) == "icp6");
        SETTINGS_EXPECT(icns[4] == 0 && icns[5] == 0 && icns[6] == 0 && icns[7] == icns.size() &&
                        icns[15] == icns.size() - 8); // big-endian sizes
        SETTINGS_EXPECT(std::equal(png.begin(), png.end(), icns.begin() + 16));
        std::vector<uint8_t> big = MacIcns(PngOf(256));
        SETTINGS_EXPECT(std::string(big.begin() + 8, big.begin() + 12) == "ic08");
        SETTINGS_EXPECT(MacIcns(PngOf(100)).empty() && MacIcns({ 1, 2, 3 }).empty());
        {
            // A real 512 px PNG (the game's icon): the .ico entry holds it halved to 256 px.
            std::vector<uint8_t> pixels(512 * 512 * 4, 200), real;
            auto append = [](void* context, void* data, int size) {
                auto* bytes = static_cast<std::vector<uint8_t>*>(context);
                bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
            };
            SETTINGS_EXPECT(stbi_write_png_to_func(append, &real, 512, 512, 4, pixels.data(), 512 * 4) != 0);
            std::vector<uint8_t> bigIco = WindowsIco(real);
            SETTINGS_EXPECT(bigIco.size() > 22 + 24 && bigIco[6] == 0 && bigIco[22 + 16] == 0 && bigIco[22 + 17] == 0 &&
                            bigIco[22 + 18] == 1 && bigIco[22 + 19] == 0); // IHDR width 256
        }
        std::vector<uint8_t> ico = WindowsIco(png);
        SETTINGS_EXPECT(ico.size() == 22 + png.size() && ico[0] == 0 && ico[1] == 0 && ico[2] == 1 && ico[3] == 0 &&
                        ico[4] == 1 && ico[5] == 0);
        SETTINGS_EXPECT(
            ico[6] == 64 && ico[7] == 64 && ico[10] == 1 && ico[12] == 32 && ico[14] == png.size() && ico[18] == 22);
        SETTINGS_EXPECT(std::equal(png.begin(), png.end(), ico.begin() + 22));
        SETTINGS_EXPECT(WindowsIco(PngOf(256))[6] == 0 && WindowsIco({ 1, 2, 3 }).empty()); // 0 means 256

        // The text files.
        std::string script = MacLaunchScript("/Applications/Skylauncher.app/Contents/MacOS/Skylauncher", "giants");
        SETTINGS_EXPECT(
            script.starts_with("#!/bin/sh\n") &&
            script.find("exec '/Applications/Skylauncher.app/Contents/MacOS/Skylauncher' --game giants --play\n") !=
                std::string::npos);
        std::string plist = MacInfoPlist("Skylanders: Giants & co", "giants", true);
        SETTINGS_EXPECT(plist.find("<string>Skylanders Giants &amp; co</string>") != std::string::npos &&
                        plist.find("<key>CFBundleIconFile</key>") != std::string::npos &&
                        plist.find("<string>launch</string>") != std::string::npos &&
                        plist.find("<string>io.github.mflr0.arkeyan.shortcut.giants</string>") != std::string::npos);
        SETTINGS_EXPECT(MacInfoPlist("X", "ssa", false).find("CFBundleIconFile") == std::string::npos);
        std::string entry = LinuxDesktopEntry("Skylanders: Giants", "/games/Skylauncher.AppImage", "giants",
            "/games/.local/share/Skylanders/Giants/shortcut-icon.png");
        SETTINGS_EXPECT(
            entry.starts_with("[Desktop Entry]\nType=Application\n") &&
            entry.find("\nName=Skylanders Giants\n") != std::string::npos &&
            entry.find("\nExec=\"/games/Skylauncher.AppImage\" --game giants --play\n") != std::string::npos &&
            entry.find("\nIcon=/games/.local/share/Skylanders/Giants/shortcut-icon.png\n") != std::string::npos &&
            entry.find("\nTerminal=false\n") != std::string::npos &&
            entry.find("Categories=Game;") != std::string::npos);
        SETTINGS_EXPECT(LinuxDesktopEntry("X", "/x", "ssa", {}).find("Icon=") == std::string::npos);

        // The files on disk: a Desktop of the test's own, replaced when made again, the script really starting the launcher.
        SetEnv("ARKEYAN_LAUNCHER_DESKTOP", (scratch / "desktop").string());
        SETTINGS_EXPECT(DesktopFolder() == scratch / "desktop");
        SetEnv("ARKEYAN_LAUNCHER_EXE", "/somewhere/Skylauncher");
        SETTINGS_EXPECT(SelfExecutable() == fs::path("/somewhere/Skylauncher"));
        SetEnv("ARKEYAN_LAUNCHER_EXE", "");

        ShortcutSpec spec;
        spec.gameId = "giants";
        spec.gameName = "Skylanders: Giants";
        spec.launcher = scratch / fs::path(u8"été's launcher") / "Skylauncher"; // accents, an apostrophe and a space
        spec.iconPng = png;
        spec.folder = scratch / "desktop";
        spec.iconFolder = scratch / "gamefolder";
        const fs::path occupied = spec.folder / "Skylanders Giants.app";
        Write(occupied / "Contents" / "MacOS" / "game", "unrelated application");
        SETTINGS_EXPECT(!WriteMacApp(spec).ok);
        SETTINGS_EXPECT(Read(occupied / "Contents" / "MacOS" / "game") == "unrelated application");
        fs::remove_all(occupied);
        Write(spec.launcher, "#!/bin/sh\necho \"$@\" > \"" + (scratch / "args.txt").string() + "\"\n");
        fs::permissions(spec.launcher, fs::perms::owner_all);

        ShortcutResult app = WriteMacApp(spec);
        SETTINGS_EXPECT(app.ok && app.file == scratch / "desktop" / "Skylanders Giants.app");
        SETTINGS_EXPECT(
            Read(app.file / "Contents" / "Info.plist") == MacInfoPlist("Skylanders: Giants", "giants", true));
        SETTINGS_EXPECT(Read(app.file / "Contents" / "MacOS" / "launch") == MacLaunchScript(spec.launcher, "giants"));
        SETTINGS_EXPECT(
            Read(app.file / "Contents" / "Resources" / "icon.icns") == std::string(icns.begin(), icns.end()));
        // Installed families take precedence over the fallback PNG, byte for byte.
        const auto installedIco = WindowsIco(PngOf(256));
        fs::create_directories(spec.iconFolder);
        Write(spec.iconFolder / "game_icon.icns", std::string(big.begin(), big.end()));
        Write(spec.iconFolder / "game_icon.ico", std::string(installedIco.begin(), installedIco.end()));
        SETTINGS_EXPECT(ShortcutIco(spec) == installedIco);
        app = WriteMacApp(spec);
        SETTINGS_EXPECT(
            app.ok && Read(app.file / "Contents" / "Resources" / "icon.icns") == std::string(big.begin(), big.end()));
        fs::remove(spec.iconFolder / "game_icon.icns");
        fs::remove(spec.iconFolder / "game_icon.ico");
        SETTINGS_EXPECT(ShortcutIco(spec) == WindowsIco(spec.iconPng));

#ifndef _WIN32
        auto perms = fs::status(app.file / "Contents" / "MacOS" / "launch").permissions();
        SETTINGS_EXPECT((perms & fs::perms::owner_exec) != fs::perms::none);
        std::string command = "'" + (app.file / "Contents" / "MacOS" / "launch").string() + "'";
        SETTINGS_EXPECT(std::system(command.c_str()) == 0);
        SETTINGS_EXPECT(Read(scratch / "args.txt") ==
                        "--game giants --play\n"); // the shortcut started the launcher with its options
        ShortcutSpec spyro = spec;
        spyro.gameId = "ssa";
        spyro.gameName = "Skylanders Spyro's Adventure";
        auto spyroApp = WriteMacApp(spyro);
        SETTINGS_EXPECT(spyroApp.ok);
        command = ShellQuote((spyroApp.file / "Contents" / "MacOS" / "launch").string());
        SETTINGS_EXPECT(std::system(command.c_str()) == 0);
        SETTINGS_EXPECT(Read(scratch / "args.txt") == "--game ssa --play\n");
#endif
        Write(app.file / "stale", "from an older shortcut");
        SETTINGS_EXPECT(WriteMacApp(spec).ok && !fs::exists(app.file / "stale")); // made again: replaced, not merged
        ShortcutSpec noIcon = spec;
        noIcon.iconPng.clear();
        SETTINGS_EXPECT(WriteMacApp(noIcon).ok && !fs::exists(app.file / "Contents" / "Resources" / "icon.icns") &&
                        Read(app.file / "Contents" / "Info.plist").find("CFBundleIconFile") == std::string::npos);

        ShortcutResult desktop = WriteLinuxDesktop(spec);
        SETTINGS_EXPECT(desktop.ok && desktop.file == scratch / "desktop" / "skylanders-giants.desktop");
        SETTINGS_EXPECT(Read(desktop.file) == LinuxDesktopEntry("Skylanders: Giants", spec.launcher, "giants",
                                                  scratch / "gamefolder" / "shortcut-icon.png"));
        SETTINGS_EXPECT(Read(scratch / "gamefolder" / "shortcut-icon.png") == std::string(png.begin(), png.end()));
#ifndef _WIN32
        SETTINGS_EXPECT((fs::status(desktop.file).permissions() & fs::perms::owner_exec) != fs::perms::none);
#endif

        // Where it can't write, it says so.
        ShortcutSpec none = spec;
        none.folder.clear();
        SETTINGS_EXPECT(!CreateDesktopShortcut(none).ok && !CreateDesktopShortcut(none).error.empty());
        none = spec;
        none.launcher.clear();
        SETTINGS_EXPECT(!CreateDesktopShortcut(none).ok);
        // Shortcuts made by a launcher called Skylauncher (0.4.x) start the new one and carry its name; the rest is left as it is.
        {
            const fs::path desktop = scratch / "older-desktop";
            const std::string oldExec = "/Applications/Skylauncher.app/Contents/MacOS/Skylauncher";
            const std::string oldScript = "#!/bin/sh\n# Opens Skylauncher on this game and starts it. Made by "
                                          "Skylauncher (Game settings).\nexec '" +
                                          oldExec + "' --game giants --play\n";
            Write(desktop / "Skylanders Giants.app" / "Contents" / "MacOS" / "launch", oldScript);
            Write(desktop / "Skylanders Giants.app" / "Contents" / "Resources" / "icon.icns", "icon");
            const auto legacyPlist = [](std::string_view name, std::string_view id) {
                std::string plist = MacInfoPlist(name, id, true);
                plist.replace(
                    plist.find(ShortcutBundlePrefix), std::strlen(ShortcutBundlePrefix), LegacyShortcutBundlePrefix);
                return plist;
            };
            Write(desktop / "Skylanders Giants.app" / "Contents" / "Info.plist",
                legacyPlist("Skylanders: Giants", "giants"));
            // Made by a launcher before 0.10.0: only its bundle id changes.
            const fs::path newer = "/Applications/Arkeyan Launcher.app/Contents/MacOS/ArkeyanLauncher";
            Write(desktop / "Skylanders Swap Force.app" / "Contents" / "MacOS" / "launch",
                MacLaunchScript(newer, "swapforce"));
            Write(desktop / "Skylanders Swap Force.app" / "Contents" / "Info.plist",
                legacyPlist("Skylanders: Swap Force", "swapforce"));
            const std::string oldEntry = "[Desktop Entry]\nType=Application\nVersion=1.0\nName=Skylanders: Spyro's "
                                         "Adventure\nComment=Play Skylanders: Spyro's Adventure with Skylauncher\n"
                                         "Exec=\"/games/Skylauncher-x86_64.AppImage\" --game ssa "
                                         "--play\nIcon=/games/shortcut-icon.png\nTerminal=false\nCategories=Game;\n";
            Write(desktop / "skylanders-spyro's-adventure.desktop", oldEntry);
            // Not ours (no --game), already current, and another game's name: untouched.
            Write(desktop / "skylanders-swap-force.desktop",
                "[Desktop Entry]\nName=Skylanders: Swap Force\nComment=with Skylauncher\nExec=/bin/true\n");
            const std::vector<std::pair<std::string, std::string>> games = { { "ssa", "Skylanders: Spyro's Adventure" },
                { "giants", "Skylanders: Giants" }, { "swapforce", "Skylanders: Swap Force" } };
            SETTINGS_EXPECT(RefreshShortcuts(desktop, games, newer) == 3);
            SETTINGS_EXPECT(Read(desktop / "Skylanders Giants.app" / "Contents" / "Info.plist") ==
                            MacInfoPlist("Skylanders: Giants", "giants", true));
            SETTINGS_EXPECT(Read(desktop / "Skylanders Swap Force.app" / "Contents" / "Info.plist") ==
                                MacInfoPlist("Skylanders: Swap Force", "swapforce", false) &&
                            Read(desktop / "Skylanders Swap Force.app" / "Contents" / "MacOS" / "launch") ==
                                MacLaunchScript(newer, "swapforce"));
            SETTINGS_EXPECT(Read(desktop / "Skylanders Giants.app" / "Contents" / "MacOS" / "launch") ==
                            MacLaunchScript(newer, "giants"));
            SETTINGS_EXPECT(
                Read(desktop / "Skylanders Giants.app" / "Contents" / "MacOS" / "launch").find("Skylauncher") ==
                std::string::npos);
            SETTINGS_EXPECT(Read(desktop / "Skylanders Giants.app" / "Contents" / "Resources" / "icon.icns") == "icon");
            const std::string rewritten = Read(desktop / "skylanders-spyro's-adventure.desktop");
            SETTINGS_EXPECT(rewritten == LinuxDesktopEntry("Skylanders: Spyro's Adventure", newer, "ssa",
                                             "/games/shortcut-icon.png") &&
                            rewritten.find("Skylauncher") == std::string::npos);
            SETTINGS_EXPECT(
                Read(desktop / "skylanders-swap-force.desktop").find("Exec=/bin/true") != std::string::npos);
            SETTINGS_EXPECT(RefreshShortcuts(desktop, games, newer) == 0); // once is enough
            SETTINGS_EXPECT(
                RefreshShortcuts(desktop / "nowhere", games, newer) == 0 && RefreshShortcuts(desktop, games, {}) == 0);
        }
        SetEnv("ARKEYAN_LAUNCHER_DESKTOP", "");
        printf("Shortcut: macOS .app (script run), Linux .desktop, Windows .ico, names and quoting, shortcuts of older "
               "launchers rewritten\n");
    }

    // ---- Delete data, uninstall -------------------------------------------------------------------------------------------

    // A built game and its data, as docs/install.md lays them out, in a folder of the test's own.
    GameFolders Populate(const fs::path& root)
    {
        fs::remove_all(root);
        GameFolders folders;
        folders.game = root / "Giants";
        folders.saves = folders.game / "saves";
        Write(folders.game / "SGRecomp.app" / "Contents" / "MacOS" / "SGRecomp", std::string(1000, 'x'));
        Write(folders.game / "install.log", std::string(10, 'l'));
        Write(folders.game / "install-logs" / "compile.txt", std::string(20, 'c'));
        Write(folders.saves / "a" / "GLOBAL.DAT", std::string(100, 's'));
        Write(folders.game / "saves-backup" / "20260101-000000" / "a" / "GLOBAL.DAT", std::string(100, 'b'));
        Write(folders.game / "portal.txt", std::string(5, 'p'));
        Write(folders.game / "achievements.txt", "achievement");
        Write(folders.game / "playtime.txt", "playtime-data");
        Write(folders.game / "pipelines.bin", std::string(300, 'c'));
        Write(folders.game / "launcher-cache" / "title_icon.png", std::string(50, 'i'));
        Write(folders.game / "portraits" / "p.png", std::string(40, 'q'));
        Write(folders.game / "SSARecomp.log", std::string(7, 'g'));
        Write(folders.game / "Arkeyan.log", std::string(3, 'a')); // the same game's log from a kit since 0.8.0
        Write(folders.game / "textures" / "t.dds", std::string(60, 't'));
        Write(folders.game / "figures" / "f.bin", std::string(8, 'f'));
        Write(folders.game / "gamedata" / "default.xex", std::string(4000, 'x')); // the copied game data
        return folders;
    }

    void DataChecks(const fs::path& scratch)
    {
        // The seat of the data folder these paths come from: the helpers answer for the folders they are given.
        SetEnv("ARKEYAN_SAVE_DIR", "");
        GameFolders folders = Populate(scratch / "data");

        GameDataSizes sizes = MeasureGameData(folders);
        SETTINGS_EXPECT(sizes.saves == 100 + 100 + 5 + 11 + 13);
        SETTINGS_EXPECT(sizes.caches == 300 + 50 + 40 + 7 + 3);
        SETTINGS_EXPECT(
            sizes.installed == 1000 + 10 + 20); // the build and its logs; the textures and figures are not its

        // Caches: only the caches go.
        DataResult cleared = ClearGameCaches(folders);
        SETTINGS_EXPECT(cleared.ok && cleared.freed == 300 + 50 + 40 + 7 + 3);
        SETTINGS_EXPECT(!fs::exists(folders.game / "pipelines.bin") && !fs::exists(folders.game / "launcher-cache") &&
                        !fs::exists(folders.game / "portraits") && !fs::exists(folders.game / "SSARecomp.log") &&
                        !fs::exists(folders.game / "Arkeyan.log"));
        SETTINGS_EXPECT(fs::exists(folders.saves / "a" / "GLOBAL.DAT") && fs::exists(folders.game / "SGRecomp.app") &&
                        fs::exists(folders.game / "install.log") && fs::exists(folders.game / "textures" / "t.dds"));
        SETTINGS_EXPECT(
            MeasureGameData(folders).caches == 0 && ClearGameCaches(folders).ok); // twice: nothing left, no error

        // A running game: nothing is deleted.
        folders = Populate(scratch / "data");
        savebackup::SetGameRunning(true, folders.saves);
        SETTINGS_EXPECT(GameIsRunning(folders));
        DataResult refused = DeleteGameData(folders);
        SETTINGS_EXPECT(!refused.ok && refused.freed == 0 && refused.error.find("running") != std::string::npos);
        SETTINGS_EXPECT(!ClearGameCaches(folders).ok);
        LauncherConfig config;
        SETTINGS_EXPECT(!UninstallGame(folders, config).ok);
        SETTINGS_EXPECT(fs::exists(folders.saves / "a" / "GLOBAL.DAT") && fs::exists(folders.game / "SGRecomp.app") &&
                        fs::exists(folders.game / "pipelines.bin"));
        savebackup::SetGameRunning(false, folders.saves);
        SETTINGS_EXPECT(!GameIsRunning(folders));

        // Saves overridden to the game folder itself: uninstalling would take them for the game's files.
        {
            GameFolders inGame = Populate(scratch / "saves-in-game");
            inGame.saves = inGame.game;
            std::ofstream(inGame.game / "slot.sav") << "save";
            SETTINGS_EXPECT(!UninstallGame(inGame, config).ok && fs::exists(inGame.game / "slot.sav") &&
                            fs::exists(inGame.game / "SGRecomp.app"));
        }

        // Delete data: the saves, the backups, the seats and the caches; the game, the textures and the figures stay.
        DataResult deleted = DeleteGameData(folders);
        SETTINGS_EXPECT(deleted.ok && deleted.freed == 229 + 400);
        SETTINGS_EXPECT(!fs::exists(folders.game / "achievements.txt") && !fs::exists(folders.game / "playtime.txt"));
        SETTINGS_EXPECT(!fs::exists(folders.saves) && !fs::exists(folders.game / "saves-backup") &&
                        !fs::exists(folders.game / "portal.txt") && !fs::exists(folders.game / "pipelines.bin") &&
                        !fs::exists(folders.game / "portraits"));
        SETTINGS_EXPECT(fs::exists(folders.game / "SGRecomp.app" / "Contents" / "MacOS" / "SGRecomp") &&
                        fs::exists(folders.game / "install.log") && fs::exists(folders.game / "textures" / "t.dds") &&
                        fs::exists(folders.game / "figures" / "f.bin"));

        // Uninstall: the build goes with its logs, what the player made stays, the settings forget the build.
        folders = Populate(scratch / "data");
        config.clear();
        config["install.aaaa"]["runtime"] = (folders.game / "SGRecomp.app").string();
        config["install.aaaa"]["kit"] = "fake-1";
        config["install.bbbb"]["runtime"] =
            (scratch / "elsewhere" / "SSARecomp").string(); // another game's, not in this folder
        config["giants"]["iso"] = "/discs/giants.iso";
        config["giants.video"]["fps_limit"] = "30";
        DataResult uninstalled = UninstallGame(folders, config);
        SETTINGS_EXPECT(uninstalled.ok && uninstalled.freed >= 1000 + 10 + 20);
        SETTINGS_EXPECT(!fs::exists(folders.game / "SGRecomp.app") && !fs::exists(folders.game / "install.log") &&
                        !fs::exists(folders.game / "install-logs") && !fs::exists(folders.game / "pipelines.bin") &&
                        !fs::exists(folders.game / "SSARecomp.log"));
        SETTINGS_EXPECT(fs::exists(folders.saves / "a" / "GLOBAL.DAT") && fs::exists(folders.game / "saves-backup") &&
                        fs::exists(folders.game / "portal.txt") && fs::exists(folders.game / "textures" / "t.dds") &&
                        fs::exists(folders.game / "figures" / "f.bin") &&
                        fs::exists(folders.game / "launcher-cache" / "title_icon.png") &&
                        fs::exists(folders.game / "portraits" / "p.png"));
        SETTINGS_EXPECT(fs::exists(folders.game / "gamedata" /
                                   "default.xex")); // the copy stays: it is the disc's files, removed from the Disc tab
        SETTINGS_EXPECT(Read(folders.game / "achievements.txt") == "achievement" &&
                        Read(folders.game / "playtime.txt") == "playtime-data");
        SETTINGS_EXPECT(config.count("install.aaaa") == 0 && config.count("install.bbbb") == 1 &&
                        config["giants"]["iso"] == "/discs/giants.iso" && config["giants.video"]["fps_limit"] == "30");

        // A player's disc image next to the build stays, in either folder, alone or in a folder of its own.
        folders = Populate(scratch / "discs");
        folders.files = scratch / "discs-games" / "Giants";
        Write(folders.files / "SGRecomp.exe", std::string(10, 'x'));
        Write(folders.game / "giants.ISO", "iso");
        Write(folders.game / "disc" / "giants.rvz", "rvz");
        Write(folders.files / "giants.xiso", "xiso");
        Write(folders.files / "image", "an image the settings name");
        config.clear();
        config["giants"]["iso"] = (folders.files / "image").string();
        SETTINGS_EXPECT(UninstallGame(folders, config).ok);
        SETTINGS_EXPECT(fs::exists(folders.game / "giants.ISO") && fs::exists(folders.game / "disc" / "giants.rvz") &&
                        fs::exists(folders.files / "giants.xiso") && fs::exists(folders.files / "image"));
        SETTINGS_EXPECT(!fs::exists(folders.files / "SGRecomp.exe") && !fs::exists(folders.game / "SGRecomp.app"));

        // A custom save folder and migration's conflict copies are still player data when uninstalling a game.
        folders = Populate(scratch / "cached-saves");
        folders.saves = folders.game / "launcher-cache" / "custom-saves";
        Write(folders.saves / "slot.sav", "save");
        SETTINGS_EXPECT(ClearGameCaches(folders).ok);
        SETTINGS_EXPECT(Read(folders.saves / "slot.sav") == "save");

        folders = Populate(scratch / "custom-data");
        folders.saves = folders.game / "custom" / "slots";
        Write(folders.saves / "slot.sav", "save");
        Write(savebackup::BackupRoot(folders.saves) / "slot.sav", "backup");
        Write(folders.game / "saves.old-20260101" / "slot.sav", "old save");
        Write(folders.game / "figures.old-20260101" / "toy.bin", "old figure");
        SETTINGS_EXPECT(UninstallGame(folders, config).ok);
        SETTINGS_EXPECT(
            fs::exists(folders.saves / "slot.sav") && fs::exists(savebackup::BackupRoot(folders.saves) / "slot.sav"));
        SETTINGS_EXPECT(fs::exists(folders.game / "saves.old-20260101" / "slot.sav") &&
                        fs::exists(folders.game / "figures.old-20260101" / "toy.bin"));

        // A symlink standing for the whole game folder must not delete files in its destination.
        const GameFolders outside = Populate(scratch / "outside-data");
        fs::path linked = scratch / "linked-game";
        std::error_code linkError;
        fs::create_directory_symlink(outside.game, linked, linkError);
        if (!linkError)
        {
            GameFolders alias{ linked, linked / "saves" };
            // Wine does not report its links as links (TestUnderWine).
            SETTINGS_EXPECT(TestUnderWine() || (!ClearGameCaches(alias).ok && !DeleteGameData(alias).ok &&
                                                   !UninstallGame(alias, config).ok));
            SETTINGS_EXPECT(
                fs::exists(outside.saves / "a" / "GLOBAL.DAT") && fs::exists(outside.game / "pipelines.bin"));
        }
        else
            printf("SKIP game-folder symlink: %s\n", linkError.message().c_str());

        // A game with no folder, or none to name: refused, and nothing outside is touched.
        GameFolders nothing;
        SETTINGS_EXPECT(
            !DeleteGameData(nothing).ok && !UninstallGame(nothing, config).ok && MeasureGameData(nothing).saves == 0);
        SETTINGS_EXPECT(fs::exists(scratch / "data" / "Giants" / "textures" / "t.dds"));

        // FoldersOf names the game's folder in the data folder, and ARKEYAN_SAVE_DIR moves the saves.
        SetEnv("ARKEYAN_DATA", (scratch / "root").string());
        SetEnv("ARKEYAN_LAUNCHER_DATA", "");
        SETTINGS_EXPECT(FoldersOf("giants").game == scratch / "root" / "Giants" &&
                        FoldersOf("giants").saves == scratch / "root" / "Giants" / "saves");
        SETTINGS_EXPECT(FoldersOf("ssa").game == scratch / "root" / "SSA");
        SetEnv("ARKEYAN_SAVE_DIR", (scratch / "elsewhere-saves").string());
        SETTINGS_EXPECT(FoldersOf("ssa").saves == scratch / "elsewhere-saves");
        SetEnv("ARKEYAN_SAVE_DIR", "");
        // Another profile's achievements and play time are its own: deleting its data never takes the first profile's.
        SetEnv("ARKEYAN_PROFILE_DIR", (scratch / "kaos").string());
        {
            const GameFolders kaos = FoldersOf("giants");
            SETTINGS_EXPECT(kaos.player == scratch / "kaos" / "Giants");
            fs::create_directories(kaos.game);
            fs::create_directories(kaos.player);
            Write(kaos.game / "achievements.txt", "first");
            Write(kaos.player / "achievements.txt", "kaos");
            SETTINGS_EXPECT(MeasureGameData(kaos).saves == 4 && DeleteGameData(kaos).ok);
            SETTINGS_EXPECT(
                fs::exists(kaos.game / "achievements.txt") && !fs::exists(kaos.player / "achievements.txt"));
        }
        SetEnv("ARKEYAN_PROFILE_DIR", "");
        // A link in a folder that goes (a junction on Windows too): the link goes, never what it points at.
        {
            const fs::path tree = scratch / "linked-tree", kept = scratch / "link-target";
            fs::create_directories(tree / "sub");
            fs::create_directories(kept);
            Write(kept / "keep.txt", "keep");
            std::error_code error;
            fs::create_directory_symlink(kept, tree / "sub" / "link", error);
            // Wine makes the link but reports it as a plain folder, to the system and the standard library alike.
            std::error_code statusError;
            if (!error && fs::is_symlink(fs::symlink_status(tree / "sub" / "link", statusError)))
            {
                SETTINGS_EXPECT(datadir::IsLink(tree / "sub" / "link") && !datadir::IsLink(tree / "sub"));
                SETTINGS_EXPECT(datadir::RemoveTree(tree, error) == 3 && !error && !fs::exists(tree) &&
                                fs::exists(kept / "keep.txt"));
                SETTINGS_EXPECT(datadir::RemoveTree(tree, error) == 0 && !error);
            }
        }
        {
            const fs::path file = scratch / "config.ini", protectedFile = scratch / "protected.txt";
            Write(protectedFile, "keep");
            std::error_code error;
            fs::create_symlink(protectedFile, fs::path(file.string() + ".tmp"), error);
            if (!error)
            {
                LauncherConfig saved;
                saved["launcher"]["language"] = "en";
                SETTINGS_EXPECT(SaveLauncherConfig(file.string(), saved));
                SETTINGS_EXPECT(Read(protectedFile) == "keep");
                SETTINGS_EXPECT(LoadLauncherConfig(file.string()) == saved && !fs::is_symlink(file));
            }
            else
                printf("SKIP settings temporary symlink: %s\n", error.message().c_str());
        }
        printf("Delete data and uninstall: sizes, caches only, refused while the game runs, what stays, on a scratch "
               "folder\n");
    }
}

namespace
{
    // A game's language lists follow its disc: stored at the check, filtered, the saved choice off the disc shows the default.
    void DiscLanguageChecks(const fs::path& scratch)
    {
        using namespace launcher_ui;
        using V = std::vector<std::string>;
        auto values = [](const std::vector<Choice>& choices) {
            V out;
            for (const Choice& choice : choices)
                out.push_back(choice.value);
            return out;
        };

        SETTINGS_EXPECT(OffersLanguage({}, "fr") && OffersLanguage({ "en" }, "") &&
                        OffersLanguage({ "en", "fr" }, "fr") && !OffersLanguage({ "en" }, "fr"));

        LauncherConfig config;
        art::DiscLanguages europe{ { "es", "it" }, { "es", "it" } };
        StoreDiscLanguages(config, "swapforce", europe);
        SETTINGS_EXPECT(config["swapforce"]["disc_text_languages"] == "es,it");
        // Nothing chosen: the launcher's language (text) or the text's (voices) when the disc holds it, else the game's default.
        const std::vector<std::string> enFr = { "en", "fr" }, frNl = { "fr", "nl" };
        SETTINGS_EXPECT(
            GameLanguageToPass("", enFr, true, "fr") == "fr" && GameLanguageToPass("", enFr, false, "fr") == "fr");
        // Giants with French text and an English launcher: "Same as text" gives French voices, not the launcher's English.
        SETTINGS_EXPECT(GameLanguageToPass("", enFr, false, GameLanguageToPass("fr", enFr, true, "en")) == "fr");
        SETTINGS_EXPECT(GameLanguageToPass("en", enFr, false, "fr") == "en" &&
                        GameLanguageToPass("", { "en" }, false, "fr").empty());
        SETTINGS_EXPECT(
            GameLanguageToPass("", { "en" }, true, "fr").empty() && GameLanguageToPass("", {}, true, "fr").empty());
        SETTINGS_EXPECT(
            GameLanguageToPass("en", enFr, true, "fr") == "en" && GameLanguageToPass("de", frNl, true, "en") == "fr");
        SETTINGS_EXPECT(
            GameLanguageToPass("de", frNl, false, "en").empty() && GameLanguageToPass("de", {}, true, "en") == "de");
        // Japanese alone: the launcher's language, for the game's F3 menu.
        SETTINGS_EXPECT(GameLanguageToPass("", { "ja" }, true, "fr") == "fr" &&
                        GameLanguageToPass("", { "ja" }, false, "fr").empty());
        // Languages added to a Japanese game: Japanese only for who chose it.
        const std::vector<std::string> added = { "en", "de", "fr", "ja" };
        SETTINGS_EXPECT(
            GameLanguageToPass("", added, true, "fr") == "fr" && GameLanguageToPass("", added, true, "sv") == "en" &&
            GameLanguageToPass("ja", added, true, "fr") == "ja" && GameLanguageToPass("", added, false, "de") == "de");
        art::DiscLanguages back = StoredDiscLanguages(config, "swapforce");
        SETTINGS_EXPECT(back.text == europe.text && back.voice == europe.voice);
        // It survives the settings file.
        fs::path file = scratch / "disc-languages.ini";
        SETTINGS_EXPECT(SaveLauncherConfig(file.string(), config));
        art::DiscLanguages loaded = StoredDiscLanguages(LoadLauncherConfig(file.string()), "swapforce");
        SETTINGS_EXPECT(loaded.text == europe.text && loaded.voice == europe.voice);
        fs::remove(file);

        // Swap Force Europe: Spanish and Italian only; the choice that was saved is not there, so the first (the default) is shown.
        std::vector<Choice> text = GameLanguageChoices(config, "swapforce", false);
        SETTINGS_EXPECT(values(text) == V({ "es", "it" }));
        SETTINGS_EXPECT(ChoiceIndex(text, "fr", 0) == 0 && ChoiceIndex(text, "it", 0) == 1);

        // Spyro's Adventure with voices on the disc but one text language less: each list on its own.
        StoreDiscLanguages(config, "ssa", { { "en", "fr", "de" }, { "en", "es" } });
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "ssa", false)) == V({ "en", "fr", "de" }));
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "ssa", true)) == V({ "", "en", "es" }));

        // Every game with its own voice choice offers "Same as text" first, whatever the disc says.
        StoreDiscLanguages(config, "giants", { { "en", "fr" }, { "en", "fr" } });
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "giants", true)) == V({ "", "en", "fr" }));

        // Trap Team: the languages of the disc, text and voices, in the launcher's order, whatever order they were stored in.
        StoreDiscLanguages(config, "trapteam", { { "fr", "nl" }, { "fr", "nl" } });
        SETTINGS_EXPECT(config["trapteam"]["disc_text_languages"] == "fr,nl");
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "trapteam", false)) == V({ "fr", "nl" }));
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "trapteam", true)) == V({ "fr", "nl" }));
        StoreDiscLanguages(config, "trapteam", { { "de", "en" }, { "en" } });
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "trapteam", false)) == V({ "en", "de" }));
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "trapteam", true)) == V({ "en" }));

        // SuperChargers Racing: the languages of its disc a Wii console has, nothing stored; the launcher's own passed when
        // one of them (the game takes the console's), nothing else.
        SETTINGS_EXPECT(
            values(GameLanguageChoices(config, "racing", false)) == V({ "en", "fr", "de", "es", "it", "nl" }));
        const std::vector<std::string> racing = StoredDiscLanguages(config, "racing").text;
        SETTINGS_EXPECT(
            GameLanguageToPass("", racing, true, "fr") == "fr" && GameLanguageToPass("", racing, true, "sv").empty());
        SETTINGS_EXPECT(GameLanguageToPass("it", racing, true, "fr") == "it");

        // Languages beyond Giants' twelve are named, with a word of the launcher's where the font cannot draw the language's own,
        // in English and in French; a code nobody knows is ignored (and a list of such codes alone is as if nothing were stored).
        StoreDiscLanguages(config, "swapforce", { { "ru", "pl", "ja", "xx", "en" }, { "en", "ru" } });
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "swapforce", false)) == V({ "en", "pl", "ru", "ja" }));
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "swapforce", true)) == V({ "", "en", "ru" }));
        for (const char* code : { "es-419", "pt", "pl", "ru", "cs", "hu", "tr", "el", "ja", "ko", "zh", "sv" })
        {
            const Choice* named = nullptr;
            for (const Choice& choice : AllLanguageChoices)
                if (std::string(choice.value) == code)
                    named = &choice;
            SETTINGS_EXPECT(named != nullptr);
            i18n::SetLanguage("fr");
            const std::string french = named != nullptr ? i18n::Tr(named->label) : "";
            i18n::SetLanguage("en");
            const std::string english = named != nullptr ? i18n::Tr(named->label) : "";
            SETTINGS_EXPECT(!english.empty() && !french.empty());
            if (std::string(code) == "ru" || std::string(code) == "el" || std::string(code) == "ja" ||
                std::string(code) == "ko" || std::string(code) == "zh")
                SETTINGS_EXPECT(french != english); // a word of the launcher's: translated
            else
                SETTINGS_EXPECT(french == english); // the language's own name
        }
        StoreDiscLanguages(config, "trapteam", { { "xx", "yy" }, { "zz" } });
        SETTINGS_EXPECT(values(GameLanguageChoices(config, "trapteam", false)) == V({ "en" }) &&
                        values(GameLanguageChoices(config, "trapteam", true)) == V({ "en" }));
        StoreDiscLanguages(config, "ssa", { { "xx" }, { "xx" } });
        SETTINGS_EXPECT(GameLanguageChoices(config, "ssa", false).size() == 10);

        // Nothing stored (a game checked before this version): today's full lists; Swap Force's was English and French, Trap Team's
        // is English.
        LauncherConfig old;
        SETTINGS_EXPECT(GameLanguageChoices(old, "ssa", false).size() == 10 &&
                        GameLanguageChoices(old, "giants", false).size() == 12);
        SETTINGS_EXPECT(GameLanguageChoices(old, "giants", true).size() == 13);
        SETTINGS_EXPECT(values(GameLanguageChoices(old, "swapforce", true)) == V({ "", "en", "fr" }));
        SETTINGS_EXPECT(values(GameLanguageChoices(old, "trapteam", false)) == V({ "en" }));
        // Forgetting the disc clears them.
        StoreDiscLanguages(config, "swapforce", {});
        SETTINGS_EXPECT(config["swapforce"].count("disc_text_languages") == 0 &&
                        StoredDiscLanguages(config, "swapforce").text.empty());
        printf("Disc languages: stored, filtered, the default when the choice is not on the disc, the full list when "
               "unknown\n");
    }

    // The launcher's own language: never the shown game's; an old "game" is the system's and goes at the next save.
    void LauncherLanguageChecks(const fs::path& scratch)
    {
        using namespace launcher_ui;
        const std::vector<std::string> system = { "ja", "fr", "en" };
        fs::path file = scratch / "launcher-language.ini";
        Write(file, "[launcher]\nlanguage=game\ngame=ssa\n[ssa]\nlanguage=fr\n[giants]\nlanguage=de\n");
        LauncherConfig config = LoadLauncherConfig(file.string());
        // An old "game" is the system's language (the first one the launcher has) and is not kept.
        SETTINGS_EXPECT(config["launcher"].count("language") == 0);
        SETTINGS_EXPECT(i18n::Resolve(SettingGet(config, "launcher", "language"), system) == "fr");
        SETTINGS_EXPECT(SaveLauncherConfig(file.string(), config));
        SETTINGS_EXPECT(LoadLauncherConfig(file.string())["launcher"].count("language") == 0); // gone at the next save
        // Showing another game, with its own text language, leaves the launcher's language alone.
        config["launcher"]["language"] = "en";
        config["launcher"]["game"] = "giants";
        SETTINGS_EXPECT(i18n::Resolve(SettingGet(config, "launcher", "language"), system) == "en");
        config["launcher"]["game"] = "ssa";
        SETTINGS_EXPECT(i18n::Resolve(SettingGet(config, "launcher", "language"), system) == "en");
        // A chosen language is what the next file keeps.
        SETTINGS_EXPECT(SaveLauncherConfig(file.string(), config));
        SETTINGS_EXPECT(LoadLauncherConfig(file.string())["launcher"]["language"] == "en");
        fs::remove(file);
        printf("Launcher language: never the shown game's, an old game is the system's and goes at the next save\n");
    }
}

namespace
{
    // ---- The Games folder ([launcher] games=; docs/install.md, "Games folder") ------------------------------------------

    std::string Value(const char* name)
    {
        const char* value = SDL_getenv(name);
        return value != nullptr ? value : "";
    }

    bool HasVariable(const GameLaunch& launch, const char* name, const std::string& value)
    {
        for (const auto& [key, held] : launch.variables)
            if (key == name && held == value)
                return true;
        return false;
    }

    // A game built in `files` (its runtime, icon and HD textures) with its data in `data`, recorded in `config`.
    fs::path BuildIn(LauncherConfig& config, const fs::path& files, const fs::path& data, const std::string& sha,
        bool knowsGamesFolder)
    {
        const fs::path runtime = files / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp";
        Write(runtime, std::string(1000, 'r'));
        fs::permissions(runtime, fs::perms::owner_exec, fs::perm_options::add);
        Write(files / "game_icon.png", std::string(30, 'i'));
        Write(files / "textures-hd" / "a.dds", std::string(2000, 'h'));
        Write(files / "gamedata" / "default.xex", std::string(3000, 'x'));
        Write(data / "saves" / "slot.sav", std::string(100, 's'));
        Write(data / "layout.txt", "data=skylanders\n");
        Write(data / "install.log", std::string(10, 'l'));
        Write(data / "textures" / "pack.dds", std::string(60, 't'));
        Write(data / "portraits" / "p.png", std::string(40, 'q'));
        config["install." + sha]["runtime"] = datadir::Text(runtime);
        config["install." + sha]["kit"] = "fake";
        if (knowsGamesFolder)
            config["install." + sha]["games_folder"] = "1";
        config["ssa"]["iso"] = datadir::Text(files / "gamedata");
        return runtime;
    }

    void GamesFolderChecks(const fs::path& scratch)
    {
        fs::remove_all(scratch);
        const fs::path data = scratch / "data", games = scratch / "games", other = scratch / "other";
        fs::create_directories(data);
        fs::create_directories(games);
        fs::create_directories(other);
        const std::string savedData = Value("ARKEYAN_LAUNCHER_DATA"), savedRoot = Value("ARKEYAN_DATA"),
                          savedSaves = Value("ARKEYAN_SAVE_DIR");
        SetEnv("ARKEYAN_LAUNCHER_DATA", data.string());
        SetEnv("ARKEYAN_DATA", data.string());
        SetEnv("ARKEYAN_SAVE_DIR", "");
        SetActiveGame("ssa");

        // Empty: today's layout, everything in <data>/<Game>.
        LauncherConfig config;
        ApplyGamesFolder(config);
        SETTINGS_EXPECT(GamesFolder().empty() && !GamesFolderMissing());
        SETTINGS_EXPECT(GameInstallFolder({}) == data / "SSA" && GameFilesFolder("giants") == data / "Giants");
        SETTINGS_EXPECT(datadir::GameFiles("ssa") == datadir::Game("ssa"));

        // Set: the built game goes to <games>/<Game>, the rest stays; the shared code (the game, the builder) agrees.
        config["launcher"]["games"] = datadir::Text(games);
        ApplyGamesFolder(config);
        SETTINGS_EXPECT(GamesFolder() == games && Value("ARKEYAN_GAMES_DIR") == datadir::Text(games));
        SETTINGS_EXPECT(GameInstallFolder({}) == games / "SSA" && GameFilesFolder("giants") == games / "Giants");
        SETTINGS_EXPECT(GameDataFolder("ssa") == data / "SSA" && FoldersOf("ssa").game == data / "SSA" &&
                        FoldersOf("ssa").files == games / "SSA");
        SETTINGS_EXPECT(
            datadir::GameFiles("ssa") == games / "SSA" && gamedata::Folder("ssa") == games / "SSA" / "gamedata");

        // A support report hides where the games folder is (a drive's name often is the player's).
        {
            launcher_report::Identity identity;
            identity.gamesFolder = "/Volumes/Alice Drive/Games";
            SETTINGS_EXPECT(launcher_report::Redact("run /Volumes/Alice Drive/Games/SSA/x", identity) ==
                            "run <games folder>/SSA/x");
            SETTINGS_EXPECT(launcher_report::CurrentIdentity({}).gamesFolder == datadir::Text(games));
        }

        // The game PLAY starts gets ARKEYAN_GAMES_DIR; a game built here is not an older layout (layout.txt is data side).
        {
            LauncherConfig launchConfig = config;
            const fs::path runtime = BuildIn(launchConfig, games / "SSA", data / "SSA", "aaaa", true);
            GameLaunch launch = PrepareGameLaunch(
                *FindGame("ssa"), launchConfig, datadir::Text(scratch / "launch.ini"), datadir::Text(runtime));
            SETTINGS_EXPECT(!launch.runtime.empty() && HasVariable(launch, "ARKEYAN_GAMES_DIR", datadir::Text(games)));
            SETTINGS_EXPECT(!HasVariable(launch, "ARKEYAN_SAVE_DIR", datadir::Text(games / "SSA" / "saves")));
            SETTINGS_EXPECT(!IsOlderLayoutBuild(runtime, games / "SSA", data / "SSA"));
            // One run's display: RecompLauncher's Big Picture, or its setting, for the runtimes that take one.
            auto display = [&](const char* id) {
                const auto options = PrepareGameLaunch(
                    *FindGame(id), launchConfig, datadir::Text(scratch / "launch.ini"), datadir::Text(runtime))
                                         .arguments;
                return options.empty() ? std::string() : options.back();
            };
            SETTINGS_EXPECT(display("ssa").empty() && display("trapteam_wiiu").empty());
            SetEnv("RECOMPLAUNCHER", "1");
            SetEnv("RECOMPLAUNCHER_MODE", "bigpicture");
            for (const char* id : { "ssa", "trapteam_wiiu", "ssa_3ds" })
                SETTINGS_EXPECT(display(id) == "--fullscreen");
            SetRunChoices({ { "--windowed" }, {} });
            SETTINGS_EXPECT(
                display("ssa") == "--windowed" && display("racing").empty() && display("lostislands").empty());
            SetRunChoices({});
            SetEnv("RECOMPLAUNCHER", "");
            SetEnv("RECOMPLAUNCHER_MODE", "");
            fs::remove_all(games / "SSA");
            fs::remove_all(data / "SSA");
        }

        // A build from before the games folder keeps reading textures-hd/ and gamedata/ in the data folder.
        Write(data / "SSA" / "textures-hd" / "a.dds", "old");
        SETTINGS_EXPECT(GameFileOf("ssa", "textures-hd") == data / "SSA" / "textures-hd");
        Write(games / "SSA" / "textures-hd" / "a.dds", "new");
        SETTINGS_EXPECT(GameFileOf("ssa", "textures-hd") == games / "SSA" / "textures-hd");
        SETTINGS_EXPECT(GameFileOf("ssa", "gamedata") == games / "SSA" / "gamedata");
        fs::remove_all(games / "SSA");
        fs::remove_all(data / "SSA");

        // The folder is gone (an unplugged drive): said, and nothing is built in its place.
        config["launcher"]["games"] = datadir::Text(scratch / "unplugged");
        ApplyGamesFolder(config);
        SETTINGS_EXPECT(
            GamesFolderMissing() && std::string(GamesFolderMissingMessage()) ==
                                        "The games folder isn't there. Plug in the drive, or choose another folder.");
        {
            GameInstaller installer;
            const auto kit = InstallKitIn(LAUNCHER_FAKE_KIT);
            SETTINGS_EXPECT(kit.has_value() && kit->gamesFolder);
            SETTINGS_EXPECT(
                !installer.Start(kit, "synthetic.iso", GameInstallFolder({}), false, GameDataFolder("ssa")));
            const InstallProgress state = installer.Snapshot();
            SETTINGS_EXPECT(state.startFailed && state.error == GamesFolderMissingMessage());
            SETTINGS_EXPECT(!fs::exists(scratch / "unplugged") && !fs::exists(data / "SSA" / "install.log"));
        }
        config["launcher"]["games"] = datadir::Text(games);
        ApplyGamesFolder(config);
        SETTINGS_EXPECT(!GamesFolderMissing());

        // Refused folders: inside a game's folder (either side), the kits, a missing one.
        fs::create_directories(data / "SSA" / "inside");
        fs::create_directories(games / "Giants" / "inside");
        fs::create_directories(data / "kit" / "v1" / "x");
        SETTINGS_EXPECT(gamesfolder::Check({}) == gamesfolder::Refusal::None);
        SETTINGS_EXPECT(gamesfolder::Check(other) == gamesfolder::Refusal::None);
        SETTINGS_EXPECT(gamesfolder::Check(data / "SSA") == gamesfolder::Refusal::InGame);
        SETTINGS_EXPECT(gamesfolder::Check(data / "SSA" / "inside") == gamesfolder::Refusal::InGame);
        SETTINGS_EXPECT(gamesfolder::Check(games / "Giants" / "inside") == gamesfolder::Refusal::InGame);
        SETTINGS_EXPECT(gamesfolder::Check(data / "kit" / "v1" / "x") == gamesfolder::Refusal::InKits);
        SETTINGS_EXPECT(gamesfolder::Check(scratch / "nowhere") == gamesfolder::Refusal::Missing);
        SETTINGS_EXPECT(std::string(gamesfolder::RefusalText(gamesfolder::Refusal::InGame)).size() > 0);
#if !defined(_WIN32)
        if (geteuid() != 0) // root writes anywhere
        {
            fs::create_directories(scratch / "locked");
            fs::permissions(scratch / "locked", fs::perms::owner_read | fs::perms::owner_exec);
            SETTINGS_EXPECT(gamesfolder::Check(scratch / "locked") == gamesfolder::Refusal::ReadOnly);
            fs::permissions(scratch / "locked", fs::perms::owner_all);
        }
#endif
        fs::remove_all(data / "SSA");
        fs::remove_all(games / "Giants");
        fs::remove_all(data / "kit");

        // Remove game: that game's files in both folders; the saves, the textures and the copied game data stay.
        {
            LauncherConfig removeConfig = config;
            BuildIn(removeConfig, games / "SSA", data / "SSA", "aaaa", true);
            Write(games / "SSA" / "notices.txt", "n");
            DataResult removed = UninstallGame(FoldersOf("ssa"), removeConfig);
            SETTINGS_EXPECT(removed.ok && removed.freed >= 1000 + 30 + 2000 + 10);
            SETTINGS_EXPECT(!fs::exists(games / "SSA" / "SSARecomp.app") &&
                            !fs::exists(games / "SSA" / "game_icon.png") &&
                            !fs::exists(games / "SSA" / "textures-hd") && !fs::exists(data / "SSA" / "install.log") &&
                            !fs::exists(data / "SSA" / "layout.txt"));
            SETTINGS_EXPECT(fs::exists(data / "SSA" / "saves" / "slot.sav") && fs::exists(data / "SSA" / "textures") &&
                            fs::exists(games / "SSA" / "gamedata" / "default.xex"));
            SETTINGS_EXPECT(removeConfig.count("install.aaaa") == 0);
            SETTINGS_EXPECT(MeasureGameData(FoldersOf("ssa")).installed == 0);
            fs::remove_all(games / "SSA");
            fs::remove_all(data / "SSA");
        }

        // The move, data folder -> games folder, renamed (one volume): the built game, textures-hd and gamedata; the rest
        // stays; the settings point at the new places.
        const std::atomic<bool> go{ false };
        {
            LauncherConfig moveConfig;
            ApplyGamesFolder(moveConfig);
            BuildIn(moveConfig, data / "SSA", data / "SSA", "aaaa", true);
            moveConfig["install.aaaa"]["macos"] = "26A1";
            gamesfolder::Plan plan = gamesfolder::MakePlan(moveConfig, {}, games);
            SETTINGS_EXPECT(plan.entries.size() == 4 && plan.bytes == 1000 + 30 + 2000 + 3000);
            gamesfolder::Result result = gamesfolder::Move(plan, {}, go);
            SETTINGS_EXPECT(result.state == gamesfolder::Result::State::Done);
            SETTINGS_EXPECT(
                Read(games / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp") == std::string(1000, 'r') &&
                fs::exists(games / "SSA" / "textures-hd" / "a.dds") &&
                fs::exists(games / "SSA" / "gamedata" / "default.xex"));
            SETTINGS_EXPECT(!fs::exists(data / "SSA" / "SSARecomp.app") && !fs::exists(data / "SSA" / "gamedata") &&
                            fs::exists(data / "SSA" / "saves" / "slot.sav") &&
                            fs::exists(data / "SSA" / "layout.txt") && fs::exists(data / "SSA" / "install.log") &&
                            fs::exists(data / "SSA" / "textures") && fs::exists(data / "SSA" / "portraits"));
            gamesfolder::Record(moveConfig, plan);
            SETTINGS_EXPECT(moveConfig["launcher"]["games"] == datadir::Text(games));
            SETTINGS_EXPECT(moveConfig["install.aaaa"]["runtime"] ==
                            datadir::Text(games / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp"));
            SETTINGS_EXPECT(moveConfig["ssa"]["iso"] == datadir::Text(games / "SSA" / "gamedata"));
            SETTINGS_EXPECT(moveConfig["install.aaaa"]["macos"] == "moved"); // its shaders are prepared again
            ApplyGamesFolder(moveConfig);

            // Back again, copied (two volumes): copied, checked, then the old copy deleted; the settings follow.
            plan = gamesfolder::MakePlan(moveConfig, games, {});
            SETTINGS_EXPECT(plan.entries.size() == 4);
            gamesfolder::Options copy;
            copy.forceCopy = true;
            uint64_t reported = 0;
            copy.progress = [&](uint64_t done) { reported = done; };
            result = gamesfolder::Move(plan, copy, go);
            SETTINGS_EXPECT(result.state == gamesfolder::Result::State::Done && reported == plan.bytes);
            SETTINGS_EXPECT(
                Read(data / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp") == std::string(1000, 'r') &&
                Read(data / "SSA" / "gamedata" / "default.xex") == std::string(3000, 'x'));
            SETTINGS_EXPECT(!fs::exists(games / "SSA")); // its emptied folder goes, the games folder itself stays
            SETTINGS_EXPECT(fs::is_directory(games));
#if !defined(_WIN32)
            // The copy keeps the game runnable.
            SETTINGS_EXPECT(
                (fs::status(data / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp").permissions() &
                    fs::perms::owner_exec) != fs::perms::none);
#endif
            gamesfolder::Record(moveConfig, plan);
            SETTINGS_EXPECT(moveConfig["launcher"].count("games") == 0);
            SETTINGS_EXPECT(moveConfig["install.aaaa"]["runtime"] ==
                            datadir::Text(data / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp"));
            SETTINGS_EXPECT(moveConfig["ssa"]["iso"] == datadir::Text(data / "SSA" / "gamedata"));

            // Stopped half way through a copy: the old copy is all there, the new place has nothing.
            plan = gamesfolder::MakePlan(moveConfig, {}, games);
            std::atomic<bool> stop{ false };
            gamesfolder::Options halt;
            halt.forceCopy = true;
            halt.progress = [&](uint64_t done) {
                if (done > 0)
                    stop = true;
            };
            result = gamesfolder::Move(plan, halt, stop);
            SETTINGS_EXPECT(result.state == gamesfolder::Result::State::Stopped);
            SETTINGS_EXPECT(
                Read(data / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp") == std::string(1000, 'r') &&
                Read(data / "SSA" / "textures-hd" / "a.dds") == std::string(2000, 'h') &&
                Read(data / "SSA" / "gamedata" / "default.xex") == std::string(3000, 'x'));
            SETTINGS_EXPECT(!fs::exists(games / "SSA") || fs::is_empty(games / "SSA"));

            // Stopped after a rename (one volume): what was renamed comes back.
            stop = false;
            gamesfolder::Options renameHalt;
            renameHalt.progress = [&](uint64_t done) {
                if (done > 0)
                    stop = true;
            };
            result = gamesfolder::Move(plan, renameHalt, stop);
            SETTINGS_EXPECT(result.state == gamesfolder::Result::State::Stopped);
            SETTINGS_EXPECT(fs::exists(data / "SSA" / "SSARecomp.app") && fs::exists(data / "SSA" / "gamedata") &&
                            fs::exists(data / "SSA" / "textures-hd") && fs::exists(data / "SSA" / "game_icon.png"));
            SETTINGS_EXPECT(!fs::exists(games / "SSA") || fs::is_empty(games / "SSA"));

            // One entry can't take its name at the new place (a scanner holding a file), renamed or copied: the entries
            // placed before it and the ones after all go back, every old copy stays.
            for (const bool copied : { false, true })
            {
                gamesfolder::Options held;
                held.forceCopy = copied;
                held.failPlacing = 1;
                result = gamesfolder::Move(plan, held, go);
                SETTINGS_EXPECT(result.state == gamesfolder::Result::State::Failed && !result.error.empty());
                SETTINGS_EXPECT(Read(data / "SSA" / "SSARecomp.app" / "Contents" / "MacOS" / "SSARecomp") ==
                                    std::string(1000, 'r') &&
                                Read(data / "SSA" / "textures-hd" / "a.dds") == std::string(2000, 'h') &&
                                Read(data / "SSA" / "gamedata" / "default.xex") == std::string(3000, 'x') &&
                                fs::exists(data / "SSA" / "game_icon.png"));
                SETTINGS_EXPECT(!fs::exists(games / "SSA") || fs::is_empty(games / "SSA"));
            }

            // Not enough room for the copy: nothing is touched.
            gamesfolder::Options small;
            small.forceCopy = true;
            small.freeBytes = 100;
            result = gamesfolder::Move(plan, small, go);
            SETTINGS_EXPECT(result.state == gamesfolder::Result::State::NoRoom && result.needed >= plan.bytes);
            SETTINGS_EXPECT(fs::exists(data / "SSA" / "SSARecomp.app") && !fs::exists(games / "SSA" / "SSARecomp.app"));
            fs::remove_all(data / "SSA");
        }

        // A game built before the games folder: its textures-hd/ and gamedata/ stay in the data folder, where it reads them.
        {
            LauncherConfig olderConfig;
            ApplyGamesFolder(olderConfig);
            BuildIn(olderConfig, data / "SSA", data / "SSA", "bbbb", false);
            gamesfolder::Plan plan = gamesfolder::MakePlan(olderConfig, {}, games);
            SETTINGS_EXPECT(plan.entries.size() == 2 && plan.bytes == 1000 + 30);
            SETTINGS_EXPECT(gamesfolder::Move(plan, {}, go).state == gamesfolder::Result::State::Done);
            gamesfolder::Record(olderConfig, plan);
            SETTINGS_EXPECT(fs::exists(games / "SSA" / "SSARecomp.app") && fs::exists(data / "SSA" / "textures-hd") &&
                            fs::exists(data / "SSA" / "gamedata") && !fs::exists(games / "SSA" / "gamedata"));
            SETTINGS_EXPECT(olderConfig["ssa"]["iso"] == datadir::Text(data / "SSA" / "gamedata"));
            ApplyGamesFolder(olderConfig);
            SETTINGS_EXPECT(GameFileOf("ssa", "textures-hd") == data / "SSA" / "textures-hd");
            SETTINGS_EXPECT(!BuildKnowsGamesFolder(olderConfig, "bbbb"));
            fs::remove_all(games / "SSA");
            fs::remove_all(data / "SSA");
        }

        ApplyGamesFolder({});
        SetEnv("ARKEYAN_LAUNCHER_DATA", savedData);
        SetEnv("ARKEYAN_DATA", savedRoot);
        SetEnv("ARKEYAN_SAVE_DIR", savedSaves);
        printf(
            "Games folder: the setting, the builder's and the game's ARKEYAN_GAMES_DIR, refusals, a missing folder, "
            "Remove "
            "game in both folders, the move renamed and copied, stopped, a rename that fails, short of room, an older "
            "build\n");
    }
}

int SettingsChecks(const fs::path& scratch)
{
    fs::create_directories(scratch);
    VideoChecks(scratch);
    FrameRateMigration(scratch);
    GiantsCap();
    KeyChecks(scratch);
    PadChecks();
    ArgumentChecks();
    EnvironmentChecks();
    ShortcutChecks(scratch / "shortcut");
    DataChecks(scratch / "datachecks");
    GamesFolderChecks(scratch / "gamesfolder");
    DiscLanguageChecks(scratch);
    LauncherLanguageChecks(scratch);
    return g_settingsFailures;
}
