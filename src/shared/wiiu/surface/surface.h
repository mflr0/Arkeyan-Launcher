#pragma once

// GX2 surfaces: how the console's GPU (R700 family: 2 pipes, 4 banks, 256-byte interleave) lays a texture or a render
// target out in memory. The games' files hold textures laid out by the same rules, so every size is exact.
#include <cstddef>
#include <cstdint>

namespace wiiu::surface
{
    enum Dim : uint32_t
    {
        Dim1D = 0,
        Dim2D = 1,
        Dim3D = 2,
        DimCube = 3,
        Dim1DArray = 4,
        Dim2DArray = 5,
        Dim2DMsaa = 6,
        Dim2DMsaaArray = 7,
    };
    enum Use : uint32_t
    {
        UseTexture = 1,
        UseColorBuffer = 2,
        UseDepthBuffer = 4,
        UseScanBuffer = 8,
    };
    enum TileMode : uint32_t
    {
        TileDefault = 0,
        TileLinearAligned = 1,
        Tile1DThin = 2,
        Tile1DThick = 3,
        Tile2DThin1 = 4,
        Tile2DThin2 = 5,
        Tile2DThin4 = 6,
        Tile2DThick = 7,
        Tile2BThin1 = 8,
        Tile2BThin2 = 9,
        Tile2BThin4 = 10,
        Tile2BThick = 11,
        Tile3DThin1 = 12,
        Tile3DThick = 13,
        Tile3BThin1 = 14,
        Tile3BThick = 15,
        TileLinearSpecial = 16, // rows packed without padding
    };

    constexpr uint32_t MaxMipLevels = 14;

    // GX2Surface (0x74 bytes in guest memory), in host byte order. mipOffset[0] is where the mipmaps start from the image
    // when both are one allocation; mipOffset[n] is where level n + 1 starts from `mipmaps`.
    struct Surface
    {
        uint32_t dim, width, height, depth, mipLevels, format, aa, use;
        uint32_t imageSize, image, mipmapSize, mipmaps, tileMode, swizzle, alignment, pitch;
        uint32_t mipOffset[13];
    };
    constexpr uint32_t GuestSurfaceSize = 0x74;
    static_assert(sizeof(Surface) == GuestSurfaceSize);

    Surface Read(uint32_t guest);
    void Write(uint32_t guest, const Surface& surface);

    // Bytes of an element (a texel, or a 4x4 block of BC1-5) and texels along its side; 0 bytes for an unknown format.
    uint32_t ElementBytes(uint32_t format);
    uint32_t ElementSide(uint32_t format);

    // How one mip level is stored; sizes in elements.
    struct Level
    {
        uint32_t tileMode;       // small levels of a macro-tiled surface are micro-tiled
        uint32_t width, height;  // what the level shows
        uint32_t slices;         // layers, cube faces or 3D depth, padded
        uint32_t pitch, rows;    // as stored
        uint32_t elementBytes, samples;
        uint32_t alignment;
        uint32_t sliceBytes;     // one slice of one element's thickness
        uint32_t bytes;          // every slice
        uint32_t swizzle;        // pipe and bank swizzle, 0-7 (macro tiled)
        bool depthOrder;         // a depth buffer's order of texels in a micro tile
    };
    Level LevelLayout(const Surface& surface, uint32_t level);

    // GX2CalcSurfaceSizeAndAlignment: chooses the tile mode when it is TileDefault, then fills the sizes, pitch, alignment,
    // mip offsets, and the first micro-tiled level in the swizzle's bits 16-23.
    void Calculate(Surface& surface);
    // GX2GetSurfaceMipSliceSize.
    uint32_t MipSliceBytes(const Surface& surface, uint32_t level);
    // Where a level starts from `image` (level 0) or `mipmaps`; LevelAddress adds that guest address (0: none).
    uint32_t LevelOffset(const Surface& surface, uint32_t level);
    uint32_t LevelAddress(const Surface& surface, uint32_t level);

    // GX2CalcDepthBufferHiZInfo.
    void HiZInfo(const Surface& surface, uint32_t& bytes, uint32_t& alignment);

    // Copies one slice of a level between its stored form (`stored`: the level's start, `level.bytes` long) and rows of
    // elements `rowPitch` bytes apart, for the elements the level shows. Bytes are not swapped.
    void Untile(const Level& level, uint32_t slice, const uint8_t* stored, uint8_t* rows, size_t rowPitch);
    void Tile(const Level& level, uint32_t slice, uint8_t* stored, const uint8_t* rows, size_t rowPitch);
}
