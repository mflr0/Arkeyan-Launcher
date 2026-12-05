#include "pkz.h"
#include "shared/wii/gx_texture.h"
#include <cstring>
#include <utility>

namespace art
{
    namespace
    {
        constexpr uint32_t ResourceName = 0x8000138E; // hash, kind, ..., then the name (64 bytes) at its byte 28
        constexpr uint32_t IndexEntry = 0x80000191; // after a name in the index: holds the texture's description
        constexpr uint32_t Description = 0x80000197; // height, width, 1, format, size of the colour data
        constexpr uint32_t Pixels = 0x80000195; // after a name in its resource: the texture's data
        constexpr size_t Header = 16, NameHeader = 92;

        uint32_t Be32(const uint8_t* p)
        {
            return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
        }
    }

    bool PkzPicture(const std::vector<uint8_t>& package, std::string_view name, Image& out)
    {
        // Each resource's name header appears twice: in the index (then its description) and before its data.
        const size_t total = package.size();
        uint32_t width = 0, height = 0, format = 0, colorSize = 0;
        const uint8_t* data = nullptr;
        size_t dataSize = 0;
        for (size_t at = 0; at + Header + NameHeader + Header <= total; at++)
        {
            const uint8_t* chunk = &package[at];
            if (Be32(chunk) != ResourceName || Be32(chunk + 12) != NameHeader)
                continue;
            const char* text = reinterpret_cast<const char*>(chunk + Header + 28);
            if (std::string_view(text, strnlen(text, 64)) != name)
                continue;
            const uint8_t* next = chunk + Header + NameHeader;
            const size_t left = total - (at + Header + NameHeader + Header), size = Be32(next + 12);
            if (Be32(next) == IndexEntry && left >= Header + 20 && Be32(next + Header) == Description)
            {
                const uint8_t* description = next + 2 * Header;
                height = Be32(description), width = Be32(description + 4);
                format = Be32(description + 12), colorSize = Be32(description + 16);
            }
            else if (Be32(next) == Pixels && size <= left)
                data = next + Header, dataSize = size;
        }
        if (data == nullptr || width == 0 || height == 0 || width > 4096 || height > 4096 ||
            wii::gx::EncodedSize(wii::gx::TextureFormat::CMPR, width, height) != colorSize || colorSize > dataSize)
            return false;
        // 3: CMPR; 4: CMPR, then the alpha as I8 of the same size.
        const size_t pixels = size_t(width) * height;
        const uint32_t alphaSize = wii::gx::EncodedSize(wii::gx::TextureFormat::I8, width, height);
        if (format != 3 && (format != 4 || dataSize - colorSize < alphaSize))
            return false;
        Image image{ width, height, std::vector<uint32_t>(pixels) };
        if (!wii::gx::Decode(wii::gx::TextureFormat::CMPR, data, colorSize, width, height,
                reinterpret_cast<uint8_t*>(image.rgba.data())))
            return false;
        if (format == 4)
        {
            std::vector<uint32_t> alpha(pixels);
            if (!wii::gx::Decode(wii::gx::TextureFormat::I8, data + colorSize, alphaSize, width, height,
                    reinterpret_cast<uint8_t*>(alpha.data())))
                return false;
            for (size_t i = 0; i < pixels; i++)
                image.rgba[i] = (image.rgba[i] & 0x00FFFFFF) | (alpha[i] & 0xFF) << 24;
        }
        else
            for (uint32_t& texel : image.rgba)
                texel |= 0xFF000000u; // opaque: a CMPR block's transparent index stays drawn
        out = std::move(image);
        return true;
    }
}
