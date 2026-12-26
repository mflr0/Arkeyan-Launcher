// See xenos_texture.h. The block formats follow the public BC1-BC3 description; the tiling is Xenia's (BSD-3).
#include "xenos_texture.h"
#include "etc1.h"
#include <algorithm>
#include <cstring>

namespace art
{
    namespace
    {
        uint32_t Rgb565(uint16_t c)
        {
            uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
            return ((r << 3) | (r >> 2)) | ((g << 2) | (g >> 4)) << 8 | ((b << 3) | (b >> 2)) << 16;
        }

        uint32_t Mix(uint32_t a, uint32_t b, int wa, int wb, int total)
        {
            uint32_t out = 0;
            for (int shift = 0; shift < 24; shift += 8)
                out |= ((((a >> shift) & 0xFF) * wa + ((b >> shift) & 0xFF) * wb) / total) << shift;
            return out;
        }

        struct Shape
        {
            uint32_t blockWidth;  // texels per block side (4, or 1 for uncompressed)
            uint32_t log2Bytes;   // bytes per block
        };

        Shape ShapeOf(TextureFormat format)
        {
            switch (format)
            {
            case TextureFormat::Dxt1: return { 4, 3 };
            case TextureFormat::Dxt3:
            case TextureFormat::Dxt5: return { 4, 4 };
            case TextureFormat::Argb8: return { 1, 2 };
            case TextureFormat::L8: return { 1, 0 };
            }
            return { 4, 4 };
        }
    }

    uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t pitchBlocks, uint32_t log2Bytes)
    {
        uint32_t outerBlocks = ((y >> 5) * (pitchBlocks >> 5) + (x >> 5)) << 6;
        uint32_t innerBlocks = (((y >> 1) & 7) << 3) | (x & 7);
        uint32_t bytes = (outerBlocks | innerBlocks) << log2Bytes;
        uint32_t bank = (y >> 4) & 1;
        uint32_t pipe = ((x >> 3) & 3) ^ (((y >> 3) & 1) << 1);
        return ((y & 1) << 4) | (pipe << 6) | (bank << 11) | (bytes & 15) | (((bytes >> 4) & 1) << 5) |
               (((bytes >> 5) & 7) << 8) | ((bytes >> 8) << 12);
    }

    void DecodeBlock(const uint8_t* block, TextureFormat format, uint32_t texels[16])
    {
        bool alphaBlock = format != TextureFormat::Dxt1;
        const uint8_t* color = alphaBlock ? block + 8 : block;
        uint16_t c0 = uint16_t(color[0] | color[1] << 8), c1 = uint16_t(color[2] | color[3] << 8);
        uint32_t palette[4] = { Rgb565(c0), Rgb565(c1) };
        bool opaque = alphaBlock || c0 > c1;
        palette[2] = opaque ? Mix(palette[0], palette[1], 2, 1, 3) : Mix(palette[0], palette[1], 1, 1, 2);
        palette[3] = opaque ? Mix(palette[0], palette[1], 1, 2, 3) : 0;
        uint32_t indices = color[4] | color[5] << 8 | color[6] << 16 | uint32_t(color[7]) << 24;
        for (int i = 0; i < 16; i++)
        {
            uint32_t index = (indices >> (i * 2)) & 3;
            texels[i] = palette[index] | ((opaque || index != 3) ? 0xFF000000u : 0);
        }

        if (format == TextureFormat::Dxt3)
        {
            for (int i = 0; i < 16; i++)
                texels[i] = (texels[i] & 0x00FFFFFF) | uint32_t(((block[i / 2] >> (4 * (i & 1))) & 0xF) * 17) << 24;
        }
        else if (format == TextureFormat::Dxt5)
        {
            uint8_t a[8] = { block[0], block[1] };
            for (int i = 2; i < 8; i++)
            {
                if (a[0] > a[1])
                    a[i] = uint8_t((a[0] * (8 - i) + a[1] * (i - 1)) / 7);
                else
                    a[i] = i < 6 ? uint8_t((a[0] * (6 - i) + a[1] * (i - 1)) / 5) : (i == 6 ? 0 : 255);
            }
            uint64_t alphaIndices = 0;
            for (int i = 0; i < 6; i++)
                alphaIndices |= uint64_t(block[2 + i]) << (i * 8);
            for (int i = 0; i < 16; i++)
                texels[i] = (texels[i] & 0x00FFFFFF) | uint32_t(a[(alphaIndices >> (i * 3)) & 7]) << 24;
        }
    }

    bool DecodeTexture(const uint8_t* data, size_t size, const Texture& texture, Image& out)
    {
        out = {};
        if (texture.width == 0 || texture.height == 0 || texture.width > 8192 || texture.height > 8192)
            return false;
        Shape shape = ShapeOf(texture.format);
        uint32_t blockBytes = 1u << shape.log2Bytes;
        uint32_t blocksWide = (texture.width + shape.blockWidth - 1) / shape.blockWidth;
        uint32_t blocksHigh = (texture.height + shape.blockWidth - 1) / shape.blockWidth;
        uint32_t pitchBlocks = std::max(texture.pitch, texture.width) / shape.blockWidth;
        pitchBlocks = std::max(pitchBlocks, blocksWide);
        pitchBlocks =
            texture.tiled ? (pitchBlocks + 31) / 32 * 32 : (pitchBlocks * blockBytes + 255) / 256 * 256 / blockBytes;

        out.width = texture.width;
        out.height = texture.height;
        out.rgba.assign(size_t(texture.width) * texture.height, 0);
        uint8_t block[16];
        for (uint32_t by = 0; by < blocksHigh; by++)
        {
            for (uint32_t bx = 0; bx < blocksWide; bx++)
            {
                uint64_t address = texture.tiled ? TiledOffset(bx, by, pitchBlocks, shape.log2Bytes)
                                                 : (uint64_t(by) * pitchBlocks + bx) * blockBytes;
                if (address + blockBytes > size)
                {
                    out = {};
                    return false;
                }
                // Undo the console's byte order: swapped within 16- or 32-bit words.
                for (uint32_t i = 0; i < blockBytes; i++)
                {
                    uint32_t from = i;
                    if (texture.endian == TextureEndian::In16 && blockBytes >= 2)
                        from = i ^ 1;
                    else if (texture.endian == TextureEndian::In32 && blockBytes >= 4)
                        from = i ^ 3;
                    block[i] = data[address + from];
                }
                if (shape.blockWidth == 1)
                {
                    uint32_t texel;
                    if (texture.format == TextureFormat::L8)
                        texel = block[0] * 0x010101u | 0xFF000000u;
                    else
                    {
                        // 0xAARRGGBB in host order: bytes B, G, R, A.
                        texel = uint32_t(block[2]) | uint32_t(block[1]) << 8 | uint32_t(block[0]) << 16 |
                                uint32_t(block[3]) << 24;
                    }
                    out.rgba[size_t(by) * texture.width + bx] = texel;
                    continue;
                }
                uint32_t texels[16];
                DecodeBlock(block, texture.format, texels);
                for (uint32_t i = 0; i < 16; i++)
                {
                    uint32_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
                    if (x < texture.width && y < texture.height)
                        out.rgba[size_t(y) * texture.width + x] = texels[i];
                }
            }
        }
        return true;
    }

    bool DecodeCtrTexture(
        const uint8_t* data, size_t size, uint32_t format, uint32_t width, uint32_t height, Image& out)
    {
        out = {};
        static constexpr uint32_t Bits[] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };
        if (format > 13 || width == 0 || height == 0 || width % 8 || height % 8 || width > 4096 || height > 4096 ||
            size < size_t(width) * height * Bits[format] / 8)
            return false;
        out = { width, height, std::vector<uint32_t>(size_t(width) * height) };
        const uint32_t tilesWide = width / 8;
        if (format >= 12)
        {
            // Each 8x8 tile is four 4x4 blocks, left to right then top to bottom; ETC1A4 puts 4-bit alphas (column by
            // column) before each block. Rebuilt as rows of big-endian blocks for DecodeEtc1.
            const uint32_t stride = format == 13 ? 16 : 8, blocksWide = width / 4;
            std::vector<uint8_t> blocks(size_t(blocksWide) * (height / 4) * 8);
            for (uint32_t i = 0; i < width * height / 16; i++)
            {
                const uint32_t tile = i / 4, bx = tile % tilesWide * 2 + i % 2, by = tile / tilesWide * 2 + i % 4 / 2;
                const uint8_t* block = data + size_t(i) * stride + (format == 13 ? 8 : 0);
                for (int b = 0; b < 8; b++)
                    blocks[(size_t(by) * blocksWide + bx) * 8 + b] = block[7 - b];
            }
            std::vector<uint8_t> rgba = DecodeEtc1(blocks.data(), uint32_t(blocks.size()), width, height);
            if (rgba.size() < out.rgba.size() * 4)
                return out = {}, false;
            for (size_t i = 0; i < out.rgba.size(); i++)
                out.rgba[i] = rgba[4 * i] | rgba[4 * i + 1] << 8 | rgba[4 * i + 2] << 16 | 0xFF000000u;
            if (format == 13)
                for (uint32_t i = 0; i < width * height / 16; i++)
                {
                    const uint32_t tile = i / 4, bx = tile % tilesWide * 2 + i % 2,
                                   by = tile / tilesWide * 2 + i % 4 / 2;
                    for (uint32_t t = 0; t < 16; t++)
                    {
                        const uint32_t alpha = (data[size_t(i) * 16 + t / 2] >> (t % 2 * 4)) & 15;
                        uint32_t& texel = out.rgba[size_t(by * 4 + t % 4) * width + bx * 4 + t / 4];
                        texel = (texel & 0x00FFFFFF) | alpha * 17 << 24;
                    }
                }
            return true;
        }
        auto expand = [](uint32_t value, uint32_t bits) {
            return bits == 4   ? value * 17
                   : bits == 5 ? value << 3 | value >> 2
                   : bits == 6 ? value << 2 | value >> 4
                               : value * 255;
        };
        auto pack = [](uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; };
        for (uint32_t y = 0; y < height; y++)
            for (uint32_t x = 0; x < width; x++)
            {
                uint32_t index = (y / 8 * tilesWide + x / 8) * 64;
                for (uint32_t bit = 0; bit < 3; bit++)
                    index |= (x >> bit & 1) << (2 * bit) | (y >> bit & 1) << (2 * bit + 1);
                const uint8_t* p = data + size_t(index) * Bits[format] / 8;
                const uint32_t v = p[0] | (Bits[format] >= 16 ? uint32_t(p[1]) << 8 : 0);
                const uint32_t nibble = format >= 10 ? (p[0] >> (index % 2 * 4)) & 15 : 0;
                uint32_t texel = 0;
                switch (format)
                {
                case 0: texel = pack(p[3], p[2], p[1], p[0]); break;
                case 1: texel = pack(p[2], p[1], p[0], 255); break;
                case 2:
                    texel = pack(expand(v >> 11, 5), expand(v >> 6 & 31, 5), expand(v >> 1 & 31, 5), (v & 1) * 255);
                    break;
                case 3: texel = pack(expand(v >> 11, 5), expand(v >> 5 & 63, 6), expand(v & 31, 5), 255); break;
                case 4:
                    texel = pack(expand(v >> 12, 4), expand(v >> 8 & 15, 4), expand(v >> 4 & 15, 4), expand(v & 15, 4));
                    break;
                case 5: texel = pack(p[1], p[1], p[1], p[0]); break;
                case 6: texel = pack(p[1], p[0], 0, 255); break;
                case 7: texel = pack(p[0], p[0], p[0], 255); break;
                case 8: texel = pack(255, 255, 255, p[0]); break;
                case 9: texel = pack((p[0] >> 4) * 17, (p[0] >> 4) * 17, (p[0] >> 4) * 17, (p[0] & 15) * 17); break;
                case 10: texel = pack(nibble * 17, nibble * 17, nibble * 17, 255); break;
                default: texel = pack(255, 255, 255, nibble * 17); break;
                }
                out.rgba[size_t(y) * width + x] = texel;
            }
        return true;
    }

    void FlipVertically(Image& image)
    {
        for (uint32_t y = 0; y < image.height / 2; y++)
            std::swap_ranges(image.rgba.begin() + size_t(y) * image.width,
                image.rgba.begin() + size_t(y + 1) * image.width,
                image.rgba.begin() + size_t(image.height - 1 - y) * image.width);
    }
}
