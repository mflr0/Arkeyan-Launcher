#pragma once
#include <filesystem>
#include <string>

// The launcher's own messages (SDL_Log: the room's [online] lines, the updater's) in <logs>/launcher.log, the run before
// in launcher.prev.log (docs/support.md). A Windows app has no console: without the file, a player could not send them.
namespace launcherlog
{
    void Start(const std::filesystem::path& folder);
    // Back to SDL's own output, the file closed (tests).
    void Stop();
    // The room's [online] lines of the last time a room was opened or joined, from launcher.log or, when it has none,
    // from launcher.prev.log; empty when neither has. For a report: a game that never started has no log of its own.
    std::string LastOnline(const std::filesystem::path& folder);
}
