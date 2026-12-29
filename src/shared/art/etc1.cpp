#include "etc1.h"
#include <algorithm>

namespace art
{
    std::vector<uint8_t> DecodeEtc1(const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height)
    {
        // The distances of each table, small then large; a pixel's index picks +small, +large, -small, -large.
        static constexpr int Tables[8][2] = { { 2, 8 }, { 5, 17 }, { 9, 29 }, { 13, 42 }, { 18, 60 }, { 24, 80 },
            { 33, 106 }, { 47, 183 } };
        const uint32_t across = width / 4 + (width % 4 != 0), down = height / 4 + (height % 4 != 0);
        if (uint64_t(across) * down * 8 > size)
            return {};
        std::vector<uint8_t> out(size_t(width) * height * 4);
        for (uint32_t block = 0; block < across * down; block++, blocks += 8)
        {
            const bool differential = (blocks[3] & 2) != 0, flipped = (blocks[3] & 1) != 0;
            int base[2][3];
            for (int c = 0; c < 3; c++)
            {
                const int byte = blocks[c];
                if (differential)
                {
                    const int first = byte >> 3, second = (first + ((byte & 7) ^ 4) - 4) & 31;
                    base[0][c] = first << 3 | first >> 2;
                    base[1][c] = second << 3 | second >> 2;
                }
                else
                {
                    base[0][c] = (byte >> 4) * 17;
                    base[1][c] = (byte & 15) * 17;
                }
            }
            const int* tables[2] = { Tables[blocks[3] >> 5], Tables[blocks[3] >> 2 & 7] };
            const uint32_t high = uint32_t(blocks[4]) << 8 | blocks[5], low = uint32_t(blocks[6]) << 8 | blocks[7];
            for (uint32_t pixel = 0; pixel < 16; pixel++) // down each column
            {
                const uint32_t inX = pixel / 4, inY = pixel % 4;
                const uint32_t x = block % across * 4 + inX, y = block / across * 4 + inY;
                if (x >= width || y >= height)
                    continue;
                const uint32_t half = (flipped ? inY : inX) / 2;
                const int distance = tables[half][low >> pixel & 1];
                const int add = (high >> pixel & 1) != 0 ? -distance : distance;
                uint8_t* to = out.data() + (size_t(y) * width + x) * 4;
                for (int c = 0; c < 3; c++)
                    to[c] = uint8_t(std::clamp(base[half][c] + add, 0, 255));
                to[3] = 255;
            }
        }
        return out;
    }
}
