#include "pkz.h"
#include "lux_images.h"
#include "wii/gx_texture.h"
#include <cstring>
#include <map>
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
        uint32_t Le32(const uint8_t* p)
        {
            return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0];
        }

        // [3DS] A package stored in pieces [V: Racing 3DS's packages]: "\xB0\xB1\xBE\xBA", u32 piece size (0x8000), ...,
        // u64 unpacked size at 0x18, u32 piece count at 0x20, a table from 0x34 (u32 per output block: the piece it starts
        // in; its length follows no rule found), then u64 per piece: the unpacked size up to its end. From the first piece
        // on, each piece is one zlib stream cut at the piece's end, with no last block. False when it is not such a package.
        bool Unwrap(const std::vector<uint8_t>& package, std::vector<uint8_t>& out)
        {
            if (package.size() < 0x40 || memcmp(package.data(), "\xB0\xB1\xBE\xBA", 4) != 0)
                return false;
            const size_t piece = Le32(&package[4]), count = Le32(&package[0x20]);
            const uint64_t total = Le32(&package[0x18]) | uint64_t(Le32(&package[0x1C])) << 32;
            if (piece < 0x1000 || piece > 0x100000 || count == 0 || total > lux::InflateLimit ||
                (count + 1) * piece > package.size() + piece)
                return false;
            auto end = [&](size_t table, size_t i) {
                return Le32(&package[table + 8 * i]) | uint64_t(Le32(&package[table + 8 * i + 4])) << 32;
            };
            // The table of ends: `count` sizes rising to `total`, in the first piece.
            size_t ends = 0;
            for (size_t table = 0x34; ends == 0 && table + 8 * count <= piece; table += 4)
                if (end(table, count - 1) == total && end(table, 0) != 0)
                {
                    ends = table;
                    for (size_t i = 1; i < count; i++)
                        if (end(table, i) <= end(table, i - 1))
                            ends = 0;
                }
            if (ends == 0)
                return false;
            out.clear();
            out.reserve(size_t(total));
            for (size_t i = 0; i < count; i++)
            {
                const size_t at = (i + 1) * piece, want = size_t(end(ends, i) - out.size());
                std::vector<uint8_t> part;
                // Cut with no last block: the stream runs out of input, after the bytes the table counts.
                lux::Inflate(&package[at], std::min(piece, package.size() - at), part, want + piece * 8);
                if (part.size() < want)
                    return false;
                out.insert(out.end(), part.begin(), part.begin() + ptrdiff_t(want));
            }
            return true;
        }

        bool Decode(uint32_t width, uint32_t height, uint32_t format, uint32_t colorSize, const uint8_t* data,
            size_t dataSize, Image& out, bool ctr)
        {
            if (ctr) // the 3DS GPU's format number, its rows bottom first [V: Racing 3DS's logo]
            {
                if (data == nullptr || !DecodeCtrTexture(data, dataSize, format, width, height, out))
                    return false;
                FlipVertically(out);
                return true;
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

    void PkzPictures(const std::vector<uint8_t>& package, const std::function<bool(std::string_view)>& wanted,
        const std::function<void(const std::string&, const Image&)>& found)
    {
        struct Texture
        {
            uint32_t width = 0, height = 0, format = 0, colorSize = 0;
            const uint8_t* data = nullptr;
            size_t dataSize = 0;
        };
        std::vector<uint8_t> unwrapped;
        const bool ctr = Unwrap(package, unwrapped);
        const std::vector<uint8_t>& tree = ctr ? unwrapped : package;
        // [3DS] Little-endian, a chunk's size at +8 (+12 on the Wii), a description { u16 width, u16 height, u8 levels,
        // u8 format, ... } [V: Racing 3DS's FrontScreen.pkz].
        auto word = [ctr](const uint8_t* p) { return ctr ? Le32(p) : Be32(p); };
        const size_t sizeAt = ctr ? 8 : 12;
        // Each resource's name header appears twice: in the index (then its description) and before its data.
        std::map<std::string, Texture, std::less<>> textures;
        const size_t total = tree.size();
        for (size_t at = 0; at + Header + NameHeader + Header <= total; at++)
        {
            const uint8_t* chunk = &tree[at];
            if (word(chunk) != ResourceName || word(chunk + sizeAt) != NameHeader)
                continue;
            const char* text = reinterpret_cast<const char*>(chunk + Header + 28);
            const std::string_view name(text, strnlen(text, 64));
            auto known = textures.find(name);
            if (known == textures.end())
            {
                if (!wanted(name))
                    continue;
                known = textures.emplace(std::string(name), Texture{}).first;
            }
            Texture& texture = known->second;
            const uint8_t* next = chunk + Header + NameHeader;
            const size_t left = total - (at + Header + NameHeader + Header), size = word(next + sizeAt);
            if (word(next) == IndexEntry && left >= Header + 20 && word(next + Header) == Description)
            {
                const uint8_t* description = next + 2 * Header;
                if (ctr)
                    texture.width = description[0] | description[1] << 8,
                    texture.height = description[2] | description[3] << 8, texture.format = description[5];
                else
                    texture.height = Be32(description), texture.width = Be32(description + 4),
                    texture.format = Be32(description + 12), texture.colorSize = Be32(description + 16);
            }
            else if (word(next) == Pixels && size <= left)
                texture.data = next + Header, texture.dataSize = size;
        }
        for (const auto& [name, texture] : textures)
            if (Image image; Decode(texture.width, texture.height, texture.format, texture.colorSize, texture.data,
                    texture.dataSize, image, ctr))
                found(name, image);
    }

    bool PkzPicture(const std::vector<uint8_t>& package, std::string_view name, Image& out)
    {
        bool read = false;
        PkzPictures(
            package, [&](std::string_view candidate) { return candidate == name; },
            [&](const std::string&, const Image& image) { out = image, read = true; });
        return read;
    }
}
