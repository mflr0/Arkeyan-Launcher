// See cafe_texture.h. Where each block is stored: wiiu/surface/surface.h, checked on every texture of the game.
#include "cafe_texture.h"
#include "wiiu/surface/surface.h"
#include <algorithm>

namespace art
{
    namespace
    {
        struct Known
        {
            uint32_t hash, surfaceFormat; // of "dxt1_tile_cafe"; GX2's number
            TextureFormat format;
        };
        constexpr Known Formats[] = {
            { 0x61455AC9, 0x31, TextureFormat::Dxt1 },
            { 0x98CB2A65, 0x33, TextureFormat::Dxt5 },
            { 0x5C2181A0, 0x1A, TextureFormat::Argb8 }, // r8g8b8a8_tile_cafe
        };
    }

    bool ReadCafeRows(
        uint32_t format, uint32_t width, uint32_t height, const std::vector<uint8_t>& pixels, CafeRows& out)
    {
        using namespace wiiu::surface;
        const Known* known = std::find_if(
            std::begin(Formats), std::end(Formats), [&](const Known& entry) { return entry.hash == format; });
        if (known == std::end(Formats) || width == 0 || height == 0 || width > 8192 || height > 8192)
            return false;
        Surface surface{};
        surface.dim = Dim2D;
        surface.width = width;
        surface.height = height;
        surface.depth = surface.mipLevels = 1;
        surface.format = known->surfaceFormat;
        surface.use = UseTexture;
        // The engine keeps micro tiles when they are smaller.
        Surface micro = surface;
        micro.tileMode = Tile1DThin;
        Calculate(surface);
        Calculate(micro);
        if (micro.imageSize < surface.imageSize)
            surface = micro;
        const Level level = LevelLayout(surface, 0);
        if (pixels.size() < surface.imageSize || level.bytes > surface.imageSize)
            return false;
        out = { known->format, level.width, level.height, level.elementBytes,
            std::vector<uint8_t>(size_t(level.width) * level.height * level.elementBytes) };
        Untile(level, 0, pixels.data(), out.data.data(), size_t(level.width) * level.elementBytes);
        return true;
    }

    bool DecodeCafeTexture(
        uint32_t format, uint32_t width, uint32_t height, const std::vector<uint8_t>& pixels, Image& out)
    {
        CafeRows rows;
        if (!ReadCafeRows(format, width, height, pixels, rows))
            return false;
        out = { width, height, std::vector<uint32_t>(size_t(width) * height) };
        const uint32_t side = rows.format == TextureFormat::Argb8 ? 1 : 4;
        for (uint32_t y = 0; y < rows.height; y++)
            for (uint32_t x = 0; x < rows.width; x++)
            {
                const uint8_t* element = &rows.data[(size_t(y) * rows.width + x) * rows.elementBytes];
                uint32_t texels[16] = {};
                if (side == 1)
                    texels[0] = element[0] | element[1] << 8 | element[2] << 16 | uint32_t(element[3]) << 24;
                else
                    DecodeBlock(element, rows.format, texels);
                for (uint32_t row = 0; row < side && y * side + row < height; row++)
                    for (uint32_t column = 0; column < side && x * side + column < width; column++)
                        out.rgba[size_t(y * side + row) * width + x * side + column] = texels[row * side + column];
            }
        return true;
    }
}
