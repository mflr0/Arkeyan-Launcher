#pragma once

// macOS compiles a game's shaders when it is installed and forgets them at each macOS update or when the game moves
// (docs/install.md, "Shaders on macOS"). The launcher then has each game compile them again (`<game> --prepare-shaders`), one after the other, without
// a window: a game started before its turn would do it itself, with the player waiting in front of it.
#include "launcher/launcher.h"
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Process;

// The version of macOS its compiled shaders are kept for ("26B123"); empty on another system.
std::string SystemBuild();
// The programs of the installed games whose shaders were compiled under another macOS than `systemBuild`
// ([install.<sha256>] macos=, written at the install). None without the record: a build older than this needs nothing.
std::vector<std::string> GamesToPrepare(const LauncherConfig& config, const std::string& systemBuild);
void RecordPrepared(LauncherConfig& config, const std::string& runtime, const std::string& systemBuild);
// How far the game's last whole "Progress <done> <total>" line says it is, 0 to 100.
int PreparedPercent(std::string_view output);

class ShaderPreparation
{
public:
    // A game that says nothing new for this long is given up: PLAY must not wait for ever.
    static constexpr uint64_t StallMs = 180000;
    ShaderPreparation() = default;
    ~ShaderPreparation() { Stop(); }
    ShaderPreparation(const ShaderPreparation&) = delete;
    ShaderPreparation& operator=(const ShaderPreparation&) = delete;

    void Add(const std::vector<std::string>& runtimes);
    bool Pending(const std::string& runtime) const;
    int Percent(const std::string& runtime) const; // 0 before its turn
    // PLAY: this one before the others. What another one compiled so far stays.
    void First(const std::string& runtime);
    // Starts the next one, and returns the one that ended, prepared or not. `hold`: a game runs or is being built, which
    // needs the processor: nothing is prepared meanwhile.
    std::optional<std::string> Poll(bool hold, uint64_t nowMs);

private:
    void Stop();
    std::deque<std::string> m_waiting; // the one being prepared is the first
    SDL_Process* m_process = nullptr;
    std::string m_output;
    uint64_t m_heardMs = 0;
};
