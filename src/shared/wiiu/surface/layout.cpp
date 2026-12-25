// The sizes of a surface and its mip levels (surface.h).
#include "wiiu/surface/surface.h"
#include "wiiu/surface/tile_mode.h"
#include <algorithm>
#include <bit>
#include <iterator>

namespace wiiu::surface
{
    namespace
    {
        constexpr uint32_t AlignUp(uint32_t value, uint32_t alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }

        // A thick tile needs four slices.
        uint32_t ThinWhenShallow(uint32_t mode, uint32_t slices)
        {
            if (slices >= 4)
                return mode;
            switch (mode)
            {
            case Tile1DThick: return Tile1DThin;
            case Tile2DThick: return Tile2DThin1;
            case Tile2BThick: return Tile2BThin1;
            case Tile3DThick: return Tile3DThin1;
            case Tile3BThick: return Tile3BThin1;
            default: return mode;
            }
        }

        // Mipmaps never swap banks.
        uint32_t WithoutBankSwap(uint32_t mode)
        {
            if (mode >= Tile2BThin1 && mode <= Tile2BThick)
                return mode - (Tile2BThin1 - Tile2DThin1);
            if (mode == Tile3BThin1 || mode == Tile3BThick)
                return mode - (Tile3BThin1 - Tile3DThin1);
            return mode;
        }
    }

    uint32_t ElementBytes(uint32_t format)
    {
        const uint32_t layout = format & 0x3F;
        switch (layout)
        {
        case 1:
        case 2:
        case 3: return 1;
        case 44: return 3;
        case 45: return 6;
        case 47:
        case 48: return 12;
        case 49:
        case 52: return 8; // BC1, BC4
        case 34:
        case 35:
        case 50:
        case 51:
        case 53: return 16; // 32x4, BC2, BC3, BC5
        default: break;
        }
        if (layout >= 5 && layout <= 12)
            return 2;
        if (layout >= 13 && layout <= 27)
            return 4;
        if (layout >= 28 && layout <= 32)
            return 8;
        return 0;
    }

    uint32_t ElementSide(uint32_t format)
    {
        const uint32_t layout = format & 0x3F;
        return layout >= 49 && layout <= 53 ? 4 : 1;
    }

    Level LevelLayout(const Surface& surface, uint32_t index)
    {
        Level level{};
        const uint32_t side = ElementSide(surface.format);
        const uint32_t width = std::max(surface.width >> index, 1u);
        const uint32_t height =
            surface.dim == Dim1D || surface.dim == Dim1DArray ? 1 : std::max(surface.height >> index, 1u);
        switch (surface.dim)
        {
        case Dim3D: level.slices = std::max(surface.depth >> index, 1u); break;
        case DimCube: level.slices = std::max(surface.depth, 6u); break;
        case Dim1DArray:
        case Dim2DArray:
        case Dim2DMsaaArray: level.slices = std::max(surface.depth, 1u); break;
        default: level.slices = 1; break;
        }
        level.elementBytes = ElementBytes(surface.format);
        level.samples = 1u << (surface.aa & 3);
        level.width = (width + side - 1) / side;
        level.height = (height + side - 1) / side;
        level.depthOrder = (surface.use & UseDepthBuffer) != 0;
        level.pitch = level.width;
        level.rows = level.height;
        level.alignment = 1;
        level.tileMode = surface.tileMode;

        if (surface.tileMode != TileLinearSpecial)
        {
            if (index > 0)
            {
                level.pitch = std::bit_ceil(level.pitch);
                level.rows = std::bit_ceil(level.rows);
                level.slices = std::bit_ceil(level.slices);
                level.tileMode = WithoutBankSwap(level.tileMode);
            }
            level.tileMode = ThinWhenShallow(level.tileMode, level.slices);

            const uint32_t elementBytes = std::max(level.elementBytes, 1u) * level.samples;
            uint32_t thickness = Thickness(level.tileMode);
            uint32_t tileBytes = 64 * elementBytes * thickness;
            uint32_t pitchAlign, rowAlign;
            if (IsMacroTiled(level.tileMode))
            {
                const uint32_t aspect = MacroAspect(level.tileMode);
                pitchAlign = Banks * 8 / aspect * std::max(PipeInterleave / tileBytes, 1u);
                rowAlign = Pipes * 8 * aspect;
                if (index > 0 && (level.pitch < pitchAlign || level.rows < rowAlign))
                {
                    level.tileMode = ThinWhenShallow(thickness > 1 ? Tile1DThick : Tile1DThin, level.slices);
                    thickness = Thickness(level.tileMode);
                    tileBytes = 64 * elementBytes * thickness;
                }
                else
                {
                    level.alignment =
                        pitchAlign * rowAlign * elementBytes * thickness / std::max(tileBytes / RowSize, 1u);
                    level.swizzle = surface.swizzle >> 8 & 7;
                }
            }
            if (!IsMacroTiled(level.tileMode))
            {
                const bool linear = level.tileMode <= TileLinearAligned;
                pitchAlign = linear ? std::max(64u, PipeInterleave / elementBytes)
                                    : std::max(8u, PipeInterleave / (8 * elementBytes * thickness));
                rowAlign = linear ? 1 : 8;
                level.alignment = PipeInterleave;
            }
            if (surface.use & UseScanBuffer)
                pitchAlign = AlignUp(pitchAlign, 32);
            level.pitch = AlignUp(level.pitch, pitchAlign);
            level.rows = AlignUp(level.rows, rowAlign);
            level.slices = AlignUp(level.slices, thickness);
        }
        level.sliceBytes = level.pitch * level.rows * level.elementBytes * level.samples;
        level.bytes = level.sliceBytes * level.slices;
        return level;
    }

    void Calculate(Surface& surface)
    {
        if (surface.tileMode == TileDefault)
        {
            if (surface.dim == Dim1D && surface.aa == 0 && (surface.use & UseDepthBuffer) == 0)
                surface.tileMode = TileLinearAligned;
            else
                surface.tileMode =
                    surface.dim == Dim3D && (surface.use & UseColorBuffer) == 0 ? Tile2DThick : Tile2DThin1;
            surface.tileMode = LevelLayout(surface, 0).tileMode;
        }
        surface.mipLevels = std::clamp(surface.mipLevels, 1u, MaxMipLevels);
        surface.swizzle &= 0xFF00FFFF;
        std::fill(std::begin(surface.mipOffset), std::end(surface.mipOffset), 0u);

        const Level base = LevelLayout(surface, 0);
        surface.imageSize = base.bytes;
        surface.alignment = base.alignment;
        surface.pitch = base.pitch;
        surface.mipmapSize = 0;

        bool macro = IsMacroTiled(surface.tileMode);
        if (macro)
            surface.swizzle |= 13u << 16; // no micro-tiled level
        uint32_t previous = base.bytes, start = 0;
        for (uint32_t index = 1; index < surface.mipLevels; index++)
        {
            const Level level = LevelLayout(surface, index);
            uint32_t gap = AlignUp(previous, level.alignment);
            if (macro && !IsMacroTiled(level.tileMode))
            {
                macro = false;
                surface.swizzle = (surface.swizzle & 0xFF00FFFF) | index << 16;
                // The mipmaps' address carries the swizzle in its low bits; a micro-tiled level starts after them.
                if (index > 1)
                    gap += surface.swizzle & 0xFFFF;
            }
            if (index == 1)
                surface.mipOffset[0] = gap;
            else
                surface.mipOffset[index - 1] = start += gap;
            previous = level.bytes;
            surface.mipmapSize = start + previous;
        }
    }

    uint32_t MipSliceBytes(const Surface& surface, uint32_t level) { return LevelLayout(surface, level).sliceBytes; }

    uint32_t LevelOffset(const Surface& surface, uint32_t level)
    {
        return level > 1 && level < MaxMipLevels ? surface.mipOffset[level - 1] : 0;
    }

    uint32_t LevelAddress(const Surface& surface, uint32_t level)
    {
        const uint32_t start = level == 0 ? surface.image : surface.mipmaps;
        return start != 0 ? start + LevelOffset(surface, level) : 0;
    }

    void HiZInfo(const Surface& surface, uint32_t& bytes, uint32_t& alignment)
    {
        // Four bytes for each 8x8 tile, in cache blocks of 256x256 pixels.
        const uint32_t pitch = AlignUp(surface.pitch, 256), rows = AlignUp(surface.height, 256);
        bytes = pitch * rows / 64 * 4 * std::max(surface.depth, 1u);
        alignment = PipeInterleave * Pipes * Banks;
    }
}
