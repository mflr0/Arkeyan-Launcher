#pragma once

#include <cstdint>
#include <vector>

namespace art
{
    // An ETC1 image (the Khronos data format specification, "ETC1 Compressed Texture Image Formats") as RGBA bytes.
    // Empty when `size` is too small for the dimensions.
    std::vector<uint8_t> DecodeEtc1(const uint8_t* blocks, uint32_t size, uint32_t width, uint32_t height);
}
