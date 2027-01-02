#pragma once

// Real child processes for lifecycle checks; deterministic window callbacks for headless PID routing checks.
inline void GameControlChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    const fs::path root = scratch / "game-control";
    fs::create_directories(root / "logs");
    SDL_SetEnvironmentVariable(
        SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_LOG_DIR", (root / "logs").string().c_str(), true);
    fs::path runtime = fs::path(SDL_GetBasePath()) / "ArkeyanLauncherTest";
#if defined(_WIN32)
    runtime += ".exe";
#endif
    auto launch = [&](const char* name, const char* mode) {
        return GameLaunch{ runtime.string(),
            { { "ARKEYAN_FAKE_GAME_MODE", mode }, { "ARKEYAN_FAKE_GAME_READY", (root / name).string() } }, {}, {},
            "v1.2.3" };
    };
    auto ready = [&](const char* name, GameSession& session) {
        uint32_t pid = 0;
        const uint64_t start = SDL_GetTicks();
        while (SDL_GetTicks() - start < 5000)
        {
            std::ifstream(root / name) >> pid;
            if (pid != 0)
                break;
            SDL_Delay(10);
        }
        SHELL_EXPECT(pid != 0 && pid == session.Pid());
    };
    auto waitEnd = [](GameSession& session) {
        for (uint64_t start = SDL_GetTicks(); SDL_GetTicks() - start < 8000; SDL_Delay(10))
            if (auto ended = session.Poll(SDL_GetTicks()))
                return ended;
        return std::optional<GameSession::Ended>();
    };
    bool available = true;
    uint32_t queried = 0, shown = 0;
    GameSession::WindowControl windows;
    windows.available = [&](uint32_t pid) {
        queried = pid;
        return available;
    };
    windows.show = [&](uint32_t pid) {
        shown = pid;
        return true;
    };
    GameSession session({ "ssa" }, [](const std::string&) { return false; }, windows);
    GameSession other({ "ssa" }, [](const std::string&) { return false; });
    std::string error;
    // Copy game log, on the offscreen driver's own clipboard, never the desktop's.
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE);
    SDL_InitSubSystem(SDL_INIT_VIDEO);
    const char* driver = SDL_GetCurrentVideoDriver();
    const bool offscreen = driver != nullptr && std::string_view(driver) == "offscreen";
    SHELL_EXPECT(offscreen);
    auto clipboard = [] {
        char* text = SDL_GetClipboardText();
        std::string copy = text != nullptr ? text : "";
        SDL_free(text);
        return copy;
    };
    if (offscreen)
        SHELL_EXPECT(SDL_SetClipboardText("before") && !CopyGameLog() && clipboard() == "before"); // no log yet
    SHELL_EXPECT(!session.Stop(SDL_GetTicks()) && !session.CanShow() && !session.Show() && session.Pid() == 0);
    SHELL_EXPECT(session.Start("ssa", launch("first", "clean"), "--fake-game", error));
    ready("first", session);
    const uint32_t first = session.Pid();
    SHELL_EXPECT(session.Ours() && session.Running() == "ssa");
    // The log is read while the game runs (on Windows its writer has to share it).
    SHELL_EXPECT(ReadLogTail(root / "logs" / CaptureLogName).find("fake game running") != std::string::npos);
    SHELL_EXPECT(GameLogText().find("\nKit: v1.2.3\n") != std::string::npos);
    if (offscreen)
        SHELL_EXPECT(CopyGameLog() && clipboard().find("fake game running") != std::string::npos);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    // Another instance of the exact same executable must survive both clean and forced stops.
    SHELL_EXPECT(other.Start("ssa", launch("other", "clean"), "--fake-game", error));
    ready("other", other);
    SHELL_EXPECT(other.Pid() != first);
    SHELL_EXPECT(!other.CanShow() && !other.Show()); // the native backend has no visible window for this fake process
    SHELL_EXPECT(session.CanShow() && queried == first && session.Show() && shown == first);
    available = false;
    shown = 0;
    SHELL_EXPECT(!session.CanShow() && !session.Show() && shown == 0);
    available = true;
    SHELL_EXPECT(session.Stop(SDL_GetTicks()) && session.Stopping() && !session.CanShow() && !session.Show());
    SHELL_EXPECT(session.Stop(SDL_GetTicks()));
    auto ended = waitEnd(session);
    SHELL_EXPECT(ended && ended->stopped && ended->ours && ended->exitCode == 0 && ended->game == "ssa");
    SHELL_EXPECT(fs::exists(root / "first.closed"));
    SHELL_EXPECT(session.Running().empty() && !session.Ours() && !session.Stopping() && session.Pid() == 0);
    SHELL_EXPECT(!session.Stop(SDL_GetTicks()) && !session.Show());
    SHELL_EXPECT(!other.Poll(SDL_GetTicks()) && other.Ours() && !fs::exists(root / "other.closed"));

    SHELL_EXPECT(session.Start("ssa", launch("stubborn", "stubborn"), "--fake-game", error));
    ready("stubborn", session);
    const uint64_t stopAt = SDL_GetTicks();
    SHELL_EXPECT(session.Stop(stopAt));
    SDL_Delay(100);
    SHELL_EXPECT(!session.Poll(stopAt + GameSession::StopTimeoutMs - 1) && session.Ours());
    SHELL_EXPECT(!fs::exists(root / "stubborn.closed"));
    SHELL_EXPECT(session.Stop(stopAt + GameSession::StopTimeoutMs - 1));
    session.Poll(stopAt + GameSession::StopTimeoutMs); // the repeated press did not reset the deadline
    ended = waitEnd(session);
    SHELL_EXPECT(ended && ended->stopped && ended->exitCode != 0 && session.Running().empty());
    SHELL_EXPECT(!fs::exists(root / "stubborn.closed") && !other.Poll(SDL_GetTicks()) && other.Ours());
    SHELL_EXPECT(other.Stop(SDL_GetTicks()));
    ended = waitEnd(other);
    SHELL_EXPECT(ended && ended->stopped && ended->exitCode == 0 && fs::exists(root / "other.closed"));

    // Direct3D 12 showed nothing (GameRestartExitCode): started again once, with Vulkan; a second such exit ends it.
    SHELL_EXPECT(session.Start("ssa", launch("gpu", "gpu-restart"), "--fake-game", error));
    ended = waitEnd(session);
    SHELL_EXPECT(ended && ended->restarted && ended->ours && ended->exitCode == GameRestartExitCode && !ended->stopped);
    SHELL_EXPECT(session.Running() == "ssa" && session.Ours());
    ended = waitEnd(session);
    SHELL_EXPECT(ended && !ended->restarted && ended->exitCode == GameRestartExitCode && session.Running().empty());
    auto started = [&](int n) {
        std::string restarts, backend;
        std::ifstream(root / ("gpu." + std::to_string(n))) >> restarts >> backend;
        return restarts + " " + backend;
    };
    SHELL_EXPECT(started(1) == "1 -" && started(2) == "1 vulkan" && !fs::exists(root / "gpu.3"));
#if defined(_WIN32)
    // The game can ask this launcher for the portal's setup.
    std::string line, launcher;
    std::ifstream gpu(root / "gpu.1");
    std::getline(std::getline(gpu, line), launcher);
    SHELL_EXPECT(!launcher.empty() && launcher == datadir::Text(SelfExecutable()));
#endif

    // A crash leaves the marker; the launcher that saw its game end removes it (Windows reuses process numbers).
    const fs::path saves = FoldersOf("ssa").saves;
    const fs::path lock = savebackup::BackupRoot(saves) / "game.lock";
    GameLaunch crash = launch("crash", "crash");
    crash.variables.emplace_back("ARKEYAN_FAKE_GAME_SAVES", saves.string());
    SHELL_EXPECT(!saves.empty() && session.Start("ssa", crash, "--fake-game", error));
    ended = waitEnd(session);
    SHELL_EXPECT(ended && ended->exitCode == 1 && !ended->stopped && !fs::exists(lock));

    GameSession marked({ "ssa" }, [](const std::string&) { return true; }, windows);
    marked.Poll(SDL_GetTicks());
    queried = shown = 0;
    SHELL_EXPECT(marked.Running() == "ssa" && !marked.Ours() && marked.Pid() == 0);
    SHELL_EXPECT(!marked.Stop(SDL_GetTicks()) && !marked.Show() && !marked.CanShow() && queried == 0 && shown == 0);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "ARKEYAN_LAUNCHER_LOG_DIR");
    printf("Game controls: clean stop, timeout, same-executable PID isolation, window capability and activation "
           "routing, the one restart with Vulkan checked\n");
}
