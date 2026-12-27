#pragma once

// The console GPU's memory configuration and what a tile mode means in it.
#include "wiiu/surface/surface.h"

namespace wiiu::surface
{
    constexpr uint32_t Pipes = 2, Banks = 4;
    constexpr uint32_t PipeInterleave = 256; // bytes in one pipe and bank before the next
    constexpr uint32_t RowSize = 2048;       // of a memory row: a larger micro tile is split

    constexpr bool IsMacroTiled(uint32_t mode) { return mode >= Tile2DThin1 && mode <= Tile3BThick; }
    constexpr bool Is3D(uint32_t mode) { return mode >= Tile3DThin1 && mode <= Tile3BThick; }
    constexpr bool SwapsBanks(uint32_t mode)
    {
        return (mode >= Tile2BThin1 && mode <= Tile2BThick) || mode == Tile3BThin1 || mode == Tile3BThick;
    }
    // Slices in a micro tile.
    constexpr uint32_t Thickness(uint32_t mode)
    {
        return mode == Tile1DThick || mode == Tile2DThick || mode == Tile2BThick || mode == Tile3DThick ||
                       mode == Tile3BThick
                   ? 4
                   : 1;
    }
    // How many times narrower and taller than 4 by 2 micro tiles a macro tile is.
    constexpr uint32_t MacroAspect(uint32_t mode)
    {
        return mode == Tile2DThin2 || mode == Tile2BThin2 ? 2 : mode == Tile2DThin4 || mode == Tile2BThin4 ? 4 : 1;
    }
}
