// Setting a variable for a test: SDL_getenv and getenv read two different environments on Windows, and the code under
// test uses both, so a variable set in one alone leaves it on the player's real paths.
#pragma once

#include <SDL3/SDL.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#ifndef _WIN32
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

inline int TestSetEnv(const char* name, const char* value)
{
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true);
#ifdef _WIN32
    return _putenv_s(name, value);
#else
    return setenv(name, value, 1);
#endif
}

inline int TestUnsetEnv(const char* name)
{
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
#ifdef _WIN32
    return _putenv_s(name, "");
#else
    return unsetenv(name);
#endif
}

// Wine (tools/ci/run.sh) refuses a few file operations Windows allows, such as removing a hard link to a running exe.
inline bool TestUnderWine()
{
#ifdef _WIN32
    static const bool wine = [] {
        SDL_SharedObject* ntdll = SDL_LoadObject("ntdll.dll");
        const bool found = ntdll != nullptr && SDL_LoadFunction(ntdll, "wine_get_version") != nullptr;
        SDL_UnloadObject(ntdll);
        return found;
    }();
    return wine;
#else
    return false;
#endif
}

// A file:// address for a path: three slashes and forward slashes on Windows ("file:///D:/a/x"), valid inside JSON too.
inline std::string TestFileUrl(const std::filesystem::path& file)
{
    std::string path = file.generic_string();
    return (path.starts_with("/") ? "file://" : "file:///") + path;
}

// A stuck child must not hold the whole run (a launcher once waited half an hour on a real pad): past its limit it gets a
// grace period to stop, then it is killed, and it counts as failed.
constexpr uint64_t TestChildLimitMs = 30 * 60000, TestChildGraceMs = 5000;

// Waits for a child, at most limitMs; true when it ended by itself. SDL_KillProcess forced: SIGKILL, TerminateProcess.
inline bool TestWaitChild(SDL_Process* process, uint64_t limitMs = TestChildLimitMs, int* code = nullptr)
{
    int exitCode = -1;
    bool ended = false;
    for (uint64_t start = SDL_GetTicks();
        !(ended = SDL_WaitProcess(process, false, &exitCode)) && SDL_GetTicks() - start < limitMs;)
        SDL_Delay(20);
    if (!ended)
    {
        fprintf(stderr, "test child: past its %llu s limit, killed\n", (unsigned long long)(limitMs / 1000));
        SDL_KillProcess(process, false);
        bool stopped = false;
        for (uint64_t start = SDL_GetTicks();
            !(stopped = SDL_WaitProcess(process, false, &exitCode)) && SDL_GetTicks() - start < TestChildGraceMs;)
            SDL_Delay(20);
        if (!stopped)
        {
            SDL_KillProcess(process, true);
            SDL_WaitProcess(process, true, &exitCode);
        }
    }
    if (code != nullptr)
        *code = exitCode;
    return ended;
}

// std::system with a time limit: true when the command exits 0 within limitMs. The shell and what it starts share one
// process group, killed together, so a launcher behind `env` or a redirection is killed too.
inline bool TestRunShell(const std::string& command, uint64_t limitMs = TestChildLimitMs)
{
#ifdef _WIN32
    (void)
        limitMs; // shortcut: no limit on Windows, whose callers' commands are POSIX shell ones; a job object if one runs there
    return std::system(command.c_str()) == 0;
#else
    const pid_t pid = fork();
    if (pid == 0)
    {
        setpgid(0, 0);
        execl("/bin/sh", "sh", "-c", command.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    if (pid < 0)
        return false;
    setpgid(pid, pid); // whichever of the two runs first
    int status = 0;
    pid_t done = 0;
    for (uint64_t start = SDL_GetTicks();
        (done = waitpid(pid, &status, WNOHANG)) == 0 && SDL_GetTicks() - start < limitMs;)
        SDL_Delay(20);
    if (done != 0)
        return done == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    fprintf(stderr, "test child: past its %llu s limit, killed\n", (unsigned long long)(limitMs / 1000));
    kill(-pid, SIGTERM);
    for (uint64_t start = SDL_GetTicks();
        (done = waitpid(pid, &status, WNOHANG)) == 0 && SDL_GetTicks() - start < TestChildGraceMs;)
        SDL_Delay(20);
    kill(-pid, SIGKILL); // the group: what the shell started may outlive it
    if (done == 0)
        waitpid(pid, &status, 0);
    return false;
#endif
}
