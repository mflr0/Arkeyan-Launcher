#pragma once

// Wii U (Cafe) texture pixels to RGBA, for the art read from the player's own game folders: the largest level of a 2D
// texture as the Alchemy engine stores it. Shared with Arkeyan Launcher: no runtime dependency.
#include "xenos_texture.h"

namespace art
{
    // The largest level as the GPU reads it: rows of 4x4 blocks (DXT1, DXT5) or of texels (Argb8: bytes R, G, B, A), untiled,
    // without padding. `width` and `height` are in blocks or texels.
    struct CafeRows
    {
        TextureFormat format;
        uint32_t width = 0, height = 0, elementBytes = 0;
        std::vector<uint8_t> data;
    };

    // `format`: the engine's format name, hashed (alchemy_archive.h, IgzFile::Picture). False for a format of another
    // console, and when the pixels are too short.
    bool ReadCafeRows(
        uint32_t format, uint32_t width, uint32_t height, const std::vector<uint8_t>& pixels, CafeRows& out);
    bool DecodeCafeTexture(
        uint32_t format, uint32_t width, uint32_t height, const std::vector<uint8_t>& pixels, Image& out);
}
