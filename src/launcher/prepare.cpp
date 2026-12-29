#include "launcher/prepare.h"
#include "launcher/disc_check.h"
#include "launcher/env.h"
#include "launcher/game_settings.h"
#include "launcher/i18n.h"
#include "launcher/install_checklist.h"
#include "launcher/integrity.h"
#include "launcher/single_instance.h"
#include "launcher/updater.h"
#include "shared/collection/datadir.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fmt/format.h>
#include <functional>
#include <thread>

namespace
{
    void Say(const std::string& line)
    {
        fputs(line.c_str(), stdout);
        fputc('\n', stdout);
        fflush(stdout);
    }

    std::string OneLine(std::string_view text)
    {
        std::string line(text);
        std::replace_if(line.begin(), line.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
        return line;
    }

    // RecompLauncher stops a step that prints nothing for an hour: a line at least this often, even when nothing moves.
    constexpr uint64_t QuietMs = 60 * 1000;

    // Reads the disc's files whole (disc_check.h), as the launcher does before it installs, and keeps the result in the
    // game's section. False when the image is damaged.
    bool CheckDiscFiles(LauncherConfig& config, const GameInfo& game, const std::string& path,
        const std::string& xexSha256, const std::function<void(float)>& progress)
    {
        std::atomic<uint64_t> done{ 0 }, total{ 0 };
        std::atomic<bool> finished{ false };
        disccheck::Digest digest;
        std::thread worker([&] {
            digest = disccheck::ComputeDigest(path, &done, &total);
            finished = true;
        });
        for (uint64_t said = SDL_GetTicks(); !finished; SDL_Delay(200))
            if (SDL_GetTicks() - said >= 5000 && total > 0)
            {
                progress(float(done) / float(total));
                said = SDL_GetTicks();
            }
        worker.join();
        auto& section = config[game.id];
        section["disc_check"] = disccheck::SaveDigest(digest);
        section["disc_check_of"] = disccheck::Stamp(path) + " " + path;
        return !disccheck::Damaged(disccheck::Compare(game, xexSha256, digest).verdict);
    }

    // Builds one game; false when it failed (the reason already printed, last).
    bool Build(LauncherConfig& config, const std::string& configPath, const GameInfo& game, const std::string& disc,
        const std::string& xexSha256, const InstallKit& kit, const std::function<void(float, std::string_view)>& say)
    {
        // A build cut short never looks finished: its record goes before it starts and comes back once it is done.
        const std::string section = "install." + xexSha256;
        config.erase(section);
        SaveLauncherConfig(configPath, config);

        GameInstaller installer;
        if (!installer.Start(kit, disc, GameInstallFolder(xexSha256), false, GameDataFolder(game.id), false,
                config[game.id]["update"]))
        {
            Say(OneLine(installer.Snapshot().error));
            return false;
        }
        std::string lastText;
        float lastFraction = -1;
        uint64_t saidAt = 0;
        while (installer.Running())
        {
            SDL_Delay(250);
            const uint64_t now = SDL_GetTicks();
            const InstallChecklist list = MakeInstallChecklist(installer.Snapshot(), now, game.id);
            const std::string text =
                list.current >= 0 ? list.rows[size_t(list.current)].title
                                  : std::string(SourceText(game, N_("Reading the disc"), N_("Reading the file")));
            if (text != lastText || list.overall - lastFraction >= 0.01f || now - saidAt >= QuietMs)
            {
                say(list.overall, text);
                lastText = text;
                lastFraction = list.overall;
                saidAt = now;
            }
        }
        const InstallProgress progress = installer.Snapshot(10);
        if (progress.state != InstallProgress::State::Done)
        {
            for (const std::string& line : progress.log)
                Say(OneLine(line));
            Say(OneLine(
                InstallFailureHeadline(MakeInstallChecklist(progress, SDL_GetTicks(), game.id), progress, game.id)));
            return false;
        }
        // As the install card does when a build ends (ui/install_page.cpp, PollInstall).
        RecordInstalledGame(config, xexSha256, progress.runtime, kit.version, kit.GameVersion(game.id));
        if (kit.gamesFolder)
            config[section]["games_folder"] = "1";
        if (kit.languages)
            config[section]["languages"] = "1";
        if (std::string error;
            !WriteInstalledGameList(GameInstallFolder(xexSha256), datadir::FromText(progress.runtime), error))
            fprintf(stderr, "launcher: --prepare: %s\n", error.c_str());
        SaveLauncherConfig(configPath, config);
        return true;
    }
}

std::string PrepareProgressLine(float fraction, std::string_view text)
{
    return fmt::format("progress {:.3f} {}", std::clamp(fraction, 0.0f, 1.0f), OneLine(text));
}

bool PrepareAlreadyBuilt(const InstalledGame& built, const InstallKit& kit, std::string_view gameId)
{
    if (built.runtime.empty())
        return false;
    const std::string version = kit.GameVersion(gameId);
    return version.empty() ? built.kitVersion == kit.version : built.gameVersion == version;
}

bool PrepareNeedsCompilerConsent()
{
#if defined(__APPLE__) || defined(__ANDROID__)
    return false; // Xcode's compiler, or the kit's own
#else
    return true;
#endif
}

int RunPrepare(const std::vector<std::pair<std::string, std::string>>& discs, bool downloadCompiler)
{
    if (discs.empty())
    {
        Say("No disc given: --prepare needs --disc-<game>=<disc image> (see --help).");
        return 1;
    }
    for (const auto& [id, disc] : discs)
        if (FindGame(id) == nullptr)
        {
            Say("No game called \"" + id + "\" (see --help).");
            return 1;
        }

    datadir::ApplyPortable();
#if !defined(__ANDROID__)
    single_instance::Lock instance;
    if (!instance.Acquire(datadir::Root()))
    {
        Say(Tr("Arkeyan Launcher is open. Close it, then set up again."));
        return 1;
    }
#endif
    datadir::MigrateOnce();
    const std::string configPath = LauncherConfigPath();
    LauncherConfig config = LoadLauncherConfig(configPath);
    MigrateFrameRates(config);
    ApplyGamesFolder(config);
    // shortcut: the system's language is not looked up here (the window does it), so a first setup speaks English.
    const char* forced = LauncherEnv("ARKEYAN_LAUNCHER_LANGUAGE");
    i18n::SetLanguage(i18n::Resolve(forced != nullptr ? forced : config["launcher"]["language"], {}));
    if (GamesFolderMissing())
    {
        Say(GamesFolderMissingMessage());
        return 1;
    }

    bool anyBuilt = false;
    for (size_t i = 0; i < discs.size(); i++)
    {
        const auto& [id, disc] = discs[i];
        const GameInfo& game = *FindGame(id);
        SetActiveGame(game.id);
        auto say = [&, i](float fraction, std::string_view text) {
            const std::string line = discs.size() > 1 ? fmt::format("{}: {}", game.name, text) : std::string(text);
            Say(PrepareProgressLine((float(i) + fraction) / float(discs.size()), line));
        };

        say(0, SourceText(game, N_("Checking the disc"), N_("Checking the file")));
        const GameSourceCheck check = CheckGameSource(disc, game, {}, config[game.id]["update"]);
        if (check.status != GameSourceStatus::Ok)
        {
            Say("wrong-input " + id + " " + OneLine(check.message));
            return 1;
        }
        std::optional<InstallKit> kit = FindInstallKit(config, game.id);
        if (!kit || !kit->Builds(game.id))
        {
            Say(Tf(
                "The game tools beside Arkeyan Launcher can't build {}. Install Arkeyan Launcher again.", game.name));
            return 1;
        }
        config[game.id]["iso"] = disc;
        StoreDiscLanguages(config, game.id, check.languages);
        if (PrepareAlreadyBuilt(FindInstalledGame(config, check.xexSha256), *kit, game.id))
        {
            SaveLauncherConfig(configPath, config);
            continue;
        }
        if (PrepareNeedsCompilerConsent() && !downloadCompiler)
        {
            SaveLauncherConfig(configPath, config);
            Say(Tr("The build downloads a compiler once. Tick \"Download the compiler\" and set up again."));
            return 1;
        }
        if (game.platform != GamePlatform::N3DS && // its program was compared when it was checked
            !CheckDiscFiles(config, game, disc, check.xexSha256, [&](float fraction) {
                say(0.1f * fraction, SourceText(game, N_("Checking the disc"), N_("Checking the file")));
            }))
        {
            SaveLauncherConfig(configPath, config);
            Say("wrong-input " + id + " " +
                SourceText(game, N_("The disc image is damaged. Copy the disc again."),
                    N_("This file is incomplete. Copy or download it again.")));
            return 1;
        }
        if (!Build(config, configPath, game, disc, check.xexSha256, *kit,
                [&](float fraction, std::string_view text) { say(0.1f + 0.9f * fraction, text); }))
            return 1;
        anyBuilt = true;
    }
    // RecompLauncher's own words for a step that had nothing to do.
    Say(anyBuilt ? PrepareProgressLine(1, Tr("Game installed: press PLAY")) : "progress 1 Already built");
    return 0;
}
