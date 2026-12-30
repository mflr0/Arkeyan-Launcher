// The threads a build keeps while a game runs beside it (GameInstaller::MakeRoom), read back from the system.
#include "launcher/game_install.h"
#include "test_env.h"
#include <SDL3/SDL.h>
#include <bit>
#include <cstdio>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace
{
    int ThreadsOf([[maybe_unused]] uint32_t pid)
    {
#if defined(_WIN32)
        DWORD_PTR threads = 0, all = 0;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        GetProcessAffinityMask(process, &threads, &all);
        CloseHandle(process);
        return std::popcount(uint64_t(threads));
#elif defined(__linux__)
        cpu_set_t threads;
        return sched_getaffinity(int(pid), sizeof(threads), &threads) == 0 ? CPU_COUNT(&threads) : 0;
#else
        return -1; // macOS gives no such choice
#endif
    }
}

int BuildRoomChecks(const std::filesystem::path& scratch)
{
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY", "0.2", true);
    GameInstaller build;
    build.Start(
        FindInstallKit({ { "launcher", { { "kit", LAUNCHER_FAKE_KIT } } } }), "synthetic.iso", scratch / "room");
    const int all = ThreadsOf(build.ProcessId());
    build.MakeRoom(true);
    const int beside = ThreadsOf(build.ProcessId());
    build.MakeRoom(false);
    const int after = ThreadsOf(build.ProcessId());
    const bool running = build.Running();
    build.Cancel();
    while (build.Running())
        SDL_Delay(20);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FAKE_ARKEYAN_BUILDER_DELAY");
    // Wine accepts a job's affinity and leaves its processes on every thread (TestUnderWine).
    const bool held = TestUnderWine() || beside == all - ThreadsKeptForGame(all);
    const bool ok = running && (all < 0 || (all > 0 && held && after == all));
    printf("%s: a build has %d threads, %d beside a game, then %d\n", ok ? "Room" : "FAIL room", all, beside, after);
    return ok ? 0 : 1;
}
