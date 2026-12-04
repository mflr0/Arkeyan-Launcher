#pragma once

// A file the kit's Arkeyan-Builder decodes from the player's own disc for the launcher, which has no reader for it: the
// menu theme (game_music.h), a Wii game's logo (assets/launcher_assets.h).
#include <filesystem>
#include <string>

namespace kitextract
{
    // Makes `file` with `builder --iso <image> <option> <file>` if it is missing or was made by another kit build: `key`
    // names the build, remembered in <file>.kit (its extension replaced). A kit that cannot (an older one, a disc without
    // it) is remembered by `key` in <file>.none, so it is asked once, not at every start. `valid` checks what the builder
    // wrote; a failed refresh keeps the file there. True when the file exists afterwards. Blocks (~1 s): run it on the
    // disc check's thread.
    bool Extract(const std::filesystem::path& file, const char* option, const std::string& image,
        const std::filesystem::path& builder, const std::string& key, bool (*valid)(const std::filesystem::path&));
}
