#include "launcher/game_install.h"
#include "launcher/android_app.h"
#include "launcher/env.h"
#include "launcher/i18n.h"
#include "launcher/shader_prepare.h"
#include "launcher/updater.h"
#include "shared/dir_list.h"
#include "shared/collection/datadir.h"
#include "shared/collection/file_list.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdlib>
#include <fmt/format.h>
#include <fstream>
#include <map>
#include <mutex>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__) && !defined(__ANDROID__)
#include <sched.h>
#elif defined(__ANDROID__)
#include <cerrno>
#include <csignal>
#include <cstring>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{
    // Paths are UTF-8 strings everywhere else (SDL, the settings file); std::filesystem would read them in the
    // Windows code page.
    std::filesystem::path Path(const std::string& utf8)
    {
        return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
    }

    std::string Utf8(const std::filesystem::path& path)
    {
        std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    std::string_view Trim(std::string_view text)
    {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
            text.remove_prefix(1);
        while (
            !text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
            text.remove_suffix(1);
        return text;
    }

    std::string Setting(const LauncherConfig& config, const std::string& section, const char* key)
    {
        auto s = config.find(section);
        if (s == config.end())
            return {};
        auto k = s->second.find(key);
        return k == s->second.end() ? std::string() : k->second;
    }

    // Whether the builder's file holds `text` (its usage line names every option it takes): the one thing every kit's builder
    // says about itself, on every system. An unreadable file knows nothing.
    bool BuilderKnows(const std::filesystem::path& file, std::string_view text)
    {
        std::ifstream stream(file, std::ios::binary);
        std::string chunk(1 << 16, '\0'), tail;
        while (stream.read(chunk.data(), std::streamsize(chunk.size())) || stream.gcount() > 0)
        {
            tail.append(chunk.data(), size_t(stream.gcount()));
            if (tail.find(text) != std::string::npos)
                return true;
            if (tail.size() >= text.size())
                tail.erase(0, tail.size() - text.size() + 1); // a match may straddle two reads
        }
        return false;
    }

    struct BuilderFeatures
    {
        bool hdTextures = false, gamesFolder = false, languages = false;
    };

    // `Arkeyan-Builder --capabilities --json` (0.10.0 on): one line, {"protocol":1,"builder":"...","capabilities":[...]}.
    // Anything else (an older builder's usage and exit 2, no process at all) is no answer.
    std::optional<BuilderFeatures> AskBuilder(const std::filesystem::path& builder)
    {
#if defined(__ANDROID__)
        // shortcut: the APK's builder is not started for this; it ships with this launcher, so the search below is right.
        (void)builder;
        return {};
#else
        const std::string program = Utf8(builder);
        const char* arguments[] = { program.c_str(), "--capabilities", "--json", nullptr };
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
#if defined(_WIN32)
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#endif
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (process == nullptr)
            return {};
        size_t size = 0;
        int code = -1;
        char* data = static_cast<char*>(SDL_ReadProcess(process, &size, &code));
        const std::string output = data != nullptr ? std::string(data, size) : std::string();
        SDL_free(data);
        SDL_DestroyProcess(process);
        // The builder writes this fixed shape itself (its capabilities.h): no JSON parser needed.
        const size_t list = output.find("\"capabilities\":[");
        if (code != 0 || !output.starts_with("{\"protocol\":1,") || list == std::string::npos)
            return {};
        const std::string_view names = std::string_view(output).substr(list, output.find(']', list) - list);
        auto has = [&](std::string_view name) {
            return names.find(fmt::format("\"{}\"", name)) != std::string_view::npos;
        };
        return BuilderFeatures{ has("hd_textures"), has("games_directory"), has("languages") };
#endif
    }

    // What the builder can do, asked once per builder file: kit scans run on the UI thread, often.
    BuilderFeatures FeaturesOf(const std::filesystem::path& builder)
    {
        static std::mutex mutex;
        static std::map<std::string, BuilderFeatures> known;
        std::error_code error;
        const std::string key =
            fmt::format("{}|{}|{}", Utf8(builder), uint64_t(std::filesystem::file_size(builder, error)),
                int64_t(std::filesystem::last_write_time(builder, error).time_since_epoch().count()));
        {
            std::lock_guard lock(mutex);
            if (auto found = known.find(key); found != known.end())
                return found->second;
        }
        BuilderFeatures features;
        if (std::optional<BuilderFeatures> answer = AskBuilder(builder))
            features = *answer;
        else // a builder before 0.10.0: its usage line names every option it takes
        {
            features.hdTextures = BuilderKnows(builder, "--hd-textures");
            features.languages = BuilderKnows(builder, "--languages");
            // A builder since 0.10.0 names only ARKEYAN_GAMES_DIR, an older one SKY_GAMES_DIR.
            features.gamesFolder = BuilderKnows(builder, "ARKEYAN_GAMES_DIR") || BuilderKnows(builder, "SKY_GAMES_DIR");
        }
        std::lock_guard lock(mutex);
        known[key] = features;
        return features;
    }

    // The kit's builder: Arkeyan-Builder, SkyBuild in a kit up to 0.7.2, or SSABuild in a kit made for 0.4.x launchers.
#if defined(_WIN32)
    constexpr const char* BuilderNames[] = { "Arkeyan-Builder.exe", "SkyBuild.exe", "SSABuild.exe" };
#else
    constexpr const char* BuilderNames[] = { "Arkeyan-Builder", "SkyBuild", "SSABuild" };
#endif

    std::optional<InstallKit> KitIn(const std::filesystem::path& folder)
    {
        std::error_code error;
        std::filesystem::path builder;
        for (const char* name : BuilderNames)
            if (std::filesystem::is_regular_file(folder / name, error))
            {
                builder = folder / name;
                break;
            }
        // A kit with its file list whose builder an antivirus took is still this kit: the file check names the file and
        // its Repair puts it back (integrity.h); an install is blocked until then.
        if (builder.empty() && std::filesystem::is_regular_file(folder / filelist::ListName, error))
            builder = folder / BuilderNames[0];
#if defined(__ANDROID__)
        // The kit is data only: Arkeyan-Builder ships in the APK, where code may run (docs/android.md).
        if (std::filesystem::is_regular_file(folder / "kit.txt", error))
            builder = Path(androidapp::NativeLibraryFolder()) / "libarkeyan-builder.so";
#endif
        if (builder.empty())
            return {};
        InstallKit kit{ folder, builder, {}, {} };
        // kit.txt: "key=value" lines; "build" changes with every kit made, "version" with releases.
        std::ifstream file(folder / "kit.txt");
        std::string version;
        for (std::string line; std::getline(file, line);)
        {
            std::string_view text = Trim(line);
            if (text.starts_with("build="))
                kit.version = Trim(text.substr(6));
            else if (text.starts_with("version="))
                version = Trim(text.substr(8));
            else if (text.starts_with("game_version."))
            {
                size_t equals = text.find('=');
                if (std::string id(Trim(text.substr(13, equals - 13))), value(Trim(text.substr(equals + 1)));
                    !id.empty() && !value.empty())
                    kit.gameVersions[id] = value;
            }
            else if (text.starts_with("games="))
            {
                std::string_view list = text.substr(6);
                for (size_t comma = 0; !list.empty();
                    list.remove_prefix(comma == std::string_view::npos ? list.size() : comma + 1))
                {
                    comma = list.find(',');
                    if (std::string_view game = Trim(list.substr(0, comma)); !game.empty())
                        kit.games.emplace_back(game);
                }
            }
        }
        const BuilderFeatures features = FeaturesOf(builder);
        kit.hdTextures = features.hdTextures;
        kit.languages = features.languages;
        kit.gamesFolder = features.gamesFolder;
        if (kit.games.empty())
            kit.games.push_back("ssa"); // before 0.5.0 a kit builds Spyro's Adventure only and says nothing
        kit.release = version;
        if (kit.version.empty())
            kit.version = version;
        if (kit.version.empty())
        {
            // No version file: Arkeyan-Builder's size and date, which change with every kit.
            auto size = std::filesystem::file_size(builder, error);
            auto time = std::filesystem::last_write_time(builder, error).time_since_epoch().count();
            kit.version = fmt::format("{}-{}", uint64_t(size), int64_t(time));
        }
        return kit;
    }

    std::string InstallSection(const std::string& xexSha256) { return "install." + xexSha256; }
}

std::filesystem::path LauncherDataFolder()
{
    if (const char* folder = LauncherEnv("ARKEYAN_LAUNCHER_DATA"); folder != nullptr && *folder != 0)
        return Path(folder);
    return datadir::Root();
}

std::filesystem::path DownloadedKitsFolder() { return LauncherDataFolder() / "kit"; }

std::optional<InstallKit> InstallKitIn(const std::filesystem::path& folder) { return KitIn(folder); }

bool InstallKit::Builds(std::string_view gameId) const
{
    return std::find(games.begin(), games.end(), gameId) != games.end();
}

std::string InstallKit::GameVersion(std::string_view gameId) const
{
    auto found = gameVersions.find(std::string(gameId));
    return found == gameVersions.end() ? std::string() : found->second;
}

bool KitOlderThanLauncher(const InstallKit& kit, std::string_view launcherVersion)
{
    return !kit.chosen && IsNewer(launcherVersion, kit.tag.empty() ? kit.release : kit.tag);
}

std::optional<InstallKit> FindInstallKit(
    const LauncherConfig& config, std::string_view gameId, std::string_view releaseTag)
{
    auto chosen = [](std::optional<InstallKit> kit) {
        if (kit)
            kit->chosen = true;
        return kit;
    };
    if (const char* path = LauncherEnv("ARKEYAN_LAUNCHER_KIT"); path != nullptr && *path != 0)
        return chosen(KitIn(Path(path)));
    if (std::string path = Setting(config, "launcher", "kit"); !path.empty())
        return chosen(KitIn(Path(path)));

    // Prefer the requested channel release when at hand, otherwise the newest downloaded kit.
    std::optional<InstallKit> best;
    SemVer bestTag;
    std::error_code error;
    for (const auto& entry : ListDirectory(DownloadedKitsFolder(), error))
    {
        std::string name = Utf8(entry.path().filename());
        auto kit = entry.is_directory(error) && !name.starts_with(".") && !IsKitWorkFolder(name) ? KitIn(entry.path())
                                                                                                 : std::nullopt;
        SemVer tag = ParseSemVer(name);
        if (kit && (!best || name == releaseTag || (best->tag != releaseTag && CompareSemVer(tag, bestTag) > 0)))
        {
            best = kit;
            best->tag = name;
            bestTag = tag;
        }
    }

    // A kit next to the launcher is used unless a downloaded one comes from a newer release (a stale kit left there).
    auto nextToLauncher = [&]() -> std::optional<InstallKit> {
        const char* base = LauncherEnv("ARKEYAN_LAUNCHER_BASE_PATH"); // tests: the folder the launcher "is in"
        if (base == nullptr || *base == 0)
            base = SDL_GetBasePath();
        if (base == nullptr)
            return {};
        std::vector<std::filesystem::path> folders{ Path(base) };
        // An AppImage's base path is its temporary mount: the kit sits beside the AppImage file itself.
        if (const char* image = SDL_getenv("APPIMAGE"); image != nullptr && *image != 0)
            folders.push_back(Path(image).parent_path());
        // An AppImage RecompLauncher unpacked runs from <install>/usr/bin, with APPDIR the install folder holding the kit.
        if (const char* appdir = SDL_getenv("APPDIR"); appdir != nullptr && *appdir != 0)
            folders.push_back(Path(appdir));
        // A macOS app's base path is ArkeyanLauncher.app/Contents/Resources: the kit sits next to the app.
        std::filesystem::path bundle = folders[0].parent_path();
        if (bundle.filename().empty())
            bundle = bundle.parent_path();
        if (bundle.filename() == "Resources" && bundle.parent_path().filename() == "Contents")
            folders.push_back(bundle.parent_path().parent_path().parent_path());

        for (const std::filesystem::path& folder : folders)
        {
            for (const char* name : { "skylanders-kit", "ssa-kit", "kit" })
                if (auto kit = KitIn(folder / name))
                    return kit;
            std::error_code error;
            for (const auto& entry : ListDirectory(folder, error))
                if (entry.is_directory(error) && (Utf8(entry.path().filename()).starts_with("skylanders-kit") ||
                                                     Utf8(entry.path().filename()).starts_with("ssa-kit")))
                    if (auto kit = KitIn(entry.path()))
                        return kit;
        }
        return {};
    };
    std::optional<InstallKit> beside = nextToLauncher();
    // RecompLauncher installs the kit with each release: it is never downloaded or replaced here.
    if (beside && ManagedByRecompLauncher())
        return chosen(beside);
    if (!beside || !best)
        return beside ? beside : best;
    bool downloadedWins = best->tag == releaseTag || IsNewer(best->tag, beside->release) || beside->release.empty() ||
                          (!gameId.empty() && !beside->Builds(gameId) && best->Builds(gameId));
    return downloadedWins ? best : beside;
}

namespace
{
    std::filesystem::path BundleExecutable(const std::filesystem::path& path)
    {
        return path.extension() == ".app" ? path / "Contents" / "MacOS" / path.stem() : path;
    }

    // Keep a valid recorded or chosen path; if renamed, try only this same game's other identity beside it.
    std::string ResolveRuntime(const std::filesystem::path& path)
    {
        std::error_code error;
        auto executable = BundleExecutable(path);
        if (std::filesystem::is_regular_file(executable, error))
            return Utf8(executable);
        auto file = path;
        bool inBundle =
            path.parent_path().filename() == "MacOS" && path.parent_path().parent_path().filename() == "Contents";
        if (inBundle)
            file = path.parent_path().parent_path().parent_path();
        auto extension = file.extension();
        if (extension != ".exe" && extension != ".app" && !extension.empty())
            return {};
        std::string stem = Utf8(file.stem());
        for (const auto& game : g_games)
        {
            if (game.legacyRuntime == nullptr)
                continue;
            for (const char* name : { game.runtime, game.legacyRuntime })
            {
                if (stem != name)
                    continue;
                const char* other = stem == game.runtime ? game.legacyRuntime : game.runtime;
                auto candidate = BundleExecutable(file.parent_path() / (std::string(other) + Utf8(extension)));
                if (std::filesystem::is_regular_file(candidate, error))
                    return Utf8(candidate);
            }
        }
        return {};
    }
}

std::string FindRuntimeInFolder(const GameInfo& game, const std::filesystem::path& directory)
{
    for (const char* name : { game.runtime, game.legacyRuntime })
    {
        if (name == nullptr)
            continue;
        // All layouts are checked so portable installs and bundle paths work on every host.
        for (const std::string& suffix : { std::string(".exe"), std::string(), std::string(".app") })
        {
            auto executable = BundleExecutable(directory / (std::string(name) + suffix));
            std::error_code error;
            if (std::filesystem::is_regular_file(executable, error))
                return Utf8(executable);
        }
    }
    return {};
}

std::string FindRuntime(const GameInfo& game, const LauncherConfig& config, bool overrideOnly)
{
    if (const char* path = LauncherEnv("ARKEYAN_LAUNCHER_RUNTIME"))
        if (auto found = ResolveRuntime(Path(path)); !found.empty())
            return found;
    if (!overrideOnly)
    {
        if (std::string runtime = Setting(config, "launcher", "runtime"); !runtime.empty())
            if (auto found = ResolveRuntime(Path(runtime)); !found.empty())
                return found;
        if (const char* base = SDL_GetBasePath())
            return FindRuntimeInFolder(game, Path(base));
    }
    return {};
}

namespace
{
    std::string g_activeGame = "ssa";
}

void SetActiveGame(std::string_view id) { g_activeGame = id; }
std::string_view ActiveGame() { return g_activeGame; }

std::filesystem::path ChosenGamesFolder(const LauncherConfig& config)
{
    // A portable launcher keeps everything beside it; under RecompLauncher, everything stays in its {data}.
    if (!datadir::PortableRoot(datadir::ProgramFolder()).empty() || ManagedByRecompLauncher())
        return {};
    return Path(Setting(config, "launcher", "games"));
}

void ApplyGamesFolder(const LauncherConfig& config)
{
    const std::string folder = Utf8(ChosenGamesFolder(config));
    // Both environments: the launcher reads SDL's, the shared folder code (datadir::GameFiles) the C library's.
    if (folder.empty())
        UnsetGameVariable("ARKEYAN_GAMES_DIR");
    else
    {
        SetGameVariable("ARKEYAN_GAMES_DIR", folder.c_str());
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_GAMES_DIR", folder.c_str(), true);
    }
    for (const std::string& name : arkeyanenv::AllNames("ARKEYAN_GAMES_DIR"))
    {
        if (name.empty())
            continue;
#if defined(_WIN32)
        _putenv_s(name.c_str(), folder.c_str()); // an empty value removes it
#else
        if (folder.empty())
            unsetenv(name.c_str());
        else
            setenv(name.c_str(), folder.c_str(), 1);
#endif
    }
}

std::filesystem::path GamesFolder()
{
    if (const char* folder = LauncherEnv("ARKEYAN_GAMES_DIR"); folder != nullptr && *folder != 0)
        return Path(folder);
    return {};
}

bool GamesFolderMissing()
{
    const std::filesystem::path folder = GamesFolder();
    std::error_code error;
    return !folder.empty() && !std::filesystem::is_directory(folder, error);
}

const char* GamesFolderMissingMessage()
{
    return Tr("The games folder isn't there. Plug in the drive, or choose another folder.");
}

std::filesystem::path GameDataFolder(std::string_view gameId)
{
    return LauncherDataFolder() / datadir::GameFolderName(gameId);
}

std::filesystem::path GameFilesFolder(std::string_view gameId)
{
    const std::filesystem::path games = GamesFolder();
    return games.empty() ? GameDataFolder(gameId) : games / datadir::GameFolderName(gameId);
}

std::filesystem::path GameFileOf(std::string_view gameId, std::string_view name)
{
    const std::filesystem::path files = GameFilesFolder(gameId) / Path(std::string(name)),
                                data = GameDataFolder(gameId) / Path(std::string(name));
    std::error_code error;
    if (!std::filesystem::exists(files, error) && std::filesystem::exists(data, error))
        return data;
    return files;
}

bool BuildKnowsGamesFolder(const LauncherConfig& config, const std::string& xexSha256)
{
    return !xexSha256.empty() && Setting(config, InstallSection(xexSha256), "games_folder") == "1";
}

std::filesystem::path GameInstallFolder(const std::string&)
{
    // One folder per game, whatever the disc's release: the built game is in it (docs/install.md).
    return GameFilesFolder(g_activeGame);
}

InstalledGame FindInstalledGame(const LauncherConfig& config, const std::string& xexSha256)
{
    if (xexSha256.empty())
        return {};
    InstalledGame game{ Setting(config, InstallSection(xexSha256), "runtime"),
        Setting(config, InstallSection(xexSha256), "kit"), Setting(config, InstallSection(xexSha256), "version") };
    if (!game.runtime.empty())
        game.runtime = ResolveRuntime(Path(game.runtime));
    return game;
}

void RecordInstalledGame(LauncherConfig& config, const std::string& xexSha256, const std::string& runtime,
    const std::string& kitVersion, const std::string& gameVersion)
{
    std::erase_if(config, [&](const auto& entry) {
        const auto built = entry.second.find("runtime");
        return entry.first.starts_with("install.") && entry.first != InstallSection(xexSha256) &&
               built != entry.second.end() && built->second == runtime;
    });
    auto& section = config[InstallSection(xexSha256)];
    section["runtime"] = runtime;
    section["kit"] = kitVersion;
    if (gameVersion.empty())
        section.erase("version");
    else
        section["version"] = gameVersion;
    if (const std::string system = SystemBuild(); !system.empty())
        section["macos"] = system; // the install prepared its shaders under this one
}

void InstallProgress::Apply(std::string_view line, uint64_t now)
{
    line = Trim(line);
    if (line.empty())
        return;
    auto event = [&](std::string_view name, std::string_view& rest) {
        if (!line.starts_with(name) || (line.size() > name.size() && line[name.size()] != ' '))
            return false;
        rest = Trim(line.substr(name.size()));
        return true;
    };
    std::string_view rest;
    if (event("@step", rest))
    {
        if (!steps.empty() && steps.back().endedAt == 0)
            steps.back().endedAt = now;
        size_t space = rest.find(' ');
        std::string id(rest.substr(0, space));
        std::string title(space == std::string_view::npos ? rest : Trim(rest.substr(space + 1)));
        steps.push_back({ id, title, now, 0 });
        done = total = 0;
        action.clear();
        log.emplace_back(fmt::format("== {}", title));
    }
    else if (event("@progress", rest))
    {
        unsigned long long d = 0, t = 0;
        if (sscanf(std::string(rest).c_str(), "%llu %llu", &d, &t) == 2)
        {
            done = d;
            total = t;
        }
    }
    else if (event("@log", rest))
    {
        log.emplace_back(rest);
        action = rest;
    }
    else if (event("@error", rest))
    {
        error = rest;
        log.emplace_back(fmt::format("error: {}", rest));
    }
    else if (event("@warn", rest))
    {
        constexpr std::string_view movies = "movies-incomplete";
        if (rest.starts_with(movies) && (rest.size() == movies.size() || rest[movies.size()] == ' '))
            moviesIncomplete = true;
        log.emplace_back(line);
    }
    else if (event("@apk-install", rest))
    {
        const size_t space = rest.find(' ');
        int session;
        if (space != std::string_view::npos)
        {
            const auto [end, error] = std::from_chars(rest.data(), rest.data() + space, session);
            if (error == std::errc{} && end == rest.data() + space && session >= 0)
            {
                apkSession = session;
                pendingApk = Trim(rest.substr(space + 1));
            }
        }
        log.emplace_back(line);
    }
    else if ((event("@apk-installed", rest) && apkSession >= 0 && rest == pendingApk) ||
             (event("@done", rest) && !rest.ends_with(".apk")))
    {
        runtime = rest;
        pendingApk.clear();
        apkSession = -1;
        if (!steps.empty() && steps.back().endedAt == 0)
            steps.back().endedAt = now;
    }
    else
        log.emplace_back(line);
    logLines = log.size();
}

InstallProgress ReadInstallLog(const std::filesystem::path& gameFolder)
{
    InstallProgress progress;
    std::ifstream file(gameFolder / "install.log", std::ios::binary);
    if (!file)
        return progress;
    for (std::string line; std::getline(file, line);)
        progress.Apply(line, 0);
    progress.state = !progress.runtime.empty() ? InstallProgress::State::Done
                     : !progress.error.empty() ? InstallProgress::State::Failed
                                               : InstallProgress::State::Interrupted;
    return progress;
}

void CleanAfterInstall(const std::filesystem::path& gameFolder, const std::filesystem::path& logFolder)
{
    namespace fs = std::filesystem;
    std::error_code error;
    // arkeyan-work, or ssabuild-work from a kit up to 0.7.2 (Arkeyan-Builder keeps using an existing one).
    for (const char* name : { "arkeyan-work", "ssabuild-work" })
    {
        fs::path work = gameFolder / name;
        if (!fs::is_directory(work, error))
            continue;
        fs::path kept = (logFolder.empty() ? gameFolder : logFolder) / "install-logs";
        if (fs::exists(work / "logs", error) && fs::is_directory(work / "logs", error))
        {
            fs::remove_all(kept, error);
            fs::rename(work / "logs", kept, error);
        }
        if (!error)
            fs::remove_all(work, error); // an update then builds everything again
    }

    // A compiler archive whose extracted copy is ready (Arkeyan-Builder deletes it itself; this is for older installs).
    fs::path toolchains = LauncherDataFolder() / "toolchains";
    for (const auto& entry : ListDirectory(toolchains, error))
        if (entry.path().extension() == ".zip" &&
            fs::exists(entry.path().parent_path() / entry.path().stem() / "ssabuild-ready.txt", error))
            fs::remove(entry.path(), error);
}

void RemoveOlderKits(const std::filesystem::path& kitFolder)
{
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path root = DownloadedKitsFolder();
    if (kitFolder.empty() || !fs::equivalent(kitFolder.parent_path(), root, error))
        return;
    SemVer built = ParseSemVer(Utf8(kitFolder.filename()));
    for (const auto& entry : ListDirectory(root, error))
    {
        SemVer tag = ParseSemVer(Utf8(entry.path().filename()));
        if (built.valid && tag.valid && entry.is_directory(error) && !IsKitWorkFolder(Utf8(entry.path().filename())) &&
            CompareSemVer(tag, built) < 0)
            fs::remove_all(entry.path(), error);
    }
}

void MarkGameLayout(const std::filesystem::path& gameFolder)
{
    std::ofstream(gameFolder / "layout.txt", std::ios::binary | std::ios::trunc) << "data=skylanders\n";
}

bool IsOlderLayoutBuild(const std::filesystem::path& runtime, const std::filesystem::path& gameFolder,
    const std::filesystem::path& dataFolder)
{
    std::error_code error;
    std::filesystem::path relative = runtime.lexically_normal().lexically_relative(gameFolder.lexically_normal());
    if (relative.empty() || *relative.begin() == "..")
        return false; // not a game the launcher built: a runtime set up by the player
    return !std::filesystem::exists((dataFolder.empty() ? gameFolder : dataFolder) / "layout.txt", error);
}

GameInstaller::~GameInstaller()
{
    Cancel();
    Join();
}

MachinePower PowerOf(unsigned threads, int memoryGb)
{
    // A compiler per thread, each about 1 GB: 16 GB of memory reads as 14 or 15 here.
    const bool large = threads >= 12 && memoryGb >= 14;
    return { large ? 2 : 1, large };
}

MachinePower ThisMachine()
{
    static const MachinePower machine = PowerOf(std::thread::hardware_concurrency(), SDL_GetSystemRAM() / 1024);
    return machine;
}

int BuildsAtOnce(const std::string& setting, const MachinePower& machine)
{
    if (setting == "all")
        return NoBuildLimit;
    const int chosen = std::atoi(setting.c_str());
    return chosen > 0 ? chosen : machine.builds;
}

bool PlayBesideBuilds(const std::string& setting, const MachinePower& machine)
{
    return setting == "1" || (setting != "0" && machine.play);
}

bool GameInstaller::Start(const std::optional<InstallKit>& kit, const std::string& iso,
    const std::filesystem::path& out, bool hdTextures, const std::filesystem::path& logFolder, int others,
    const std::string& update, const std::string& languages)
{
    return Launch(kit, iso, out, hdTextures ? "auto" : nullptr, false, logFolder, false, others, update, languages);
}

bool GameInstaller::StartHdTextures(const std::optional<InstallKit>& kit, const std::string& iso,
    const std::filesystem::path& logFolder, bool on, bool olderBuild, int others, const std::string& update)
{
    return Launch(kit, iso, logFolder, on ? "auto" : "off", true, logFolder, olderBuild, others, update, {});
}

bool GameInstaller::StartLanguages(const std::optional<InstallKit>& kit, const std::string& iso,
    const std::filesystem::path& logFolder, const std::string& disc, int others, const std::string& update)
{
    return Launch(kit, iso, logFolder, nullptr, true, logFolder, false, others, update, disc.empty() ? "off" : disc);
}

// `hdTextures`: the --hd-textures mode to pass, else none. `languages`: the --languages disc (or "off"), else none.
// `stepOnly`: that step alone, `out` being the game's data folder.
// `olderBuild`: the step alone for a game built before the games folder, whose pack stays in the data folder.
bool GameInstaller::Launch(const std::optional<InstallKit>& kit, const std::string& iso,
    const std::filesystem::path& out, const char* hdTextures, bool stepOnly, const std::filesystem::path& logFolder,
    bool olderBuild, int others, const std::string& update, const std::string& languages)
{
    if (m_running)
        return false;
    Join(); // the one that ended
    m_cancelled = false;
    m_stepOnly = stepOnly;
    {
        std::lock_guard lock(m_mutex);
        m_progress = {};
        m_progress.state = InstallProgress::State::Running;
        m_progress.hdTextures = hdTextures != nullptr && !stepOnly;
        m_progress.languages = !languages.empty() && !stepOnly;
        // Arkeyan-Builder's own default: a compiler per GB of memory past the first 2, at most one per thread.
        m_progress.threads = std::max(1u, std::thread::hardware_concurrency());
        const int memoryGb = SDL_GetSystemRAM() / 1024;
        m_progress.jobs = std::clamp(unsigned(std::max(memoryGb - 2, 1)), 1u, m_progress.threads);
        std::error_code error;
        m_progress.rebuild = std::filesystem::exists(out / "arkeyan-work", error) ||
                             std::filesystem::exists(out / "ssabuild-work", error);
    }
    auto fail = [&](std::string message) {
        std::lock_guard lock(m_mutex);
        m_progress.state = InstallProgress::State::Failed;
        m_progress.error = std::move(message);
        m_progress.startFailed = true;
        m_progress.log.push_back(m_progress.error);
        m_progress.logLines = m_progress.log.size();
        return false;
    };

    if (!kit)
        return fail(
            Tr("Game kit not found. Put the skylanders-kit folder next to Arkeyan Launcher, then press Retry."));
    if (hdTextures != nullptr && !kit->hdTextures)
        return fail(Tr("These game tools can't make the HD textures. Update them first."));
    if (!languages.empty() && !kit->languages)
        return fail(Tr("These game tools can't add languages. Update them first."));
    // An unplugged drive: its folder would be made again on the system's disk, and the game built there unseen.
    if (GamesFolderMissing() && !olderBuild)
        return fail(GamesFolderMissingMessage());
    const std::filesystem::path logs = logFolder.empty() ? out : logFolder;
    std::error_code error;
    std::filesystem::create_directories(out, error);
    if (!error)
        std::filesystem::create_directories(logs, error);
    if (error)
        return fail(Tf("Couldn't create the game folder: {}", error.message()));
    m_logFile = logs / (!stepOnly ? "install.log" : hdTextures != nullptr ? "hd-textures.log" : "languages.log");
    m_out = out;
    m_logFolder = logs;
    m_kitFolder = kit->folder;
    if (!stepOnly)
        std::filesystem::rename(m_logFile, logs / "install.prev.log", error); // one previous log
    std::ofstream(m_logFile, std::ios::trunc);

    std::string program = Utf8(kit->builder), outText = Utf8(out), kitText = Utf8(kit->folder);
    std::vector<const char*> arguments{ program.c_str(), "--iso", iso.c_str() };
    if (!update.empty())
        arguments.insert(arguments.end(), { "--update", update.c_str() });
    if (!stepOnly) // alone, the step finds the game's folder as the games do
        arguments.insert(arguments.end(), { "--out", outText.c_str() });
    arguments.insert(arguments.end(), { "--kit", kitText.c_str() });
    if (hdTextures != nullptr)
        arguments.insert(arguments.end(), { "--hd-textures", hdTextures });
    if (!languages.empty())
        arguments.insert(arguments.end(), { "--languages", languages.c_str() });
    const char* jobs = LauncherEnv("ARKEYAN_LAUNCHER_BUILD_JOBS"); // else Arkeyan-Builder picks
    std::string sharedJobs;
    if ((jobs == nullptr || *jobs == 0) && others > 0)
    {
        std::lock_guard lock(m_mutex);
        m_progress.jobs = SharedBuildJobs(m_progress.jobs, others);
        sharedJobs = std::to_string(m_progress.jobs);
        jobs = sharedJobs.c_str();
    }
    if (jobs != nullptr && *jobs != 0)
        arguments.insert(arguments.end(), { "--jobs", jobs });
#if defined(_WIN32)
    // The compiler is downloaded into the data folder (an older SSABuild would use %LOCALAPPDATA%).
    std::string toolchainText = Utf8(LauncherDataFolder() / "toolchains");
    if (!stepOnly)
        arguments.insert(arguments.end(), { "--toolchain", toolchainText.c_str() });
#endif
#if defined(__ANDROID__)
    const std::string apkKey = androidapp::ApkKeyFile();
    if (!stepOnly)
        arguments.insert(arguments.end(), { "--apk-key", apkKey.c_str() });
#endif
    arguments.push_back(nullptr);
    // A builder of an older kit reads the SSA_ names, a newer one the SKY_ names. The games folder is passed as it is now;
    // for a game built before it, the HD step alone keeps the pack in the data folder, where that game reads it.
    std::vector<std::pair<std::string, std::string>> variables;
    if (olderBuild)
        variables.emplace_back("ARKEYAN_GAMES_DIR", "");
    else if (const std::filesystem::path games = GamesFolder(); !games.empty())
        variables.emplace_back("ARKEYAN_GAMES_DIR", Utf8(games));
    SDL_Environment* environment = CreateGameEnvironment(variables);
#if defined(__ANDROID__)
    char** environmentText = environment != nullptr ? SDL_GetEnvironmentVariables(environment) : nullptr;
    m_pid = androidapp::Spawn(arguments.data(), environmentText, &m_output);
    const int spawnError = errno;
    SDL_free(environmentText);
    if (environment != nullptr)
        SDL_DestroyEnvironment(environment);
    if (m_pid == 0)
        return fail(Tf("Couldn't start the game: {}", std::strerror(spawnError)));
#else
    SDL_PropertiesID properties = SDL_CreateProperties();
    if (environment != nullptr)
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments.data());
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
#if defined(_WIN32)
    // SDL's background processes are the ones it starts with CREATE_NO_WINDOW. They report no exit code, so success
    // is the @done line.
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#endif
    m_process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (environment != nullptr)
        SDL_DestroyEnvironment(environment);
    if (m_process == nullptr)
        return fail(Tf("Couldn't start the game: {}", SDL_GetError()));

#if defined(_WIN32)
    // A job holds Arkeyan-Builder and the compilers it starts, so cancelling (or closing the launcher) stops them all.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        DWORD pid = DWORD(SDL_GetNumberProperty(SDL_GetProcessProperties(m_process), SDL_PROP_PROCESS_PID_NUMBER, 0));
        HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid);
        if (process == nullptr || !AssignProcessToJobObject(job, process))
        {
            CloseHandle(job);
            job = nullptr;
        }
        if (process != nullptr)
            CloseHandle(process);
    }
    m_job = job;
#endif
    m_pid = uint32_t(SDL_GetNumberProperty(SDL_GetProcessProperties(m_process), SDL_PROP_PROCESS_PID_NUMBER, 0));
#endif
    m_roomMade = false;
    m_running = true;
    m_thread = std::thread([this] { Read(); });
    return true;
}

void GameInstaller::Read()
{
    std::ofstream logFile(m_logFile, std::ios::app | std::ios::binary);
    std::string pending;
    char buffer[4096];
    uint64_t exitedAt = 0;
    int exitCode = 0;
    bool exited = false;
#if defined(__ANDROID__)
    // What a build costs on a handheld (the time, the biggest compiler, the memory left), for the log.
    const uint64_t startedAt = SDL_GetTicks();
    uint64_t lowestAvailableKb = androidapp::AvailableMemoryKb(), sampledAt = startedAt;
    // @run-game <run.txt>: the game's APK is made; the launcher installs it and starts it once (the movie pass), then
    // Arkeyan-Builder links again and emits @done <apk>, which the launcher installs too (docs/android.md, "The game").
    uint64_t builtAt = 0;
    std::string androidError;
    auto note = [&](const std::string& text) { // a line of the install card
        logFile << "@log " << text << std::endl;
        std::lock_guard lock(m_mutex);
        m_progress.Apply("@log " + text, SDL_GetTicks());
    };
    auto fail = [&](const std::string& error) {
        androidError = error;
        logFile << "@error " << error << std::endl;
        {
            std::lock_guard lock(m_mutex);
            m_progress.error = error;
        }
        KillBuilder(false);
    };
    // Waits for the player's answer to Android's prompt; the error to show, empty when installed or cancelled.
    auto install = [&](const std::string& apk, bool finished) {
        const int session = androidapp::CreateInstallSession();
        std::string message;
        if (finished && session >= 0)
        {
            const std::string requested = fmt::format("@apk-install {} {}", session, apk);
            logFile << requested << std::endl;
            if (!logFile)
            {
                androidapp::AbandonInstall(session);
                return Tf("Android couldn't install the game: {}", Utf8(m_logFile));
            }
            std::lock_guard lock(m_mutex);
            m_progress.Apply(requested, SDL_GetTicks());
        }
        const bool started = session >= 0 && androidapp::BeginInstall(session, apk);
        auto state = started ? androidapp::Install::Waiting : androidapp::InstallStatus(session, message);
        if (!started)
            state = androidapp::Install::Failed;
        while (state == androidapp::Install::Waiting && !m_cancelled)
        {
            SDL_Delay(200);
            state = androidapp::InstallStatus(session, message);
        }
        if (!m_cancelled && finished && state == androidapp::Install::Installed)
        {
            const std::string confirmed = "@apk-installed " + apk;
            logFile << confirmed << std::endl;
            std::lock_guard lock(m_mutex);
            m_progress.Apply(confirmed, SDL_GetTicks());
        }
        if (session >= 0 && !m_cancelled && state != androidapp::Install::Waiting && logFile)
        {
            if (state == androidapp::Install::Interrupted)
                androidapp::AbandonInstall(session);
            androidapp::ForgetInstall(session);
        }
        return state == androidapp::Install::Refused || state == androidapp::Install::Interrupted
                   ? std::string(Tr("Android didn't install the game. Install it again and allow the install to play."))
               : state == androidapp::Install::Failed ? Tf("Android couldn't install the game: {}", message)
                                                      : std::string();
    };
#endif
    auto apply = [&](std::string_view line) {
        logFile << line << std::endl; // kept if the launcher dies
#if defined(__ANDROID__)
        line = Trim(line);
        if (androidError.empty() && builtAt == 0 && line.starts_with("@run-game "))
        {
            builtAt = SDL_GetTicks();
            std::ifstream file(Path(std::string(Trim(line.substr(10)))), std::ios::binary);
            const androidapp::GameStart start = androidapp::ParseGameStart(
                std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>()));
            // A phone game runs once to compile its C# (Cloud Patrol), a console game to prepare its movies.
            const GameInfo* game = FindGame(std::string_view(start.package).substr(start.package.rfind('.') + 1));
            note(game != nullptr && game->platform == GamePlatform::Android
                     ? Tr("Android asks you to install the game: tap Install. Then leave it open: it compiles its code "
                          "for a few minutes and closes by itself.")
                     : Tr("Android asks you to install the game: tap Install. Then leave it open: it prepares its "
                          "movies for up to 2 minutes and closes by itself."));
            std::string error =
                start.package.empty() ? Tf("Couldn't start the game: {}", "run.txt") : install(start.apk, false);
            // Arkeyan-Builder waits 15 minutes for the game: past that, while the prompt was up, nobody would end it.
            if (!exited && WaitBuilder(false, &exitCode))
            {
                exited = true;
                exitedAt = SDL_GetTicks();
            }
            if (error.empty() && !m_cancelled && !exited && !androidapp::StartGame(start))
                error = Tf("Couldn't start the game: {}", start.package);
            if (!error.empty())
                fail(error);
        }
        else if (androidError.empty() && !m_stepOnly && line.starts_with("@done ") && line.ends_with(".apk"))
        {
            if (!m_cancelled)
            {
                note(Tr("Android asks you to install the finished game: tap Install."));
                if (std::string error = install(std::string(Trim(line.substr(6))), true); !error.empty())
                    fail(error);
            }
            return;
        }
#endif
        std::lock_guard lock(m_mutex);
        m_progress.Apply(line, SDL_GetTicks());
    };
    for (;;)
    {
        if (!exited && WaitBuilder(false, &exitCode))
        {
            exited = true;
            exitedAt = SDL_GetTicks();
        }
        if (exited && SDL_GetTicks() - exitedAt > 1000)
            break;
        if (m_cancelled && !exited && SDL_GetTicks() - m_cancelledAt > 3000)
            KillBuilder(true);
#if defined(__ANDROID__)
        if (SDL_GetTicks() - sampledAt >= 1000)
        {
            sampledAt = SDL_GetTicks();
            if (const uint64_t available = androidapp::AvailableMemoryKb(); available != 0)
                lowestAvailableKb = std::min(lowestAvailableKb, available);
        }
#endif
        bool ended = false;
        size_t read = ReadBuilder(buffer, sizeof(buffer), &ended);
        if (read > 0)
        {
            pending.append(buffer, read);
            for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1))
                apply(std::string_view(pending).substr(0, end));
            continue;
        }
        if (exited && ended)
            break;
        // The pipe is non-blocking. Once Arkeyan-Builder has exited, a process it left behind may still hold the pipe open.
        SDL_Delay(20);
    }
    if (!pending.empty())
        apply(pending);
    if (!exited)
        WaitBuilder(true, &exitCode);
#if defined(__ANDROID__)
    // ru_maxrss of the reaped children: the largest of Arkeyan-Builder and every compiler it waited for, in KB.
    rusage usage{};
    getrusage(RUSAGE_CHILDREN, &usage);
    std::vector<std::string> cost{ fmt::format(
        "[android] build: {} s, largest process {} MB, lowest available memory {} MB of {} MB, {}",
        ((builtAt != 0 ? builtAt : SDL_GetTicks()) - startedAt) / 1000, usage.ru_maxrss / 1024,
        lowestAvailableKb / 1024, SDL_GetSystemRAM(),
        builtAt != 0 ? std::string("game APK made") : fmt::format("exit code {}", exitCode)) };
    if (builtAt != 0) // the installs, the movie pass and the last link
        cost.push_back(fmt::format(
            "[android] install and movie pass: {} s, exit code {}", (SDL_GetTicks() - builtAt) / 1000, exitCode));
    for (const std::string& line : cost)
    {
        apply(line);
        SDL_Log("%s", line.c_str());
    }
#endif
    logFile.flush();

    bool succeeded;
    {
        std::lock_guard lock(m_mutex);
        succeeded = !m_cancelled && exitCode == 0 && !m_progress.runtime.empty();
    }
    if (succeeded && !m_stepOnly)
    {
        CleanAfterInstall(m_out, m_logFolder);
        MarkGameLayout(m_logFolder);
    }

    std::lock_guard lock(m_mutex);
    InstallProgress& progress = m_progress;
    if (!progress.steps.empty() && progress.steps.back().endedAt == 0)
        progress.steps.back().endedAt = SDL_GetTicks();
    if (m_cancelled)
        progress.state = InstallProgress::State::Cancelled;
    else if (exitCode == 0 && !progress.runtime.empty())
        progress.state = InstallProgress::State::Done;
    else
    {
        progress.state = InstallProgress::State::Failed;
        if (progress.error.empty())
            progress.error = exitCode != 0
                                 ? Tf("The installer stopped with exit code {}.", exitCode)
                                 : std::string(Tr(m_stepOnly ? N_("The game tools stopped before the end.")
                                                             : N_("The installer stopped before the game was built.")));
    }
    m_pid = 0;
    m_running = false;
}

uint64_t ThreadsBesideGame(uint64_t threads)
{
    for (int given = ThreadsKeptForGame(std::popcount(threads)); given > 0; given--)
        threads &= threads - 1; // the lowest one goes to the game
    return threads;
}

void GameInstaller::MakeRoom(bool forGame)
{
    if (forGame == m_roomMade || !m_running)
        return;
    m_roomMade = forGame;
#if defined(_WIN32)
    // The job's processes all move at once, and those they start later.
    DWORD_PTR ours = 0, all = 0;
    if (m_job == nullptr || !GetProcessAffinityMask(GetCurrentProcess(), &ours, &all) || ours == 0)
        return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_AFFINITY;
    limits.BasicLimitInformation.Affinity = forGame ? DWORD_PTR(ThreadsBesideGame(ours)) : ours;
    SetInformationJobObject(static_cast<HANDLE>(m_job), JobObjectExtendedLimitInformation, &limits, sizeof(limits));
#elif defined(__linux__) && !defined(__ANDROID__)
    cpu_set_t kept;
    if (sched_getaffinity(0, sizeof(kept), &kept) != 0)
        return;
    std::vector<std::pair<int, int>> threads; // by core: Linux numbers a core's two threads far apart
    for (int cpu = 0; cpu < CPU_SETSIZE; cpu++)
        if (CPU_ISSET(cpu, &kept))
        {
            int core = cpu;
            std::ifstream(fmt::format("/sys/devices/system/cpu/cpu{}/topology/core_id", cpu)) >> core;
            threads.emplace_back(core, cpu);
        }
    std::ranges::sort(threads);
    if (forGame)
        for (int i = 0; i < ThreadsKeptForGame(int(threads.size())); i++)
            CPU_CLR(threads[size_t(i)].second, &kept);
    // Arkeyan-Builder's own threads: the compilers they start from now on are given the same.
    std::error_code error;
    for (const auto& task : std::filesystem::directory_iterator(fmt::format("/proc/{}/task", m_pid.load()), error))
        sched_setaffinity(std::atoi(task.path().filename().c_str()), sizeof(kept), &kept);
#endif
}

void GameInstaller::Cancel()
{
    if (!m_running || (m_process == nullptr && m_pid == 0))
        return;
    if (!m_cancelled)
        m_cancelledAt = SDL_GetTicks();
    m_cancelled = true;
#if defined(_WIN32)
    if (m_job != nullptr)
        TerminateJobObject(static_cast<HANDLE>(m_job), 1);
    else
        KillBuilder(true);
#else
    KillBuilder(false); // SIGTERM lets Arkeyan-Builder stop its compilers; Read() forces it after a while
#endif
}

#if defined(__ANDROID__)
bool GameInstaller::WaitBuilder(bool block, int* exitCode)
{
    int status = 0;
    pid_t pid;
    while ((pid = waitpid(pid_t(m_pid), &status, block ? 0 : WNOHANG)) < 0 && errno == EINTR)
    {}
    if (pid <= 0)
        return pid < 0; // an error: nothing left to wait for
    *exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    return true;
}

void GameInstaller::KillBuilder(bool force)
{
    kill(-pid_t(m_pid), force ? SIGKILL : SIGTERM); // its process group: the compilers too
}

size_t GameInstaller::ReadBuilder(char* buffer, size_t size, bool* ended)
{
    const ssize_t read = m_output < 0 ? 0 : ::read(m_output, buffer, size);
    *ended = read == 0 || (read < 0 && errno != EAGAIN && errno != EINTR);
    return read > 0 ? size_t(read) : 0;
}
#else
// Read() waits on the process while Cancel() kills it from the UI thread: SDL's process is not safe to use from both at
// once (a kill after the wait reaped the process could reach another one given its PID).
bool GameInstaller::WaitBuilder(bool block, int* exitCode)
{
    std::lock_guard lock(m_processMutex);
    return SDL_WaitProcess(m_process, block, exitCode);
}

void GameInstaller::KillBuilder(bool force)
{
    std::lock_guard lock(m_processMutex);
    SDL_KillProcess(m_process, force);
}

size_t GameInstaller::ReadBuilder(char* buffer, size_t size, bool* ended)
{
    SDL_IOStream* output = static_cast<SDL_IOStream*>(
        SDL_GetPointerProperty(SDL_GetProcessProperties(m_process), SDL_PROP_PROCESS_STDOUT_POINTER, nullptr));
    const size_t read = output != nullptr ? SDL_ReadIO(output, buffer, size) : 0;
    *ended = output == nullptr || SDL_GetIOStatus(output) == SDL_IO_STATUS_EOF ||
             SDL_GetIOStatus(output) == SDL_IO_STATUS_ERROR;
    return read;
}
#endif

void GameInstaller::Join()
{
    if (m_thread.joinable())
        m_thread.join();
    if (m_process != nullptr)
    {
        SDL_DestroyProcess(m_process);
        m_process = nullptr;
    }
#if defined(__ANDROID__)
    if (m_output >= 0)
        close(m_output);
    m_output = -1;
#endif
#if defined(_WIN32)
    if (m_job != nullptr)
        CloseHandle(static_cast<HANDLE>(m_job));
#endif
    m_job = nullptr;
}

InstallProgress GameInstaller::Snapshot(size_t logTail)
{
    std::lock_guard lock(m_mutex);
    // Every field but the log, which can be long: only its last lines are copied.
    std::vector<std::string> log = std::move(m_progress.log);
    InstallProgress copy = m_progress;
    m_progress.log = std::move(log);
    copy.logLines = m_progress.log.size();
    size_t first = m_progress.log.size() - std::min(logTail, m_progress.log.size());
    copy.log.assign(m_progress.log.begin() + first, m_progress.log.end());
    return copy;
}

std::string GameInstaller::FullLog()
{
    std::lock_guard lock(m_mutex);
    std::string text;
    for (const std::string& line : m_progress.log)
        text += line + "\n";
    return text;
}
