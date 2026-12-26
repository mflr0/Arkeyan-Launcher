#pragma once

#include <cstdint>
#include <vector>

namespace art
{
    // An ETC1 image (the Khronos data format specification, "ETC1 Compressed Texture Image Formats") as RGBA bytes.
    // Empty when `size` is too small for the dimensions.
    std::vector<uint8_t> DecodeEtc1(const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height);

    // The same for ETC2's RGB8 ("ETC2 Compressed Texture Image Formats"), or RGBA8 with `alpha`: each block's EAC alpha
    // (8 bytes) before its colour.
    std::vector<uint8_t> DecodeEtc2(const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height, bool alpha);
}
