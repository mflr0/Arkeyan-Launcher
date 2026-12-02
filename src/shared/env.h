#pragma once
#include <array>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

// Environment variables of the games, the builder and the launcher. The current name is read first, then its older
// spellings, so every variable of earlier versions keeps working (test runs and scripts included):
//   "ARKEYAN_X"          then "SKY_X", then "SSA_X"                                   (games, runtime, Arkeyan-Builder)
//   "ARKEYAN_LAUNCHER_X" then "SKY_LAUNCHER_X", then "SKYLAUNCHER_X", then "SSA_LAUNCHER_X"                (launcher)
// Any of our spellings may be asked for: "SKY_X" reads "ARKEYAN_X" first too. A variable that is set, even to an empty
// text, wins over the older names. Names of others (SDL_*, PATH) and of one disc (SSA_ISO, GIANTS_ISO, ...) are read
// as they are. The same file is in the launcher's src/shared/ (tools/sync_launcher.sh).
namespace arkeyanenv
{
    // The variables whose tail changed with the ARKEYAN_ prefix: current name, name before it.
    inline constexpr std::pair<std::string_view, std::string_view> Renamed[] = {
        { "ARKEYAN_DATA", "SKYLANDERS_DATA" },
        { "ARKEYAN_NETPLAY_TRACE_FILE", "SKY_NETPLAY_TRACE" }, // ARKEYAN_NETPLAY_TRACE is the CMake option
    };

    // Every spelling of a variable, the current one first, then the older ones in reading order ("" past the last).
    using Names = std::array<std::string, 4>;

    inline Names AllNames(std::string_view name)
    {
        constexpr std::string_view Current = "ARKEYAN_", Sky = "SKY_", Launcher = "SKY_LAUNCHER_";
        std::string sky; // the name before ARKEYAN_
        std::string current;
        for (const auto& [now, before] : Renamed)
            if (name == now || name == before)
            {
                current = now;
                sky = before;
            }
        if (current.empty() && name.starts_with(Current))
        {
            current = name;
            sky = std::string(Sky) + std::string(name.substr(Current.size()));
        }
        else if (current.empty() && name.starts_with(Sky))
        {
            current = std::string(Current) + std::string(name.substr(Sky.size()));
            sky = name;
        }
        if (current.empty())
            return { std::string(name) };

        Names names{ current, sky };
        const std::string_view older = sky;
        if (older.starts_with(Launcher))
        {
            names[2] = "SKYLAUNCHER_" + std::string(older.substr(Launcher.size()));
            names[3] = "SSA_LAUNCHER_" + std::string(older.substr(Launcher.size()));
        }
        else if (older.starts_with(Sky))
            names[2] = "SSA_" + std::string(older.substr(Sky.size()));
        return names;
    }

    // The value through any lookup (getenv, a test's table, ...): it takes a name and returns its text or nullptr.
    template <typename Lookup>
    inline const char* Get(const char* name, const Lookup& lookup)
    {
        for (const std::string& spelling : AllNames(name))
            if (!spelling.empty())
                if (const char* value = lookup(spelling.c_str()))
                    return value;
        return nullptr;
    }

    inline const char* Get(const char* name)
    {
        // The variables are set only before the game's threads start (host/collection/datadir.cpp, gpu/selftest.cpp).
        return Get(name, [](const char* variable) { return std::getenv(variable); }); // NOLINT(concurrency-mt-unsafe)
    }
}
