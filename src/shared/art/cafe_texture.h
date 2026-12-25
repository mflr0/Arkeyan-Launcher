#pragma once

// Wii U (Cafe) texture pixels to RGBA, for the art read from the player's own game folders: the largest level of a 2D
// texture as the Alchemy engine stores it. Shared with Arkeyan Launcher: no runtime dependency.
#include "xenos_texture.h"

namespace art
{
    // `format`: the engine's format name, hashed (alchemy_archive.h, IgzFile::Picture). False for a format of another
    // console, and when the pixels are too short.
    bool DecodeCafeTexture(
        uint32_t format, uint32_t width, uint32_t height, const std::vector<uint8_t>& pixels, Image& out);
}
