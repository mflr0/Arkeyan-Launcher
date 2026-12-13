#pragma once

#include "launcher/online/lobby.h"
#include "launcher/profiles.h"
#include "shared/collection/catalogue.h"
#include <filesystem>

namespace online
{
    enum class InputError
    {
        None,
        Picture,
        Figure,
        Save,
        SaveTooLarge,
        SaveTooManyFiles
    };

    struct RoomInputs
    {
        Hello hello;
        Player player;
        Settings settings;
        std::vector<SaveFile> save;
        std::vector<std::string> localFigureFiles;
        InputError error = InputError::None;
    };

    // How PLAY starts this game (the game's Online tab, `<game>.online` in launcher.ini): alone, opening a room for a
    // friend, or joining the friend's room at `address`. Kept after a session, so the same friends play again in one press.
    enum class Mode
    {
        Solo,
        Host,
        Join
    };
    struct GameOnline
    {
        Mode mode = Mode::Solo;
        uint16_t port = DefaultPort;
        bool automatic = true; // ask the router to open the port (UPnP, NAT-PMP)
        std::string address;   // Join: the host's "IP:port"
        bool crossPlatform = false; // this player allows a session with another system
        RoomSecret secret{}; // Host: the room code's secret, kept so the friend's code still works; zeros draw one
    };
    GameOnline ReadGameOnline(const LauncherConfig& config, std::string_view game);
    // A game's version as shown: "-o" after it when the game is set to play online (the game shows the same in a
    // session); nothing for an unknown version.
    inline std::string VersionLabel(const std::string& version, bool online)
    {
        return version.empty() || !online ? version : version + "-o";
    }
    void WriteGameOnline(LauncherConfig& config, std::string_view game, const GameOnline& online);

    // This PC's pace from a game log's "[perf]" lines (the median of the last twenty): its frame rate, and whether the
    // GPU held it back (the CPU waited for it a third of a frame or more). Zero fps when the log has none.
    struct PerfHint
    {
        uint8_t fps = 0;
        bool gpuBound = false;
    };
    PerfHint ReadPerfHint(std::string_view log);
    // The scale an online session starts this game at: one step down from the player's for a PC whose GPU holds it
    // under 28 FPS, else 0 (the player's own).
    int SessionScale(const PerfHint& hint, int playerScale);

    std::string RoomPlatform();
    Settings RoomSettings(const LauncherConfig& config, std::string_view game);
    RoomInputs ReadRoomInputs(const LauncherConfig& config, const profiles::Profile& profile,
        const collection::Game& game, const std::string& xexSha256, bool host, const std::string& seatsFile,
        const std::filesystem::path& saves, bool readSave = true);
}
