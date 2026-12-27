// Tiled memory to rows and back (surface.h). A micro tile is copied in runs of up to 16 bytes whose places are found once
// a level; the pipe and the bank are found once a micro tile.
#include "wiiu/surface/surface.h"
#include "wiiu/surface/tile_mode.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace wiiu::surface
{
    namespace
    {
        constexpr uint32_t Bit(uint32_t value, uint32_t bit) { return value >> bit & 1; }

        // Where the texel (x, y, z) of a micro tile is in it, in elements.
        uint32_t ElementIndex(uint32_t x, uint32_t y, uint32_t z, uint32_t bytes, uint32_t thickness, bool depth)
        {
            const uint32_t x0 = Bit(x, 0), x1 = Bit(x, 1), x2 = Bit(x, 2);
            const uint32_t y0 = Bit(y, 0), y1 = Bit(y, 1), y2 = Bit(y, 2);
            const uint32_t z0 = Bit(z, 0), z1 = Bit(z, 1);
            auto pack = [](std::initializer_list<uint32_t> bits) {
                uint32_t value = 0, shift = 0;
                for (uint32_t bit : bits)
                    value |= bit << shift++;
                return value;
            };
            if (thickness > 1)
            {
                if (bytes <= 2)
                    return pack({ x0, y0, x1, y1, z0, z1, x2, y2 });
                if (bytes == 4)
                    return pack({ x0, y0, x1, z0, y1, z1, x2, y2 });
                return pack({ x0, y0, z0, x1, y1, z1, x2, y2 });
            }
            if (depth)
                return pack({ x0, y0, x1, y1, x2, y2 });
            switch (bytes)
            {
            case 1: return pack({ x0, x1, x2, y1, y0, y2 });
            case 2: return pack({ x0, x1, x2, y0, y1, y2 });
            case 8: return pack({ x0, y0, x1, x2, y1, y2 });
            case 16: return pack({ y0, x0, x1, x2, y1, y2 });
            default: return pack({ x0, x1, y0, x2, y1, y2 });
            }
        }

        struct Runs
        {
            uint32_t bytes; // of a run
            uint32_t count; // runs in a row of 8 elements
            uint32_t offset[8][8]; // [row][run], from the micro tile's start
        };

        Runs FindRuns(const Level& level, uint32_t z, uint32_t thickness, bool macro)
        {
            uint32_t places[8][8];
            uint32_t elements = 8;
            for (uint32_t y = 0; y < 8; y++)
                for (uint32_t x = 0; x < 8; x++)
                {
                    places[y][x] =
                        ElementIndex(x, y, z, level.elementBytes, thickness, level.depthOrder) * level.elementBytes;
                    while (places[y][x] != places[y][x / elements * elements] + x % elements * level.elementBytes)
                        elements /= 2;
                }
            while (elements * level.elementBytes > 16)
                elements /= 2;
            Runs runs{ elements * level.elementBytes, 8 / elements, {} };
            for (uint32_t y = 0; y < 8; y++)
                for (uint32_t run = 0; run < runs.count; run++)
                {
                    // A micro tile larger than the interleave goes on in the same pipe and bank, one turn of them later.
                    const uint32_t place = places[y][run * elements];
                    runs.offset[y][run] =
                        macro ? place % PipeInterleave + place / PipeInterleave * PipeInterleave * Pipes * Banks
                              : place;
                }
            return runs;
        }

        template <bool ToRows>
        using Stored = std::conditional_t<ToRows, const uint8_t*, uint8_t*>;
        template <bool ToRows>
        using Rows = std::conditional_t<ToRows, uint8_t*, const uint8_t*>;

        template <bool ToRows, uint32_t RunBytes>
        void CopyTile(const Runs& runs, Stored<ToRows> tile, Rows<ToRows> rows, size_t rowPitch, uint32_t height)
        {
            for (uint32_t y = 0; y < height; y++)
                for (uint32_t run = 0; run < runs.count; run++)
                {
                    auto stored = tile + runs.offset[y][run];
                    auto row = rows + y * rowPitch + size_t(run) * (RunBytes != 0 ? RunBytes : runs.bytes);
                    if constexpr (ToRows)
                        memcpy(row, stored, RunBytes != 0 ? RunBytes : runs.bytes);
                    else
                        memcpy(stored, row, RunBytes != 0 ? RunBytes : runs.bytes);
                }
        }

        template <bool ToRows, uint32_t RunBytes>
        void CopyTiles(const Level& level, uint32_t slice, Stored<ToRows> stored, Rows<ToRows> rows, size_t rowPitch)
        {
            const uint32_t bytes = level.elementBytes;
            const uint32_t thickness = Thickness(level.tileMode);
            const bool macro = IsMacroTiled(level.tileMode);
            const Runs runs = FindRuns(level, slice % thickness, thickness, macro);
            const size_t tileBytes = size_t(64) * bytes * level.samples * thickness;
            const uint32_t layer = slice / thickness;
            const size_t layerStart = size_t(level.sliceBytes) * thickness * layer;
            const uint32_t aspect = MacroAspect(level.tileMode);
            const uint32_t macroWidth = Banks / aspect, macroHeight = Pipes * aspect; // in micro tiles
            const uint32_t tilePitch = level.pitch / 8, macroPitch = std::max(tilePitch / macroWidth, 1u);
            const uint32_t rotation = level.swizzle + layer * (Is3D(level.tileMode) ? 1 : Pipes);

            for (uint32_t y = 0; y < level.height; y += 8)
            {
                const uint32_t tileY = y / 8, shownRows = std::min(level.height - y, 8u);
                for (uint32_t x = 0; x < level.width; x += 8)
                {
                    const uint32_t tileX = x / 8, shown = std::min(level.width - x, 8u);
                    size_t at;
                    if (macro)
                    {
                        const size_t macroIndex = size_t(tileY / macroHeight) * macroPitch + tileX / macroWidth;
                        const size_t place = macroIndex * tileBytes + layerStart / (Pipes * Banks);
                        const uint32_t pipe = (tileX ^ tileY) & 1;
                        const uint32_t bank = (Bit(tileX, 0) ^ Bit(tileY, 2)) | (Bit(tileX, 1) ^ Bit(tileY, 1)) << 1;
                        const uint32_t channel = ((pipe | bank << 1) ^ rotation) & (Pipes * Banks - 1);
                        at = place % PipeInterleave + channel * size_t(PipeInterleave) +
                             place / PipeInterleave * PipeInterleave * Pipes * Banks;
                    }
                    else
                        at = layerStart + (size_t(tileY) * tilePitch + tileX) * tileBytes;

                    auto out = rows + y * rowPitch + size_t(x) * bytes;
                    if (shown == 8)
                    {
                        CopyTile<ToRows, RunBytes>(runs, stored + at, out, rowPitch, shownRows);
                        continue;
                    }
                    // The last column shows a part of its tiles.
                    uint8_t tile[8 * 8 * 16];
                    if constexpr (ToRows)
                        CopyTile<true, RunBytes>(runs, stored + at, tile, 8 * size_t(bytes), shownRows);
                    else
                        CopyTile<true, RunBytes>(runs, stored + at, tile, 8 * size_t(bytes), 8);
                    for (uint32_t row = 0; row < shownRows; row++)
                    {
                        if constexpr (ToRows)
                            memcpy(out + row * rowPitch, tile + size_t(row) * 8 * bytes, size_t(shown) * bytes);
                        else
                            memcpy(tile + size_t(row) * 8 * bytes, out + row * rowPitch, size_t(shown) * bytes);
                    }
                    if constexpr (!ToRows)
                        CopyTile<false, RunBytes>(runs, stored + at, tile, 8 * size_t(bytes), 8);
                }
            }
        }

        template <bool ToRows>
        void Copy(const Level& level, uint32_t slice, Stored<ToRows> stored, Rows<ToRows> rows, size_t rowPitch)
        {
            const uint32_t bytes = level.elementBytes;
            if (level.tileMode <= TileLinearAligned || level.tileMode == TileLinearSpecial)
            {
                stored += size_t(level.sliceBytes) * slice;
                for (uint32_t y = 0; y < level.height; y++, rows += rowPitch, stored += size_t(level.pitch) * bytes)
                {
                    if constexpr (ToRows)
                        memcpy(rows, stored, size_t(level.width) * bytes);
                    else
                        memcpy(stored, rows, size_t(level.width) * bytes);
                }
                return;
            }
            if (bytes == 0 || bytes > 16 || (bytes & (bytes - 1)) != 0)
                return; // the 3-component formats are linear only
            if (SwapsBanks(level.tileMode))
            {
                static std::atomic<bool> logged;
                if (!logged.exchange(true))
                    fprintf(stderr, "[wiiu] surface: tile mode %u read without its bank swaps\n", level.tileMode);
            }
            const uint32_t thickness = Thickness(level.tileMode);
            const uint32_t run = FindRuns(level, slice % thickness, thickness, false).bytes;
            if (run == 16)
                CopyTiles<ToRows, 16>(level, slice, stored, rows, rowPitch);
            else if (run == 8)
                CopyTiles<ToRows, 8>(level, slice, stored, rows, rowPitch);
            else
                CopyTiles<ToRows, 0>(level, slice, stored, rows, rowPitch);
        }
    }

    void Untile(const Level& level, uint32_t slice, const uint8_t* stored, uint8_t* rows, size_t rowPitch)
    {
        Copy<true>(level, slice, stored, rows, rowPitch);
    }

    void Tile(const Level& level, uint32_t slice, uint8_t* stored, const uint8_t* rows, size_t rowPitch)
    {
        Copy<false>(level, slice, stored, rows, rowPitch);
    }
}
