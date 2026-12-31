#include "launcher/launcher_log.h"
#include "shared/log_text.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>

namespace launcherlog
{
    namespace
    {
        std::mutex g_mutex;
        FILE* g_file = nullptr;
        SDL_LogOutputFunction g_previous = nullptr;
        void* g_previousData = nullptr;

        // SDL calls it holding its log lock, and it takes g_mutex: so SDL's log calls are never made holding g_mutex.
        void Output(void*, int category, SDL_LogPriority priority, const char* text)
        {
            const std::string hidden = logtext::HideAddresses(text); // players share this file
            const char* const message = hidden.c_str();
            SDL_LogOutputFunction previous = nullptr;
            void* previousData = nullptr;
            {
                std::lock_guard lock(g_mutex);
                previous = g_previous;
                previousData = g_previousData;
                if (g_file != nullptr)
                {
                    const std::time_t now = std::time(nullptr);
                    std::tm local{};
#if defined(_WIN32)
                    localtime_s(&local, &now);
#else
                    localtime_r(&now, &local);
#endif
                    char stamp[16];
                    std::strftime(stamp, sizeof stamp, "%H:%M:%S", &local);
                    std::fprintf(g_file, "%s %s\n", stamp, message);
                    std::fflush(g_file); // a crash or a killed launcher keeps every line before it
                }
            }
            if (previous != nullptr)
                previous(previousData, category, priority, message);
        }
    }

    void Start(const std::filesystem::path& folder)
    {
        std::unique_lock lock(g_mutex);
        // Closed before the rename: Windows does not rename a file that is open.
        if (g_file != nullptr)
            std::fclose(g_file);
        g_file = nullptr;
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::filesystem::rename(folder / "launcher.log", folder / "launcher.prev.log", error);
#if defined(_WIN32)
        g_file = _wfopen((folder / "launcher.log").c_str(), L"w");
#else
        g_file = std::fopen((folder / "launcher.log").c_str(), "w");
#endif
        lock.unlock();
        SDL_LogOutputFunction current = nullptr;
        void* currentData = nullptr;
        SDL_GetLogOutputFunction(&current, &currentData);
        if (current != Output)
        {
            lock.lock();
            g_previous = current;
            g_previousData = currentData;
            lock.unlock();
        }
        SDL_SetLogOutputFunction(Output, nullptr);
    }

    std::string LastOnline(const std::filesystem::path& folder)
    {
        for (const char* name : { "launcher.log", "launcher.prev.log" })
        {
            std::ifstream file(folder / name, std::ios::binary);
            std::string found;
            bool any = false;
            for (std::string line; std::getline(file, line);)
            {
                const size_t tag = line.find("[online] ");
                if (tag == std::string::npos || tag > 9) // after the time
                    continue;
                if (line.compare(tag + 9, 9, "attempt: ") == 0)
                {
                    found.clear();
                    any = true;
                }
                found += line + "\n";
            }
            if (any)
                return logtext::CutMiddle(found, 16 * 1024);
        }
        return {};
    }

    void Stop()
    {
        std::unique_lock lock(g_mutex);
        const SDL_LogOutputFunction previous = g_previous;
        void* const previousData = g_previousData;
        lock.unlock();
        if (previous != nullptr)
            SDL_SetLogOutputFunction(previous, previousData);
        lock.lock();
        g_previous = nullptr;
        g_previousData = nullptr;
        if (g_file != nullptr)
            std::fclose(g_file);
        g_file = nullptr;
    }
}
