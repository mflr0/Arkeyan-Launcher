#pragma once

// The languages a game was given from another disc the player owns (Arkeyan-Builder's --languages): layers over the
// game's files (disc/layer.h) in <game files>/languages/:
//   base.layer          what every added language needs, under the others
//   text-<code>.layer   one language's texts, letters and pictures
//   voice-<code>.layer  one language's spoken lines and the movies' sound
//   names.json          the levels' and awards' names in each language, for the launcher
// The folder is written beside itself and renamed once whole.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

class DiscFileSystem;

namespace disc
{
    // Of what Arkeyan-Builder writes there: another one is not laid, and is made again from the disc.
    constexpr uint32_t LanguagesVersion = 1;

    std::filesystem::path LanguagesFolder(std::string_view game);

    struct AddedLanguages
    {
        std::vector<std::string> text, voice; // settings codes, sorted
        bool Any() const { return !text.empty() || !voice.empty(); }
    };
    // None when the folder is missing, damaged or another version's.
    AddedLanguages FindLanguages(const std::filesystem::path& folder);

    // Lays the languages chosen over the game's files; a code that was not added (the game's own language) changes
    // nothing. Says in the log what is in use. True when a text was laid.
    bool LayLanguages(
        DiscFileSystem& files, const std::filesystem::path& folder, const std::string& text, const std::string& voice);
}
