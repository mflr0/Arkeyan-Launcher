#pragma once

// [Wii] The .pkz packages of the Goliath engine: a tree of chunks (a 16-byte header: type, version, flags, 0, size)
// whose resources carry a name, and whose index gives each texture's size and format. Its textures are GX data
// (wii/gx_texture.h): CMPR, or CMPR then an I8 alpha. Read for a Wii game's logo, scenes and portraits
// (docs/runtime/host/game_art.md).
#include "xenos_texture.h"
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace art
{
    // The texture `name` of a package ("ICON_GameTitle_DA"); false when the package has none or its format is not
    // known here.
    bool PkzPicture(const std::vector<uint8_t>& package, std::string_view name, Image& out);
    // Every texture of a package whose name `wanted` accepts, read in one pass and handed to `found` (Racing's portraits:
    // a few hundred of a 100 MB package). Those of an unknown format are left out.
    void PkzPictures(const std::vector<uint8_t>& package, const std::function<bool(std::string_view)>& wanted,
        const std::function<void(const std::string&, const Image&)>& found);
}
