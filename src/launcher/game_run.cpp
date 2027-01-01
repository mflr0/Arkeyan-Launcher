#include "launcher/game_run.h"
#include "launcher/report.h"
#include "shared/log_text.h"
#include "shared/runtime_names.h"
#include "shared/collection/datadir.h"
#include "shared/collection/save_backup.h"
#include "launcher/env.h"
#include "launcher/i18n.h"
#include "launcher/game_install.h"
#include "launcher/game_keys.h"
#include "launcher/game_names.h"
#include "launcher/portal_driver.h"
#include "launcher/portal_probe_text.h"
#include "launcher/shortcut.h"
#include "launcher/game_settings.h"
#include "launcher/launcher.h"
#include "launcher/updater.h"
#include <SDL3/SDL.h>
#include <future>
#include <algorithm>
#include <cstring>
#include <fmt/format.h>
#include <fstream>
#include "launcher/game_window.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace
{
    std::filesystem::path Path(const std::string& utf8)
    {
        return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
    }

    std::string Utf8(const std::filesystem::path& path)
    {
        std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    // The capture, open for a game to append to. SDL opens files on Windows without sharing them, so nothing else could read
    // the log while the game runs. Read only: a second writer, a rename or a delete is still refused.
    SDL_IOStream* OpenCapture(const std::filesystem::path& file)
    {
#if defined(_WIN32)
        const HANDLE handle = CreateFileW(
            file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return nullptr;
        SDL_IOStreamInterface stream;
        SDL_INIT_INTERFACE(&stream);
        stream.write = [](void* data, const void* bytes, size_t size, SDL_IOStatus* status) -> size_t {
            DWORD written = 0;
            if (!WriteFile(HANDLE(data), bytes, DWORD(size), &written, nullptr))
                *status = SDL_IO_STATUS_ERROR;
            return written;
        };
        stream.close = [](void* data) { return CloseHandle(HANDLE(data)) != 0; };
        SDL_IOStream* log = SDL_OpenIO(&stream, handle);
        if (log == nullptr)
            CloseHandle(handle);
        else // what SDL_CreateProcessWithProperties gives the game
            SDL_SetPointerProperty(SDL_GetIOProperties(log), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, handle);
        return log;
#else
        return SDL_IOFromFile(Utf8(file).c_str(), "ab");
#endif
    }

    // Starts `arguments` with stdout and stderr piped; false (with SDL's error in `error`) when it can't start.
    SDL_Process* Spawn(const std::vector<std::string>& arguments, std::string& error)
    {
        std::vector<const char*> argv;
        for (const std::string& argument : arguments)
            argv.push_back(argument.c_str());
        argv.push_back(nullptr);
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
#if defined(_WIN32)
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true); // no console window
#endif
        SDL_Environment* environment = CreateGameEnvironment(); // both names of every variable: older and newer games
        if (environment != nullptr)
            SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (environment != nullptr)
            SDL_DestroyEnvironment(environment);
        if (process == nullptr)
            error = SDL_GetError();
        return process;
    }

    // Reads the process's output until it ends, handing every chunk to `sink`; returns the exit code (-1 if unknown).
    // `timeoutMs` > 0 kills it after that long (the exit code is then -1 and `timedOut` is set).
    template <class Sink>
    int Drain(SDL_Process* process, Sink&& sink, uint32_t timeoutMs, bool* timedOut)
    {
        SDL_IOStream* output = static_cast<SDL_IOStream*>(
            SDL_GetPointerProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_STDOUT_POINTER, nullptr));
        int exitCode = -1;
        bool exited = false;
        uint64_t start = SDL_GetTicks(), exitedAt = 0;
#if defined(_WIN32)
        // SDL doesn't report the exit code of a background process: read it from a handle of our own.
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
            DWORD(SDL_GetNumberProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PID_NUMBER, 0)));
#endif
        char buffer[8192];
        for (;;)
        {
            if (!exited && SDL_WaitProcess(process, false, &exitCode))
            {
                exited = true;
                exitedAt = SDL_GetTicks();
            }
            if (exited && SDL_GetTicks() - exitedAt > 1000) // a child that kept the pipe open
                break;
            if (timeoutMs > 0 && !exited && SDL_GetTicks() - start > timeoutMs)
            {
                SDL_KillProcess(process, true);
                if (timedOut != nullptr)
                    *timedOut = true;
                timeoutMs = 0;
            }
            size_t read = output != nullptr ? SDL_ReadIO(output, buffer, sizeof(buffer)) : 0;
            if (read > 0)
            {
                sink(buffer, read);
                continue;
            }
            if (exited && (output == nullptr || SDL_GetIOStatus(output) == SDL_IO_STATUS_EOF ||
                              SDL_GetIOStatus(output) == SDL_IO_STATUS_ERROR))
                break;
            SDL_Delay(15);
        }
        if (!exited)
            SDL_WaitProcess(process, true, &exitCode);
#if defined(_WIN32)
        if (handle != nullptr)
        {
            DWORD code = 0;
            if (GetExitCodeProcess(handle, &code) && code != STILL_ACTIVE)
                exitCode = int(code);
            CloseHandle(handle);
        }
#endif
        return exitCode;
    }

    // Minimal reader for the probe's lines: one JSON object, string / number / boolean values, and objects of strings
    // one level deep, whose entries come out as "<key>.<name>" in their order ("methods": each write method's result).
    bool ParseFlatObject(const std::string& line, std::vector<std::pair<std::string, std::string>>& fields)
    {
        size_t i = line.find('{');
        if (i == std::string::npos)
            return false;
        auto skip = [&] {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
                i++;
        };
        auto string = [&](std::string& out) {
            if (i >= line.size() || line[i] != '"')
                return false;
            for (i++; i < line.size() && line[i] != '"'; i++)
            {
                if (line[i] == '\\' && i + 1 < line.size())
                {
                    char c = line[++i];
                    out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
                }
                else
                    out += line[i];
            }
            if (i >= line.size())
                return false;
            i++;
            return true;
        };
        i++;
        for (;;)
        {
            skip();
            if (i < line.size() && line[i] == '}')
                return true;
            std::string key, value;
            if (!string(key))
                return false;
            skip();
            if (i >= line.size() || line[i] != ':')
                return false;
            i++;
            skip();
            if (i < line.size() && line[i] == '{')
            {
                for (i++;;)
                {
                    skip();
                    if (i < line.size() && line[i] == '}')
                    {
                        i++;
                        break;
                    }
                    std::string name, entry;
                    if (!string(name))
                        return false;
                    skip();
                    if (i >= line.size() || line[i] != ':')
                        return false;
                    i++;
                    skip();
                    if (!string(entry))
                        return false;
                    fields.emplace_back(key + "." + name, entry);
                    skip();
                    if (i < line.size() && line[i] == ',')
                        i++;
                }
                skip();
                if (i < line.size() && line[i] == ',')
                    i++;
                continue;
            }
            if (i < line.size() && line[i] == '"')
            {
                if (!string(value))
                    return false;
            }
            else
                while (i < line.size() && line[i] != ',' && line[i] != '}')
                    value += line[i++];
            while (!value.empty() && (value.back() == ' ' || value.back() == '\r'))
                value.pop_back();
            fields.emplace_back(key, value);
            skip();
            if (i < line.size() && line[i] == ',')
                i++;
        }
    }
}

std::filesystem::path GameLogFolder()
{
    if (const char* override = LauncherEnv("ARKEYAN_LAUNCHER_LOG_DIR"); override != nullptr && *override != 0) // tests
        return Path(override);
    return LauncherDataFolder() / "logs";
}

std::filesystem::path RuntimeLogFolder()
{
    if (const char* override = LauncherEnv("ARKEYAN_LAUNCHER_LOG_DIR"); override != nullptr && *override != 0) // tests
        return Path(override);
    return GameDataFolder(ActiveGame());
}

GameRunResult RunGame(
    const std::string& runtime, const std::string& iso, const std::vector<std::string>& extraArguments)
{
    GameRunResult result;
    WaitGameLogs();
    std::filesystem::path folder = GameLogFolder();
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::filesystem::path capture = folder / CaptureLogName;
    std::filesystem::rename(capture, folder / CapturePreviousLogName, error);

    // On Linux SDL forks before it finds out that the program is missing: the child then only exits.
    if (!std::filesystem::exists(Path(runtime), error))
    {
        result.error = Tr("Couldn't start the game: the file is missing");
        return result;
    }
    std::vector<std::string> arguments{ runtime };
    if (!iso.empty())
        arguments.push_back(iso);
    arguments.insert(arguments.end(), extraArguments.begin(), extraArguments.end());
    SDL_Process* process = Spawn(arguments, result.error);
    if (process == nullptr)
    {
        result.error = Tf("Couldn't start the game: {}", result.error);
        return result;
    }
    result.started = true;
    std::ofstream log(capture, std::ios::binary | std::ios::trunc);
    log << "# " << runtime << " " << iso << "\n# Arkeyan Launcher " << LauncherVersion() << "\n";
    result.exitCode = Drain(
        process,
        [&](const char* data, size_t size) {
            log.write(data, std::streamsize(size));
            log.flush();
        },
        0, nullptr);
    log << "\n# exit code " << result.exitCode << "\n";
    SDL_DestroyProcess(process);
    return result;
}

std::string GameLanguageToPass(
    std::string saved, const std::vector<std::string>& held, bool firstHeld, std::string_view unsaved)
{
    // Japanese alone: the texts are the game's, but its F3 menu is ours, and has the launcher's languages.
    if (firstHeld && held.size() == 1 && held.front() == "ja")
        return std::string(unsaved);
    if (saved.empty() && std::find(held.begin(), held.end(), unsaved) != held.end())
        saved = std::string(unsaved);
    // Languages added to a Japanese game: the launcher's is not one of them, and Japanese is for who asks for it.
    if (firstHeld && saved.empty() && held.size() > 1 && std::find(held.begin(), held.end(), "ja") != held.end())
        return held.front();
    if (saved.empty() || held.empty() || std::find(held.begin(), held.end(), saved) != held.end())
        return saved;
    return firstHeld ? held.front() : std::string();
}

static RunChoices g_run;
void SetRunChoices(RunChoices choices) { g_run = std::move(choices); }

GameLaunch PrepareGameLaunch(
    const GameInfo& game, LauncherConfig& config, const std::string& configPath, const std::string& installed)
{
    GameLaunch launch;
    launch.runtime = FindRuntime(game, config, true);
    if (launch.runtime.empty())
        launch.runtime = !installed.empty() ? installed : FindRuntime(game, config);
    if (launch.runtime.empty())
    {
        launch.error =
            Tf("The game ({}) wasn't found next to Arkeyan Launcher.\n\nPut it in the same folder.", game.runtime);
        return launch;
    }
    // The video settings of this game are what the runtime reads from [video] (game_settings.h); its keys it reads from
    // [input] and the game's own [<game>.input] (game_keys.h).
    const bool takesSettings = game.platform == GamePlatform::Xbox360 || game.platform == GamePlatform::WiiU ||
                               game.platform == GamePlatform::N3DS;
    if (takesSettings)
    {
        ApplyGameVideo(config, game.id);
        MigrateInput(config);
    }
    if (!SaveLauncherConfig(configPath, config))
    {
        launch.runtime.clear();
        launch.error = Tr("Couldn't save the settings");
        return launch;
    }
    // Settings the runtime already takes from its environment (the rest it reads from launcher.ini; docs/settings.md).
    auto setting = [&](const char* section, const char* key) {
        auto entry = config.find(section);
        if (entry == config.end())
            return std::string();
        auto value = entry->second.find(key);
        return value != entry->second.end() ? value->second : std::string();
    };
    auto pass = [&](const char* variable, const char* section, const char* key) {
        if (std::string value = setting(section, key); !value.empty())
            launch.variables.emplace_back(variable, value);
    };
    if (game.platform != GamePlatform::Xbox360)
        launch.variables.emplace_back("ARKEYAN_SETTINGS", configPath);
    pass("ARKEYAN_PORTAL", "portal", "mode");
    // [portal] place is the older list of figures to start on the portal; once the seats moved to the session file
    // ([collection] moved) a left-over one would put its figures back over the seats the player chose.
    if (setting("collection", "moved") != "1")
        pass("ARKEYAN_PORTAL_PLACE", "portal", "place");
    // A language the disc does not hold is not passed as is: the text takes the disc's first language and the voices
    // follow the text, which is what the Language tab shows then. Nothing known about the disc: passed as saved.
    // Nothing chosen: the launcher's own language when the disc holds it (the Language tab shows that too), else the game's;
    // for the voices ("Same as text"), the text's.
    const art::DiscLanguages onDisc = StoredDiscLanguages(config, game.id);
    const std::string chosen = g_run.language.empty() ? setting(game.id, "language") : g_run.language;
    const std::string text = GameLanguageToPass(chosen, onDisc.text, true, i18n::Current());
    const std::string voice = GameLanguageToPass(setting(game.id, "voice_language"), onDisc.voice, false, text);
    if (!text.empty())
        launch.variables.emplace_back("ARKEYAN_LANGUAGE", text);
    if (!voice.empty())
        launch.variables.emplace_back("ARKEYAN_VOICE_LANGUAGE", voice);
    // A game built before the one data folder would look for its saves and settings in the older folders, which the
    // migration emptied: point it at the new ones until "Update the game" rebuilds it (docs/install.md, "Older builds").
    // The games folder: the game reads its textures-hd and gamedata there (datadir::GameFiles); a game built before it
    // ignores it and keeps reading them in its data folder, where a move leaves them.
    if (const std::filesystem::path games = GamesFolder(); !games.empty())
        launch.variables.emplace_back("ARKEYAN_GAMES_DIR", Utf8(games));
    const std::filesystem::path gameFolder = GameDataFolder(game.id);
    if (IsOlderLayoutBuild(Path(launch.runtime), GameFilesFolder(game.id), gameFolder) ||
        IsOlderLayoutBuild(Path(launch.runtime), gameFolder))
    {
        launch.variables.emplace_back("ARKEYAN_LAUNCHER_INI", configPath);
        launch.variables.emplace_back("ARKEYAN_SAVE_DIR", Utf8(gameFolder / "saves"));
        launch.variables.emplace_back("ARKEYAN_LOG", Utf8(gameFolder / RuntimeLogName));
        launch.variables.emplace_back("ARKEYAN_PORTRAITS", Utf8(gameFolder / "portraits"));
    }
    // Played from RecompLauncher's Big Picture (a controller, the couch): fullscreen for this run, the setting unchanged.
    // Not Racing on Wii nor the phone games: their runtimes take no settings on the command line.
    if (!takesSettings)
        return launch;
    const char* mode = ManagedByRecompLauncher() ? SDL_getenv("RECOMPLAUNCHER_MODE") : nullptr;
    if (mode != nullptr && std::string_view(mode) == "bigpicture")
        launch.arguments.emplace_back("--fullscreen");
    launch.arguments.insert(launch.arguments.end(), g_run.options.begin(), g_run.options.end()); // the last one wins
    return launch;
}

GameSession::GameSession(std::vector<std::string> games, Marker marker, WindowControl windows)
    : m_games(std::move(games)), m_marker(std::move(marker)), m_windows(std::move(windows))
{
    if (!m_marker)
        m_marker = [](const std::string& game) { return GameIsRunning(FoldersOf(game)); };
    if (!m_windows.available)
        m_windows.available = game_window::Available;
    if (!m_windows.show)
        m_windows.show = game_window::Show;
#if defined(_WIN32)
    if (!m_windows.close)
        m_windows.close = game_window::Close;
#endif
}

GameSession::~GameSession()
{
    if (m_log != nullptr)
        SDL_CloseIO(m_log);
    if (m_process != nullptr)
        SDL_DestroyProcess(m_process); // the game itself is not stopped
#if defined(_WIN32)
    if (m_handle != nullptr)
        CloseHandle(HANDLE(m_handle));
#endif
}

std::string GameSession::Marked() const
{
    for (const std::string& game : m_games)
        if (m_marker(game))
            return game;
    return {};
}

bool GameSession::Start(const std::string& game, const GameLaunch& launch, const std::string& iso, std::string& error)
{
    // A game started by hand a moment ago counts too: the markers are looked at now, not at the next poll.
    if (m_game.empty())
        m_game = Marked();
    if (!m_game.empty())
    {
        error = Tf("{} is running", GameName(m_game, GameNameForm::Short));
        return false;
    }
    std::error_code ignored;
    if (launch.runtime.empty() || !std::filesystem::exists(Path(launch.runtime), ignored))
    {
        error = Tr("Couldn't start the game: the file is missing");
        return false;
    }
    m_launch = launch;
    m_iso = iso;
    m_restarted = false;
    // The game exits with GameRestartExitCode instead of starting a new copy of itself: this launcher starts it again.
    m_launch.variables.emplace_back("ARKEYAN_LAUNCHER_RESTARTS", "1");
#if defined(_WIN32)
    // "Set up the portal" in the game's own menu starts it with --portal-driver (docs/support.md).
    m_launch.variables.emplace_back("ARKEYAN_LAUNCHER_EXE", datadir::Text(SelfExecutable()));
#endif
    return Spawn(game, m_launch, iso, error);
}

bool GameSession::Spawn(const std::string& game, const GameLaunch& launch, const std::string& iso, std::string& error)
{
    std::error_code ignored;
#if defined(__ANDROID__)
    // The runtime is the game's APK: its package is installed (Android's prompt) when the APK is newer, then started with
    // the disc and the variables as its intent's extras. Its output is not captured: it writes its own Arkeyan.log.
    const std::filesystem::path folder = GameLogFolder();
    std::filesystem::create_directories(folder, ignored);
    m_start = {};
    m_start.apk = launch.runtime;
    m_start.package = "org.arkeyan.game." + game;
    if (const GameInfo* info = FindGame(game); info == nullptr || info->platform == GamePlatform::Xbox360)
        m_start.arguments.push_back(iso);
    m_start.exitFile = Utf8(folder / (game + ".exited"));
    m_pressFile = Utf8(folder / (game + ".presses.txt"));
    std::filesystem::remove(Path(m_start.exitFile), ignored);
    std::ofstream(Path(m_pressFile), std::ios::binary | std::ios::trunc);
    if (SDL_Environment* environment = CreateGameEnvironment(launch.variables); environment != nullptr)
    {
        char** variables = SDL_GetEnvironmentVariables(environment);
        for (char** variable = variables; variable != nullptr && *variable != nullptr; ++variable)
            if (std::string_view text = *variable;
                text.starts_with("ARKEYAN_") || text.starts_with("SDL_") || text.starts_with("RL_SESSION="))
                m_start.environment.emplace_back(text);
        SDL_free(variables);
        SDL_DestroyEnvironment(environment);
    }
    m_start.environment.push_back("ARKEYAN_PRESS_FILE=" + m_pressFile);
    const int64_t installed = androidapp::InstalledVersion(m_start.package);
    m_installing = installed < 0 || androidapp::ApkVersion(m_start.apk) > installed;
    if (m_installing)
        m_installSession = androidapp::CreateInstallSession();
    if (m_installing ? m_installSession < 0 || !androidapp::BeginInstall(m_installSession, m_start.apk)
                     : !androidapp::StartGame(m_start))
    {
        std::string message;
        if (m_installing)
        {
            androidapp::InstallStatus(m_installSession, message);
            if (m_installSession >= 0)
                androidapp::ForgetInstall(m_installSession);
        }
        error = m_installing ? Tf("Android couldn't install the game: {}", message)
                             : Tf("Couldn't start the game: {}", m_start.package);
        m_installing = false;
        return false;
    }
    m_app = true;
    m_game = game;
    m_stopping = false;
    m_forceAt = 0;
    fprintf(stderr, "launcher: %s %s\n", game.c_str(), m_installing ? "installing" : "started");
    return true;
#else
    WaitGameLogs(); // the capture is renamed below
    // The output goes straight into the file (the previous run's kept as .prev): nothing of the launcher stands between the
    // game and its log, and a launcher that is closed leaves the game running.
    const std::filesystem::path folder = GameLogFolder(), capture = folder / CaptureLogName;
    std::filesystem::create_directories(folder, ignored);
    std::filesystem::rename(capture, folder / CapturePreviousLogName, ignored);
    SDL_IOStream* log = OpenCapture(capture);
    if (log != nullptr)
    {
        const std::string head = fmt::format("# {} {}\n# Arkeyan Launcher {}\n# game {}\n{}", launch.runtime, iso,
            LauncherVersion(), game, launch.kit.empty() ? "" : fmt::format("# kit {}\n", launch.kit));
        SDL_WriteIO(log, head.data(), head.size());
        SDL_FlushIO(log);
    }
    std::vector<const char*> argv{ launch.runtime.c_str() };
    if (const GameInfo* info = FindGame(game); info == nullptr || info->platform == GamePlatform::Xbox360)
        argv.push_back(iso.c_str());
    for (const std::string& argument : launch.arguments)
        argv.push_back(argument.c_str());
    argv.push_back(nullptr);
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    if (log != nullptr)
    {
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, log);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    }
    else
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
#if defined(_WIN32)
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true); // no console window
#endif
    SDL_Environment* environment = CreateGameEnvironment(launch.variables);
    if (environment != nullptr)
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
    SDL_Process* process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (environment != nullptr)
        SDL_DestroyEnvironment(environment);
    if (process == nullptr)
    {
        error = Tf("Couldn't start the game: {}", SDL_GetError());
        if (log != nullptr)
            SDL_CloseIO(log);
        return false;
    }
    m_process = process;
    m_log = log;
    m_game = game;
    m_stopping = false;
    m_forceAt = 0;
#if defined(_WIN32)
    // SDL doesn't report the exit code of a background process: read it from a handle of our own.
    m_handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(Pid()));
    AllowSetForegroundWindow(DWORD(Pid())); // its window comes to the front, also when none of ours had it
#endif
    fprintf(stderr, "launcher: %s started (process %lld)\n", game.c_str(),
        (long long)SDL_GetNumberProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PID_NUMBER, 0));
    return true;
#endif
}

uint32_t GameSession::Pid() const
{
    return m_process == nullptr
               ? 0
               : uint32_t(SDL_GetNumberProperty(SDL_GetProcessProperties(m_process), SDL_PROP_PROCESS_PID_NUMBER, 0));
}

bool GameSession::Stop(uint64_t nowMs)
{
#if defined(__ANDROID__)
    if (m_app)
    {
        // No signal reaches another app: the game reads "quit" from its press file, and only in front (SDL holds its
        // loop while the app is in the background), so it is brought there first. One that does not answer (gone
        // without its exit file) counts as ended after the timeout.
        if (!m_stopping)
        {
            std::ofstream(Path(m_pressFile), std::ios::binary | std::ios::app) << "quit\n";
            if (!m_installing)
                androidapp::StartGame(m_start); // the same intent only brings its task to the front
            m_stopping = true;
            m_forceAt = nowMs + StopTimeoutMs;
        }
        return true;
    }
#endif
    if (!Ours() || Pid() == 0)
        return false;
    if (m_stopping)
        return true; // repeated presses never postpone the timeout
    if (m_windows.close)
        m_windows.close(Pid()); // WM_CLOSE; a missing or unresponsive window still gets the timeout
    else
        SDL_KillProcess(m_process, false); // SIGTERM: SDL turns it into the same quit event as closing the window
    m_stopping = true;
    m_forceAt = nowMs + StopTimeoutMs;
    return true;
}

bool GameSession::CanShow() const
{
#if defined(__ANDROID__)
    if (m_app)
        return !m_installing && !m_stopping;
#endif
    return Ours() && Pid() != 0 && !m_stopping && m_windows.available(Pid());
}

bool GameSession::Show()
{
#if defined(__ANDROID__)
    if (m_app) // its task comes to the front: the same intent starts nothing new
        return CanShow() && androidapp::StartGame(m_start);
#endif
    return CanShow() && m_windows.show(Pid());
}

std::optional<GameSession::Ended> GameSession::Poll(uint64_t nowMs)
{
#if defined(__ANDROID__)
    if (m_app)
    {
        std::string error;
        if (m_installing)
        {
            std::string message;
            const auto result = androidapp::InstallStatus(m_installSession, message);
            if (result != androidapp::Install::Waiting)
                androidapp::ForgetInstall(m_installSession);
            switch (result)
            {
            case androidapp::Install::Waiting: return std::nullopt;
            case androidapp::Install::Installed:
                m_installing = false;
                if (!androidapp::StartGame(m_start))
                    error = Tf("Couldn't start the game: {}", m_start.package);
                break;
            case androidapp::Install::Interrupted:
            case androidapp::Install::Refused:
                error = Tr("Android didn't install the game. Install it again and allow the install to play.");
                break;
            case androidapp::Install::Failed: error = Tf("Android couldn't install the game: {}", message); break;
            }
            if (error.empty())
                return std::nullopt;
        }
        else
        {
            std::error_code ignored;
            if (!std::filesystem::exists(Path(m_start.exitFile), ignored) && !(m_stopping && nowMs >= m_forceAt))
                return std::nullopt;
        }
        m_app = m_installing = false;
        m_nextLook = 0;
        fprintf(stderr, "launcher: %s stopped\n", m_game.c_str());
        return Ended{ std::exchange(m_game, std::string()), true, 0, std::exchange(m_stopping, false), false, error };
    }
#endif
    if (m_process != nullptr)
    {
        int exitCode = -1;
        if (!SDL_WaitProcess(m_process, false, &exitCode))
        {
            if (m_stopping && nowMs >= m_forceAt)
            {
                SDL_KillProcess(m_process, true); // this SDL process owns exactly the PID started above
                m_forceAt = nowMs + StopTimeoutMs; // retry a failed termination without blocking the window
            }
            return std::nullopt;
        }
        const uint32_t pid = Pid(); // read before the process is destroyed: the game's marker holds it
#if defined(_WIN32)
        if (m_handle != nullptr)
        {
            DWORD code = 0;
            if (GetExitCodeProcess(HANDLE(m_handle), &code) && code != STILL_ACTIVE)
                exitCode = int(code);
            CloseHandle(HANDLE(m_handle));
            m_handle = nullptr;
        }
#endif
        if (m_log != nullptr)
        {
            const std::string tail = fmt::format("\n# exit code {}\n", exitCode);
            SDL_WriteIO(m_log, tail.data(), tail.size());
            SDL_CloseIO(m_log);
            m_log = nullptr;
        }
        SDL_DestroyProcess(m_process);
        m_process = nullptr;
        m_nextLook = 0; // and the markers again at once
        fprintf(stderr, "launcher: %s stopped (exit code %d)\n", m_game.c_str(), exitCode);
        // Direct3D 12 showed nothing: the game switched itself to Vulkan and is started again, once (never a loop).
        if (exitCode == GameRestartExitCode && !m_stopping && !m_restarted)
        {
            m_restarted = true;
            GameLaunch vulkan = m_launch;
            vulkan.variables.emplace_back("ARKEYAN_GPU_BACKEND", "vulkan");
            std::string error;
            if (Spawn(m_game, vulkan, m_iso, error))
                return Ended{ m_game, true, exitCode, false, true };
            fprintf(stderr, "launcher: %s not started again: %s\n", m_game.c_str(), error.c_str());
        }
        // A crash leaves the game's marker behind, and Windows may give its process number to another program.
        if (const std::filesystem::path saves = FoldersOf(m_game).saves; !saves.empty())
            savebackup::ClearGameRunning(long(pid), saves);
        return Ended{ std::exchange(m_game, std::string()), true, exitCode, std::exchange(m_stopping, false) };
    }
    if (nowMs < m_nextLook)
        return std::nullopt;
    m_nextLook = nowMs + MarkerMs;
    std::string marked = Marked();
    if (marked == m_game)
        return std::nullopt;
    std::string before = std::exchange(m_game, std::move(marked));
    if (before.empty())
        return std::nullopt; // one found running
    return Ended{ std::move(before), false, 0 };
}

std::string ReadLogTail(const std::filesystem::path& file, size_t maxBytes)
{
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream)
        return {};
    size_t size = size_t(stream.tellg());
    size_t start = size > maxBytes ? size - maxBytes : 0;
    stream.seekg(std::streamoff(start));
    std::string text(size - start, '\0');
    stream.read(text.data(), std::streamsize(text.size()));
    if (start > 0)
        if (size_t newline = text.find('\n'); newline != std::string::npos)
            text.erase(0, newline + 1);
    return text;
}

std::string ValidUtf8(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    const char* at = text.data();
    for (size_t left = text.size(); left > 0;)
    {
        const char* from = at;
        if (SDL_StepUTF8(&at, &left) == SDL_INVALID_UNICODE_CODEPOINT)
            out += "\xEF\xBF\xBD";
        else if (at == from) // NUL: SDL does not step over it
            at++, left--;
        else
            out.append(from, at);
    }
    return out;
}

namespace
{
    std::time_t WrittenAt(const std::filesystem::path& file)
    {
        SDL_PathInfo info{};
        if (!SDL_GetPathInfo(Utf8(file).c_str(), &info) || info.type != SDL_PATHTYPE_FILE)
            return 0;
        return std::time_t(info.modify_time / 1000000000);
    }

    // "# game <id>" in the capture's first lines (GameSession::Start writes it).
    std::string CaptureGame(const std::filesystem::path& capture)
    {
        std::ifstream in(capture, std::ios::binary);
        std::string line;
        for (int i = 0; i < 3 && std::getline(in, line); i++)
            if (line.starts_with("# game "))
                return line.substr(7);
        return {};
    }
}

std::filesystem::path CaptureLog(const std::filesystem::path& folder)
{
    const std::filesystem::path current = folder / CaptureLogName, older = folder / LegacyCaptureLogName;
    return WrittenAt(older) > WrittenAt(current) ? older : current;
}

GameLog NewestGameLog(
    const std::filesystem::path& capture, const std::vector<std::pair<std::string, std::filesystem::path>>& own)
{
    GameLog newest;
    for (const auto& [game, file] : own)
        if (std::time_t written = WrittenAt(file); written != 0 && written > newest.written)
            newest = { file, game, written };
    if (std::time_t written = WrittenAt(capture); written != 0 && written + 10 >= newest.written)
    {
        std::string game = CaptureGame(capture);
        if (game.empty() && !newest.file.empty() && newest.written <= written + 10 && written <= newest.written + 10)
            game = newest.game; // an older launcher's capture of the same run
        newest = { capture, game, written };
    }
    return newest;
}

namespace
{
    std::future<void> g_cleaning;
}

void WaitGameLogs()
{
    if (g_cleaning.valid())
        g_cleaning.get();
}

void CleanGameLogsInBackground(const std::filesystem::path& settingsFile)
{
    WaitGameLogs();
    g_cleaning = std::async(std::launch::async, [settingsFile] {
        try
        {
            CleanGameLogs(settingsFile);
        }
        catch (...) // a log that can't be rewritten stays as it is
        {}
    });
}

void CleanGameLogs(const std::filesystem::path& settingsFile)
{
    launcher_report::Identity identity = launcher_report::CurrentIdentity("");
    launcher_report::AddSettingsFolders(identity, settingsFile);
    auto clean = [&](const std::filesystem::path& folder) {
        for (const bool previous : { false, true })
        {
            const std::filesystem::path log = runtime_names::ReadLog(folder, previous);
            launcher_report::AnonymiseFile(log, identity);
            launcher_report::AnonymiseFile(runtime_names::ClearLog(log), identity);
        }
    };
    bool running = false;
    const char* override = LauncherEnv("ARKEYAN_LAUNCHER_LOG_DIR");
    for (const GameNames& names : g_gameNames)
    {
        if (GameIsRunning(FoldersOf(names.id)))
            running = true;
        else if (override == nullptr || *override == 0)
            clean(LauncherDataFolder() / datadir::GameFolderName(names.id));
    }
    if (running)
        return; // the capture is that game's
    if (override != nullptr && *override != 0) // tests
        clean(Path(override));
    const std::filesystem::path folder = GameLogFolder();
    for (const char* name :
        { CaptureLogName, CapturePreviousLogName, LegacyCaptureLogName, LegacyCapturePreviousLogName })
        launcher_report::AnonymiseFile(folder / name, identity);
}

namespace
{
    std::vector<std::pair<std::string, std::filesystem::path>> OwnLogs()
    {
        std::vector<std::pair<std::string, std::filesystem::path>> own;
        if (const char* override = LauncherEnv("ARKEYAN_LAUNCHER_LOG_DIR");
            override != nullptr && *override != 0) // tests
            own.emplace_back(std::string(ActiveGame()), runtime_names::ReadLog(Path(override)));
        else
            for (const GameNames& names : g_gameNames)
                own.emplace_back(
                    names.id, runtime_names::ReadLog(LauncherDataFolder() / datadir::GameFolderName(names.id)));
        return own;
    }

    std::string LogName(const std::string& game)
    {
        const char* name = GameName(game, GameNameForm::Short);
        return name != nullptr ? name : "unknown game";
    }

    // A log is read whole up to this size, with its middle left out over it.
    constexpr size_t LargestLog = 16 * 1024 * 1024;

    std::string ReadWholeLog(const std::filesystem::path& file)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(file, error);
        if (error || size <= LargestLog)
            return ReadLogTail(file, LargestLog);
        std::ifstream stream(file, std::ios::binary);
        std::string start(64 * 1024, '\0');
        stream.read(start.data(), std::streamsize(start.size()));
        return start.substr(0, start.rfind('\n') + 1) + ReadLogTail(file, LargestLog);
    }
}

GameLog LastGameLog() { return NewestGameLog(CaptureLog(GameLogFolder()), OwnLogs()); }

std::string GameLogHeading(const GameLog& log)
{
    char when[32] = "unknown time";
    std::tm local{};
#if defined(_WIN32)
    const bool known = localtime_s(&local, &log.written) == 0;
#else
    const bool known = localtime_r(&log.written, &local) != nullptr;
#endif
    if (known)
        std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &local);
    return fmt::format("{}, last written {} (local time), {}", LogName(log.game), when, log.file.filename().string());
}

std::string GameLogText(size_t maxBytes)
{
    WaitGameLogs();
    const GameLog log = LastGameLog();
    return log.file.empty() ? std::string() : GameLogText(log, {}, maxBytes);
}

std::string GameLogText(const GameLog& log, const std::string& kit, size_t maxBytes)
{
    std::filesystem::path own;
    for (const auto& [game, file] : OwnLogs())
        if (game == log.game)
            own = file;
    // Started without the launcher, the game kept a clear copy itself, with the times.
    std::filesystem::path file = log.file;
    if (const std::filesystem::path clear = runtime_names::ClearLog(file);
        file == own && WrittenAt(clear) != 0 && WrittenAt(clear) + 10 >= log.written)
        file = clear;
    const std::string text = ReadWholeLog(file);
    if (text.empty())
        return {};
    logtext::About about;
    about.game = LogName(log.game);
    about.launcher = LauncherVersion();
    about.kit = kit;
    about.written = log.written;
    about.running = !log.game.empty() && GameIsRunning(FoldersOf(log.game));
    std::filesystem::path before = log.file;
    if (before == own)
        before = own.parent_path() / (own.filename() == runtime_names::LegacyLog ? runtime_names::LegacyPreviousLog
                                                                                 : runtime_names::PreviousLog);
    else
        before.replace_extension(".prev.log");
    const std::string game =
        before.parent_path() == own.parent_path() && log.file == own ? log.game : CaptureGame(before);
    return ValidUtf8(logtext::Report(text, GameLogHeading(log), about,
        { ReadWholeLog(before), before.filename().string(), LogName(game) }, ReadWholeLog(own), maxBytes));
}

bool ParseJsonLine(const std::string& line, std::vector<std::pair<std::string, std::string>>& fields)
{
    return ParseFlatObject(line, fields);
}

PortalProbeResult ParsePortalProbe(const std::string& output)
{
    PortalProbeResult result;
    size_t begin = 0;
    while (begin <= output.size())
    {
        size_t end = output.find('\n', begin);
        if (end == std::string::npos)
            end = output.size();
        std::vector<std::pair<std::string, std::string>> fields;
        if (ParseFlatObject(output.substr(begin, end - begin), fields))
        {
            auto get = [&](const char* key) {
                for (const auto& [name, value] : fields)
                    if (name == key)
                        return value;
                return std::string();
            };
            if (!get("transport").empty() && get("available") == "false")
            {
                std::string why = get("status");
                if (why.starts_with("error: "))
                    why.erase(0, 7);
                // libusb is Linux's only: Windows reaches Xbox portals through WinUSB and Windows' Xbox driver, macOS
                // through IOKit (older runtimes said "libusb-1.0 not found" there too).
                if (get("transport") == "usb" && why.find("libusb") != std::string::npos)
                {
#ifdef __linux__
                    result.notes.push_back(
                        Tr("Xbox portals need libusb-1.0: install your system's libusb-1.0 package, then test again."));
#endif
                }
                else
                    result.notes.push_back(Tf("{} can't be used: {}",
                        get("transport") == "usb" ? Tr("USB (Xbox) portals") : Tr("HID portals"), why));
            }
            else if (!get("note").empty())
                result.notes.push_back(get("note")); // what the system has that may be a portal (Windows)
            else if (get("done") == "true")
                result.ran = true;
            else if (!get("kind").empty())
            {
                PortalProbeEntry entry{ get("kind"), get("vid"), get("pid"), get("product"), get("opened") == "true",
                    get("status") };
                entry.id = get("id");
                entry.model = get("model");
                entry.verdict = get("verdict");
                entry.verdictReason = get("verdict_reason");
                entry.write = get("write");
                entry.details = get("details");
                for (const auto& [name, value] : fields)
                    if (name.starts_with("methods."))
                        entry.methods.emplace_back(name.substr(8), value);
                if (entry.product.empty())
                    entry.product = get("name"); // the first draft of the contract
                if (entry.status.empty())
                    entry.status = entry.opened ? "ok" : "error: not opened";
                result.portals.push_back(std::move(entry));
            }
        }
        begin = end + 1;
    }
    if (!result.ran)
        result.error = Tr("The game didn't finish the portal test.");
    return result;
}

namespace
{
    // The driver a portal is on and the package to delete, from the runtime's way back (its portal_usb.h,
    // WindowsDriverRemoval): "... the libusb0 driver, which ... pnputil /delete-driver oem42.inf /uninstall /force ...".
    bool DriverRemoval(const std::string& status, std::string& driver, std::string& inf)
    {
        const size_t remove = status.find("pnputil /delete-driver "), which = status.find(" driver, which");
        if (remove == std::string::npos || which == std::string::npos)
            return false;
        const size_t name = status.rfind(' ', which - 1);
        driver = status.substr(name + 1, which - name - 1);
        const size_t start = remove + strlen("pnputil /delete-driver "), end = status.find(' ', start);
        inf = status.substr(start, end == std::string::npos ? std::string::npos : end - start);
        return !driver.empty() && !inf.empty();
    }
}

std::string PortalDriverCommands(const PortalProbeEntry& entry)
{
    std::string driver, inf;
    if (!DriverRemoval(entry.status, driver, inf))
        return {};
    return "pnputil /enum-drivers\r\npnputil /delete-driver " + inf + " /uninstall /force\r\n";
}

std::string PortalStatusText(const PortalProbeEntry& entry)
{
    if (entry.status.empty() || entry.status == "ok")
        return {};
    std::string why = entry.status.starts_with("error: ") ? entry.status.substr(7) : entry.status;
    // "<what> (<the system's reason>)": the reason stays as the system gave it.
    auto inside = [&](const char* what) -> std::optional<std::string> {
        if (!why.starts_with(what))
            return std::nullopt;
        size_t open = why.find('(', strlen(what)), close = why.rfind(')');
        return open != std::string::npos && close != std::string::npos && close > open
                   ? why.substr(open + 1, close - open - 1)
                   : std::string();
    };
    if (why.find("udev rule") != std::string::npos)
        return Tr("Linux needs the portal's udev rule: see the README.");
    // Windows: what the driver bound to the portal means (the runtime's portal_usb.h, WindowsDriverProblem).
    if (std::string driver, inf; DriverRemoval(why, driver, inf))
    {
        // A driver a tool such as Zadig installed (libusb0, libusbK): the way back, step by step.
        std::string text = Tf("This portal is on the {} driver, which a tool such as Zadig installed and the game "
                              "can't use. To give it back to Windows:",
            driver);
        text += "\n" + std::string(Tr("1. In Device Manager, right-click the portal, choose Uninstall device, tick "
                                      "\"Attempt to remove the driver for this device\", then Uninstall."));
        text += "\n" + std::string(Tr("2. Unplug the portal and plug it in again."));
        text += "\n" + Tf("3. If it's back on {}: open a Command Prompt as administrator, run these two commands, then "
                          "plug the portal in again:",
                           driver);
        text += "\n    pnputil /enum-drivers\n    pnputil /delete-driver " + inf + " /uninstall /force";
        if (!inf.starts_with("oem") || inf == "oemNN.inf")
            text +=
                "\n" + Tf("In the first command's list, find the {} driver's oemNN.inf and put its name in the second.",
                           driver);
        return text + "\n" + Tr("Or choose WinUSB for it in Zadig: the game uses it there.");
    }
    if (why.find("not Windows' own HID driver") != std::string::npos) // runtimes before 0.9.6
        return Tr("This portal is on another driver (WinUSB, libusbK...). In Device Manager, uninstall the device and "
                  "its driver, then plug the portal in again.");
    if (why.find("which Windows does not have") != std::string::npos) // runtimes before 0.9.6
        return Tr("Xbox portals need libusb-1.0, which Windows doesn't have.");
    if (portaldriver::Offered(entry))
        return Tr("This Xbox 360 portal needs a Windows driver, set once. Windows will ask for your permission.");
    if (why.find("WinUSB, libusbK or libusb0 devices only") != std::string::npos ||
        why.find("only libusb-1.0.dll opens") != std::string::npos) // before 0.9.6
        return Tr("This Xbox portal's driver can't be used: it needs WinUSB.");
    if (why.find("WinUsb Device") != std::string::npos)
        return Tr("This Xbox 360 portal needs Windows' WinUSB driver, set once: see the README.");
    if (why.find("Windows handed the portal to no program") != std::string::npos)
        return Tr("Windows didn't hand the Xbox One portal to the game.");
    if (why.starts_with("no driver is installed"))
        return Tr("Windows has no driver for this portal.");
    if (why.find("answer within 1 s") != std::string::npos)
        return Tr("The portal didn't answer the game within 1 second.");
    if (auto reason = inside("write failed"))
        return Tf("The portal refused the game's command: {}.", *reason);
    if (auto reason = inside("read failed"))
        return Tf("Reading the portal failed: {}.", *reason);
    if (auto reason = inside("cannot open"))
        return Tf("The portal can't be opened: {}.", *reason);
    if (auto reason = inside("cannot claim interface"))
        return Tf("Another program is using the portal: {}.", *reason);
    if (why.starts_with("no portal interface"))
        return Tr("This device has no portal interface.");
    return why;
}

std::string PortalVerdict(const std::string& mode, const PortalProbeResult& result, bool& good)
{
    // Opened is not enough: a portal that opens but does not answer the game's commands (its status an error) is no
    // portal for the game. Older runtimes give no status.
    bool answered = false, opened = false;
    for (const PortalProbeEntry& entry : result.portals)
    {
        opened = opened || entry.opened;
        answered = answered || (entry.opened && (entry.status.empty() || entry.status == "ok"));
    }
    good = answered || mode == "emulated";
    if (mode == "emulated")
        return Tr("Virtual portal chosen.");
    if (answered)
        return Tr("Real portal: the game will use it.");
    if (result.portals.empty())
        return mode == "real" ? Tr("No portal found: the game will wait for one.")
                              : Tr("No portal found: using the virtual portal.");
    if (opened)
        return mode == "real" ? Tr("The portal doesn't answer: the game will wait.")
                              : Tr("The portal doesn't answer: using the virtual portal.");
    return mode == "real" ? Tr("The portal can't be opened: the game will wait.")
                          : Tr("The portal can't be opened: using the virtual portal.");
}

std::string PortalProbeText(const std::string& mode, const PortalProbeResult& result)
{
    std::string text = fmt::format("Portal test (Arkeyan Launcher {}, portal mode {})\n", LauncherVersion(), mode);
    if (!result.error.empty())
        return text + result.error + "\n";
    if (result.portals.empty())
        text += "no portal found\n";
    for (const PortalProbeEntry& entry : result.portals)
        text += PortalProbeEntryText(entry);
    for (const std::string& note : result.notes)
        text += note + "\n";
    bool good = false;
    return text + "=> " + PortalVerdict(mode, result, good) + "\n";
}

PortalProbeResult RunPortalProbe(const std::string& runtime, uint32_t timeoutMs)
{
    PortalProbeResult result;
    std::string error;
    SDL_Process* process = Spawn({ runtime, "--portal-probe" }, error);
    if (process == nullptr)
    {
        result.error = Tf("Couldn't start the game: {}", error);
        return result;
    }
    std::string output;
    bool timedOut = false;
    int code = Drain(process, [&](const char* data, size_t size) { output.append(data, size); }, timeoutMs, &timedOut);
    SDL_DestroyProcess(process);
    result = ParsePortalProbe(output);
    if (!result.ran)
        result.error = timedOut    ? Tr("The portal test took too long and was stopped.")
                       : code == 2 ? Tr("This version of the game doesn't have the portal test yet. Update the game.")
                                   : Tr("The game didn't finish the portal test.");
    return result;
}
