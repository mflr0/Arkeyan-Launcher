#include "etc1.h"
#include <algorithm>

namespace art
{
    namespace
    {
        using Block = uint8_t[16][4]; // RGBA, down each column: pixel x * 4 + y

        uint8_t Clamp(int value) { return uint8_t(std::clamp(value, 0, 255)); }

        uint32_t Bits(uint64_t word, int high, int low)
        {
            return uint32_t(word >> low) & ((1u << (high - low + 1)) - 1);
        }

        // ETC1's two halves of the block, each a base colour and a table, as ETC2's individual and differential modes.
        void Halves(const uint8_t* block, const int base[2][3], Block& out)
        {
            // The distances of each table, small then large; a pixel's index picks +small, +large, -small, -large.
            static constexpr int Tables[8][2] = { { 2, 8 }, { 5, 17 }, { 9, 29 }, { 13, 42 }, { 18, 60 }, { 24, 80 },
                { 33, 106 }, { 47, 183 } };
            const bool flipped = (block[3] & 1) != 0;
            const int* tables[2] = { Tables[block[3] >> 5], Tables[block[3] >> 2 & 7] };
            const uint32_t high = uint32_t(block[4]) << 8 | block[5], low = uint32_t(block[6]) << 8 | block[7];
            for (uint32_t pixel = 0; pixel < 16; pixel++)
            {
                const uint32_t half = (flipped ? pixel % 4 : pixel / 4) / 2;
                const int distance = tables[half][low >> pixel & 1];
                const int add = (high >> pixel & 1) != 0 ? -distance : distance;
                for (int c = 0; c < 3; c++)
                    out[pixel][c] = Clamp(base[half][c] + add);
            }
        }

        // ETC2's T and H modes: four paint colours, a pixel's two index bits pick one.
        void Paints(const uint8_t* block, const int paints[4][3], Block& out)
        {
            const uint32_t high = uint32_t(block[4]) << 8 | block[5], low = uint32_t(block[6]) << 8 | block[7];
            for (uint32_t pixel = 0; pixel < 16; pixel++)
            {
                const uint32_t index = (high >> pixel & 1) << 1 | (low >> pixel & 1);
                for (int c = 0; c < 3; c++)
                    out[pixel][c] = Clamp(paints[index][c]);
            }
        }

        // An ETC2 RGB block (the Khronos data format specification, "ETC2 Compressed Texture Image Formats"): a
        // differential colour that leaves 0-31 selects the T, H or planar mode. ETC1 has no such modes.
        void Rgb(const uint8_t* block, bool etc2, Block& out)
        {
            int base[2][3];
            const bool differential = (block[3] & 2) != 0;
            if (!differential)
            {
                for (int c = 0; c < 3; c++)
                {
                    base[0][c] = (block[c] >> 4) * 17;
                    base[1][c] = (block[c] & 15) * 17;
                }
                return Halves(block, base, out);
            }
            int second[3];
            for (int c = 0; c < 3; c++)
                second[c] = (block[c] >> 3) + ((block[c] & 7) ^ 4) - 4;
            uint64_t word = 0;
            for (int i = 0; i < 8; i++)
                word = word << 8 | block[i];
            auto four = [](uint32_t value) { return int(value * 17); };
            static constexpr int Distances[8] = { 3, 6, 11, 16, 23, 32, 41, 64 };
            if (etc2 && (second[0] < 0 || second[0] > 31))
            {
                const int first[3] = { four(Bits(word, 60, 59) << 2 | Bits(word, 57, 56)), four(Bits(word, 55, 52)),
                    four(Bits(word, 51, 48)) };
                const int other[3] = { four(Bits(word, 47, 44)), four(Bits(word, 43, 40)), four(Bits(word, 39, 36)) };
                const int d = Distances[Bits(word, 35, 34) << 1 | Bits(word, 32, 32)];
                const int paints[4][3] = { { first[0], first[1], first[2] },
                    { other[0] + d, other[1] + d, other[2] + d }, { other[0], other[1], other[2] },
                    { other[0] - d, other[1] - d, other[2] - d } };
                return Paints(block, paints, out);
            }
            if (etc2 && (second[1] < 0 || second[1] > 31))
            {
                const uint32_t one[3] = { Bits(word, 62, 59), Bits(word, 58, 56) << 1 | Bits(word, 52, 52),
                    Bits(word, 51, 51) << 3 | Bits(word, 49, 47) };
                const uint32_t two[3] = { Bits(word, 46, 43), Bits(word, 42, 39), Bits(word, 38, 35) };
                const bool order = (one[0] << 8 | one[1] << 4 | one[2]) >= (two[0] << 8 | two[1] << 4 | two[2]);
                const int d = Distances[Bits(word, 34, 34) << 2 | Bits(word, 32, 32) << 1 | uint32_t(order)];
                int paints[4][3];
                for (int c = 0; c < 3; c++)
                {
                    paints[0][c] = four(one[c]) + d;
                    paints[1][c] = four(one[c]) - d;
                    paints[2][c] = four(two[c]) + d;
                    paints[3][c] = four(two[c]) - d;
                }
                return Paints(block, paints, out);
            }
            if (etc2 && (second[2] < 0 || second[2] > 31))
            {
                auto six = [](uint32_t v) { return int(v << 2 | v >> 4); };
                auto seven = [](uint32_t v) { return int(v << 1 | v >> 6); };
                const int origin[3] = { six(Bits(word, 62, 57)), seven(Bits(word, 56, 56) << 6 | Bits(word, 54, 49)),
                    six(Bits(word, 48, 48) << 5 | Bits(word, 44, 43) << 3 | Bits(word, 41, 39)) };
                const int across[3] = { six(Bits(word, 38, 34) << 1 | Bits(word, 32, 32)), seven(Bits(word, 31, 25)),
                    six(Bits(word, 24, 19)) };
                const int down[3] = { six(Bits(word, 18, 13)), seven(Bits(word, 12, 6)), six(Bits(word, 5, 0)) };
                for (int pixel = 0; pixel < 16; pixel++)
                    for (int c = 0; c < 3; c++)
                        out[pixel][c] = Clamp((pixel / 4 * (across[c] - origin[c]) + pixel % 4 * (down[c] - origin[c]) +
                                                  4 * origin[c] + 2) >>
                                              2);
                return;
            }
            for (int c = 0; c < 3; c++)
            {
                const int first = block[c] >> 3, other = second[c] & 31;
                base[0][c] = first << 3 | first >> 2;
                base[1][c] = other << 3 | other >> 2;
            }
            Halves(block, base, out);
        }

        // EAC's alpha: a base, a multiplier and a table of eight steps; three index bits per pixel.
        void Alpha(const uint8_t* block, Block& out)
        {
            static constexpr int Steps[16][8] = { { -3, -6, -9, -15, 2, 5, 8, 14 }, { -3, -7, -10, -13, 2, 6, 9, 12 },
                { -2, -5, -8, -13, 1, 4, 7, 12 }, { -2, -4, -6, -13, 1, 3, 5, 12 }, { -3, -6, -8, -12, 2, 5, 7, 11 },
                { -3, -7, -9, -11, 2, 6, 8, 10 }, { -4, -7, -8, -11, 3, 6, 7, 10 }, { -3, -5, -8, -11, 2, 4, 7, 10 },
                { -2, -6, -8, -10, 1, 5, 7, 9 }, { -2, -5, -8, -10, 1, 4, 7, 9 }, { -2, -4, -8, -10, 1, 3, 7, 9 },
                { -2, -5, -7, -10, 1, 4, 6, 9 }, { -3, -4, -7, -10, 2, 3, 6, 9 }, { -1, -2, -3, -10, 0, 1, 2, 9 },
                { -4, -6, -8, -9, 3, 5, 7, 8 }, { -3, -5, -7, -9, 2, 4, 6, 8 } };
            uint64_t indices = 0;
            for (int i = 2; i < 8; i++)
                indices = indices << 8 | block[i];
            for (int pixel = 0; pixel < 16; pixel++)
                out[pixel][3] =
                    Clamp(block[0] + Steps[block[1] & 15][indices >> (45 - 3 * pixel) & 7] * (block[1] >> 4));
        }

        std::vector<uint8_t> Decode(
            const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height, bool etc2, bool alpha)
        {
            const uint32_t across = width / 4 + (width % 4 != 0), down = height / 4 + (height % 4 != 0);
            const uint32_t stride = alpha ? 16 : 8;
            if (uint64_t(across) * down * stride > size)
                return {};
            std::vector<uint8_t> out(size_t(width) * height * 4);
            Block decoded;
            for (uint32_t block = 0; block < across * down; block++, blocks += stride)
            {
                Rgb(alpha ? blocks + 8 : blocks, etc2, decoded);
                if (alpha)
                    Alpha(blocks, decoded);
                for (uint32_t pixel = 0; pixel < 16; pixel++)
                {
                    const uint32_t x = block % across * 4 + pixel / 4, y = block / across * 4 + pixel % 4;
                    if (x >= width || y >= height)
                        continue;
                    uint8_t* to = out.data() + (size_t(y) * width + x) * 4;
                    std::copy(decoded[pixel], decoded[pixel] + 3, to);
                    to[3] = alpha ? decoded[pixel][3] : 255;
                }
            }
            return out;
        }
    }

    std::vector<uint8_t> DecodeEtc1(const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height)
    {
        return Decode(blocks, size, width, height, false, false);
    }

    std::vector<uint8_t> DecodeEtc2(const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height, bool alpha)
    {
        return Decode(blocks, size, width, height, true, alpha);
    }
}
