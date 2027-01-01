#pragma once

// Re-exec the test binary in this mode to exercise process ownership without a game or a compiler at test time.
#include "shared/collection/save_backup.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <cstring>
#include <string>
#if defined(_WIN32)
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace fake_game
{
#if !defined(_WIN32)
    inline volatile std::sig_atomic_t quit = 0;
    inline void Terminate(int) { quit = 1; }
#endif
    inline int Run()
    {
        const char* mode = std::getenv("ARKEYAN_FAKE_GAME_MODE");
        const bool stubborn = mode != nullptr && std::strcmp(mode, "stubborn") == 0;
        // A game whose Direct3D 12 shows nothing: it exits with the restart code at every start, and writes what it was
        // started with (<ready>.<n>: ARKEYAN_LAUNCHER_RESTARTS and ARKEYAN_GPU_BACKEND, then ARKEYAN_LAUNCHER_EXE on its own
        // line), so the check sees one restart only.
        // A crash: the game's marker written, then left behind.
        if (mode != nullptr && std::strcmp(mode, "crash") == 0)
        {
            savebackup::SetGameRunning(true, std::getenv("ARKEYAN_FAKE_GAME_SAVES"));
            return 1;
        }
        if (mode != nullptr && std::strcmp(mode, "gpu-restart") == 0)
        {
            const char* ready = std::getenv("ARKEYAN_FAKE_GAME_READY");
            const char* restarts = std::getenv("ARKEYAN_LAUNCHER_RESTARTS");
            const char* backend = std::getenv("ARKEYAN_GPU_BACKEND");
            const char* launcher = std::getenv("ARKEYAN_LAUNCHER_EXE");
            for (int n = 1; ready != nullptr && n < 10; n++)
            {
                const std::string file = std::string(ready) + "." + std::to_string(n);
                if (std::ifstream(file))
                    continue;
                std::ofstream(file) << (restarts != nullptr ? restarts : "-") << ' '
                                    << (backend != nullptr ? backend : "-") << '\n'
                                    << (launcher != nullptr ? launcher : "-");
                break;
            }
            return 75;
        }
#if defined(_WIN32)
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"LauncherSessionCheck";
        type.lpfnWndProc = [](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
            if (message == WM_CLOSE)
            {
                const char* mode = std::getenv("ARKEYAN_FAKE_GAME_MODE");
                if (mode == nullptr || std::strcmp(mode, "stubborn") != 0)
                    PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(window, message, w, l);
        };
        RegisterClassW(&type);
        HWND window = CreateWindowW(type.lpszClassName, L"Session check", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr,
            nullptr, type.hInstance, nullptr);
        if (window == nullptr)
            return 2;
        const unsigned long pid = GetCurrentProcessId();
#else
        std::signal(SIGTERM, stubborn ? SIG_IGN : Terminate);
        const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
        std::printf("fake game running\n");
        std::fflush(stdout);
        if (const char* ready = std::getenv("ARKEYAN_FAKE_GAME_READY"))
            std::ofstream(ready) << pid;
        bool ended = false;
        for (uint64_t start = SDL_GetTicks(); SDL_GetTicks() - start < 15000 && !ended; SDL_Delay(10))
        {
#if defined(_WIN32)
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                    ended = true;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
#else
            ended = quit != 0;
#endif
        }
#if defined(_WIN32)
        DestroyWindow(window);
#endif
        if (!ended)
            return 4;
        if (mode != nullptr && std::strcmp(mode, "slow-close") == 0)
            SDL_Delay(1000);
        if (const char* ready = std::getenv("ARKEYAN_FAKE_GAME_READY"))
            std::ofstream(std::string(ready) + ".closed") << pid;
        return 0;
    }
}
