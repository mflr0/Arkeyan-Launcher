#pragma once

// Export and import of the saves (docs/install.md, "Export and import saves"): one zip for one game or for every game of the
// active profile. Inside: arkeyan-saves.ini (format, the profile's Xbox id, the games), then per game <id>/saves/** (its saves
// folder; Racing's NAND is in it), <id>/achievements.txt and <id>/playtime.txt. An import makes a game's saves exactly the
// file's, after savebackup::ImportSaves keeps the current ones as a backup.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace savetransfer
{
    // A game's saves folder and its progress files' folder (FoldersOf).
    struct GameSaves
    {
        std::string id;
        std::filesystem::path saves, progress;
    };
    GameSaves Of(std::string_view id);
    // Every game of the catalogue, for the active profile.
    std::vector<GameSaves> All();
    // A save or a progress file to export.
    bool HasSaves(const GameSaves& game);

    // Writes the games that have something into `zip` (replaced atomically). "" when done, else what went wrong, translated.
    // Refused while one of them runs.
    std::string Export(const std::vector<GameSaves>& games, const std::filesystem::path& zip, const std::string& xuid);

    struct Opened
    {
        std::string error; // translated; "" when the file was read
        std::string xuid;  // the profile it was exported from
        std::vector<std::string> games;
        std::filesystem::path folder; // unpacked: <folder>/<id>/...
    };
    // Unpacks a saves file into `scratch` (emptied first): only regular files of known games, nothing outside it, at most
    // MaxBytes in all.
    Opened Open(const std::filesystem::path& zip, const std::filesystem::path& scratch);
    constexpr std::uint64_t MaxBytes = 512ull << 20;

    // Imports the games of `opened` that are among `games`; `done` gets their ids. All refused when one of them runs. ""
    // when done, else what went wrong, translated (the games before it are imported, each with its backup).
    std::string Import(const Opened& opened, const std::vector<GameSaves>& games, std::vector<std::string>& done);
}
