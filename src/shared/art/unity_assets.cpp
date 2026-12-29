// See unity_assets.h.
#include "unity_assets.h"
#include "etc1.h"
#include "lux_images.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace art::unity
{
    namespace
    {
        uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
        uint32_t Le32(const uint8_t* p)
        {
            return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
        }
        uint32_t Be32(const uint8_t* p)
        {
            return uint32_t(p[3]) | uint32_t(p[2]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[0]) << 24;
        }

        struct ZipEntry
        {
            uint64_t header = 0, packed = 0, size = 0;
            uint16_t method = 0;
        };

        // Reads the serialized fields of one object in order.
        struct Fields
        {
            std::span<const uint8_t> data;
            bool little = true;
            size_t at = 0;

            bool Has(size_t n) const { return at <= data.size() && n <= data.size() - at; }
            std::optional<int32_t> Int()
            {
                if (!Has(4))
                    return std::nullopt;
                const uint8_t* p = data.data() + at;
                at += 4;
                return int32_t(little ? Le32(p) : Be32(p));
            }
            std::optional<std::string> String() // a length, the bytes, then padding to 4
            {
                const std::optional<int32_t> length = Int();
                if (!length || *length < 0 || !Has(size_t(*length)))
                    return std::nullopt;
                std::string text(reinterpret_cast<const char*>(data.data() + at), size_t(*length));
                at = (at + size_t(*length) + 3) & ~size_t(3);
                return text;
            }
        };

        std::optional<std::string> CString(std::span<const uint8_t> file, size_t& at)
        {
            const auto end =
                std::find(file.begin() + std::ptrdiff_t(std::min(at, file.size())), file.end(), uint8_t(0));
            if (end == file.end())
                return std::nullopt;
            std::string text(file.begin() + std::ptrdiff_t(at), end);
            at = size_t(end - file.begin()) + 1;
            return text;
        }

        // One node of a type tree and its children; false when the file ends first.
        bool SkipTypeNode(std::span<const uint8_t> file, size_t& at, bool little, int depth)
        {
            if (depth > 64 || !CString(file, at) || !CString(file, at) || at > file.size() || file.size() - at < 24)
                return false;
            const uint8_t* p = file.data() + at + 20;
            const uint32_t children = little ? Le32(p) : Be32(p);
            at += 24;
            if (children > 100000)
                return false;
            for (uint32_t i = 0; i < children; i++)
                if (!SkipTypeNode(file, at, little, depth + 1))
                    return false;
            return true;
        }

        std::array<float, 4> PvrtcColour(uint32_t bits, bool b)
        {
            // The opaque bit: 5:5:5 (colour A's blue has 4 bits), else 3-bit alpha and 4:4:4 (colour A's blue 3 bits).
            const auto scale = [](uint32_t v, uint32_t max) { return float(v) * 255.0f / float(max); };
            if (bits & 0x8000)
                return { scale((bits >> 10) & 31, 31), scale((bits >> 5) & 31, 31),
                    b ? scale(bits & 31, 31) : scale((bits >> 1) & 15, 15), 255.0f };
            return { scale((bits >> 8) & 15, 15), scale((bits >> 4) & 15, 15),
                b ? scale(bits & 15, 15) : scale((bits >> 1) & 7, 7), scale((bits >> 12) & 7, 7) };
        }

        uint32_t Morton(uint32_t x, uint32_t y)
        {
            uint32_t out = 0;
            for (uint32_t i = 0; i < 16; i++)
                out |= ((y >> i) & 1) << (2 * i) | ((x >> i) & 1) << (2 * i + 1);
            return out;
        }

        bool Decode(int32_t format, const uint8_t* pixels, size_t size, uint32_t width, uint32_t height, Image& out)
        {
            const size_t count = size_t(width) * height;
            std::vector<uint8_t> rgba;
            switch (format)
            {
            case 2: // ARGB4444
            case 13: // RGBA4444
                if (size < count * 2)
                    return false;
                rgba.resize(count * 4);
                for (size_t i = 0; i < count; i++)
                {
                    const uint16_t v = Le16(pixels + 2 * i);
                    const uint8_t n[4] = { uint8_t(v >> 12 & 15), uint8_t(v >> 8 & 15), uint8_t(v >> 4 & 15),
                        uint8_t(v & 15) };
                    for (int c = 0; c < 4; c++)
                        rgba[i * 4 + size_t(c)] = uint8_t(17 * n[format == 13 ? c : (c + 1) % 4]);
                }
                break;
            case 3: // RGB24
                if (size < count * 3)
                    return false;
                rgba.resize(count * 4);
                for (size_t i = 0; i < count; i++)
                    std::memcpy(&rgba[i * 4], pixels + i * 3, 3), rgba[i * 4 + 3] = 255;
                break;
            case 4: // RGBA32
                if (size < count * 4)
                    return false;
                rgba.assign(pixels, pixels + count * 4);
                break;
            case 32: // PVRTC RGB 4 bits
            case 33: // PVRTC RGBA 4 bits
                rgba = DecodePvrtc4(pixels, size, width, height);
                break;
            case 34: // ETC1
                rgba = DecodeEtc1(pixels, uint32_t(std::min<size_t>(size, UINT32_MAX)), width, height);
                break;
            default: return false;
            }
            if (rgba.size() != count * 4)
                return false;
            out = { width, height, std::vector<uint32_t>(count) };
            for (uint32_t y = 0; y < height; y++) // bottom row first
                std::memcpy(&out.rgba[size_t(y) * width], &rgba[size_t(height - 1 - y) * width * 4], size_t(width) * 4);
            return true;
        }

        // The objects of `classId` named `name` in `path`, their fields after the name.
        template <typename Visit>
        bool Find(const Disc& disc, const std::string& path, int32_t classId, const std::string& name, Visit&& visit)
        {
            const std::vector<uint8_t> file = ReadFile(disc, path);
            bool little = true;
            for (const Object& object : Objects(file, little))
            {
                if (object.classId != classId)
                    continue;
                Fields fields{ object.data, little };
                if (const std::optional<std::string> found = fields.String(); found && *found == name && visit(fields))
                    return true;
            }
            return false;
        }
    }

    Disc ZipDisc(std::function<bool(uint64_t offset, size_t size, uint8_t* out)> read, uint64_t size)
    {
        struct Zip
        {
            std::function<bool(uint64_t, size_t, uint8_t*)> read;
            std::map<std::string, ZipEntry> entries;
            std::mutex mutex;
            std::string cachedName; // the last file unpacked: a serialized file is read in a few calls
            std::vector<uint8_t> cached;

            bool Unpack(const std::string& name)
            {
                if (name == cachedName)
                    return true;
                const auto it = entries.find(name);
                if (it == entries.end())
                    return false;
                const ZipEntry& e = it->second;
                uint8_t local[30];
                if (!read(e.header, sizeof(local), local) || Le32(local) != 0x04034b50)
                    return false;
                std::vector<uint8_t> packed(size_t(e.packed));
                if (!read(e.header + 30 + Le16(local + 26) + Le16(local + 28), packed.size(), packed.data()))
                    return false;
                std::vector<uint8_t> out;
                if (e.method == 0)
                    out = std::move(packed);
                else if (e.method != 8 || !lux::InflateRaw(packed.data(), packed.size(), out, size_t(e.size) + 1))
                    return false;
                if (out.size() != e.size)
                    return false;
                cachedName = name, cached = std::move(out);
                return true;
            }
        };
        auto zip = std::make_shared<Zip>();
        zip->read = std::move(read);
        // The end record is in the last 64 KB (its comment is at most 65535 bytes).
        const uint64_t tail = std::min<uint64_t>(size, 65557);
        std::vector<uint8_t> end(static_cast<size_t>(tail));
        if (tail >= 22 && zip->read(size - tail, end.size(), end.data()))
            for (size_t at = end.size() - 22; at != size_t(-1); at--)
            {
                if (Le32(&end[at]) != 0x06054b50)
                    continue;
                const uint32_t length = Le32(&end[at + 12]), offset = Le32(&end[at + 16]);
                std::vector<uint8_t> directory(length);
                if (uint64_t(offset) + length > size || !zip->read(offset, directory.size(), directory.data()))
                    break;
                for (size_t p = 0; p + 46 <= directory.size() && Le32(&directory[p]) == 0x02014b50;)
                {
                    const size_t nameLength = Le16(&directory[p + 28]);
                    if (p + 46 + nameLength > directory.size())
                        break;
                    ZipEntry e{ Le32(&directory[p + 42]), Le32(&directory[p + 20]), Le32(&directory[p + 24]),
                        Le16(&directory[p + 10]) };
                    zip->entries[std::string(reinterpret_cast<const char*>(&directory[p + 46]), nameLength)] = e;
                    p += 46 + nameLength + Le16(&directory[p + 30]) + Le16(&directory[p + 32]);
                }
                break;
            }
        return {
            [zip](const std::string& name) -> uint64_t {
                const auto it = zip->entries.find(name);
                return it != zip->entries.end() ? it->second.size : 0;
            },
            [zip](const std::string& name, uint64_t offset, size_t count, uint8_t* out) {
                std::lock_guard lock(zip->mutex);
                if (!zip->Unpack(name) || offset > zip->cached.size() || count > zip->cached.size() - offset)
                    return false;
                std::memcpy(out, zip->cached.data() + offset, count);
                return true;
            },
            [zip]() {
                std::vector<std::string> names;
                for (const auto& [name, entry] : zip->entries)
                    names.push_back(name);
                return names;
            },
        };
    }

    std::vector<uint8_t> ReadFile(const Disc& disc, const std::string& path)
    {
        std::vector<uint8_t> out;
        auto append = [&](const std::string& name) {
            const uint64_t size = disc.size(name);
            if (size == 0 || size > (uint64_t(256) << 20) || out.size() + size > (uint64_t(512) << 20))
                return false;
            const size_t at = out.size();
            out.resize(at + size_t(size));
            if (disc.read(name, 0, size_t(size), out.data() + at))
                return true;
            out.resize(at);
            return false;
        };
        if (!append(path))
            for (int part = 0; append(path + ".split" + std::to_string(part)); part++)
            {}
        return out;
    }

    std::vector<Object> Objects(std::span<const uint8_t> file, bool& littleEndian)
    {
        // Format 9: the header (metadata size, file size, format, data offset, big-endian 4 bytes each), the byte order
        // (0: little-endian), three reserved bytes, then the metadata in that order: the engine's version, the platform,
        // the types, a reserved word and the table of objects.
        if (file.size() < 20 || Be32(&file[8]) != 9 || Be32(&file[4]) != file.size())
            return {};
        const uint32_t dataOffset = Be32(&file[12]);
        const bool little = file[16] == 0;
        littleEndian = little;
        const auto word = [&](size_t at) { return little ? Le32(&file[at]) : Be32(&file[at]); };
        size_t at = 20;
        if (!CString(file, at) || at + 8 > file.size())
            return {};
        const uint32_t types = word(at + 4);
        at += 8;
        for (uint32_t i = 0; i < types; i++)
        {
            at += 4; // the class
            if (at > file.size() || !SkipTypeNode(file, at, little, 0))
                return {};
        }
        if (at + 8 > file.size())
            return {};
        const uint32_t count = word(at + 4);
        at += 8;
        if (count > (file.size() - at) / 20)
            return {};
        std::vector<Object> objects;
        objects.reserve(count);
        for (uint32_t i = 0; i < count; i++, at += 20)
        {
            const uint64_t start = uint64_t(dataOffset) + word(at + 4), size = word(at + 8);
            if (start > file.size() || size > file.size() - start)
                return {};
            const uint16_t classId = little ? Le16(&file[at + 16]) : uint16_t(file[at + 16] << 8 | file[at + 17]);
            objects.push_back({ int32_t(int16_t(classId)), file.subspan(size_t(start), size_t(size)) });
        }
        return objects;
    }

    bool Picture(const Disc& disc, const std::string& path, const std::string& name, Image& out)
    {
        return Find(disc, path, 28, name, [&](Fields& f) {
            const auto width = f.Int(), height = f.Int(), complete = f.Int(), format = f.Int();
            if (!width || !height || !format || *width <= 0 || *height <= 0 || *width > 8192 || *height > 8192)
                return false;
            // The flags (mipmaps, readable, read allowed), the image count, the dimension, the sampler settings (filter,
            // anisotropy, mip bias, wrap), the lightmap format and the colour space, then the levels.
            f.at += 4 + 8 * 4;
            const auto size = f.Int();
            if (!size || *size < 0 || !f.Has(size_t(*size)))
                return false;
            (void)complete;
            return Decode(*format, f.data.data() + f.at, size_t(*size), uint32_t(*width), uint32_t(*height), out);
        });
    }

    std::optional<Sound> FindSound(const Disc& disc, const std::string& path, const std::string& name)
    {
        std::optional<Sound> sound;
        Find(disc, path, 83, name, [&](Fields& f) {
            // The format, the type, the flags (3D, hardware), the stream mode, then the sound.
            f.Int();
            const auto type = f.Int();
            f.at += 8;
            const auto size = f.Int();
            if (!type || !size || *size <= 0 || !f.Has(size_t(*size)))
                return false;
            sound = Sound{ *type, { f.data.data() + f.at, f.data.data() + f.at + *size } };
            return true;
        });
        return sound;
    }

    std::vector<uint8_t> DecodePvrtc4(const uint8_t* blocks, size_t size, uint32_t width, uint32_t height)
    {
        if (width != height || width < 8 || (width & (width - 1)) != 0 || size < size_t(width) * height / 2)
            return {};
        const uint32_t n = width / 4; // blocks per side
        std::vector<std::array<float, 4>> a(size_t(n) * n), b(size_t(n) * n);
        std::vector<uint32_t> modulation(size_t(n) * n);
        std::vector<uint8_t> punchThrough(size_t(n) * n);
        for (uint32_t y = 0; y < n; y++)
            for (uint32_t x = 0; x < n; x++)
            {
                const uint8_t* block = blocks + size_t(Morton(x, y)) * 8;
                const uint32_t colours = Le32(block + 4), i = y * n + x;
                modulation[i] = Le32(block);
                punchThrough[i] = colours & 1;
                a[i] = PvrtcColour(colours & 0xFFFF, false);
                b[i] = PvrtcColour(colours >> 16, true);
            }
        std::vector<uint8_t> out(size_t(width) * height * 4);
        for (uint32_t py = 0; py < height; py++)
            for (uint32_t px = 0; px < width; px++)
            {
                // The two colours are bilinear between the centres of the four blocks around the pixel.
                const float fx = (float(px) - 2.0f) / 4.0f, fy = (float(py) - 2.0f) / 4.0f;
                const float x0 = std::floor(fx), y0 = std::floor(fy), tx = fx - x0, ty = fy - y0;
                std::array<float, 4> ca{}, cb{};
                for (int corner = 0; corner < 4; corner++)
                {
                    const uint32_t bx = uint32_t(int64_t(x0) + (corner & 1) + n) % n;
                    const uint32_t by = uint32_t(int64_t(y0) + (corner >> 1) + n) % n;
                    const float weight = ((corner & 1) ? tx : 1 - tx) * ((corner >> 1) ? ty : 1 - ty);
                    for (int c = 0; c < 4; c++)
                        ca[size_t(c)] += a[by * n + bx][size_t(c)] * weight,
                            cb[size_t(c)] += b[by * n + bx][size_t(c)] * weight;
                }
                const uint32_t i = (py / 4) * n + px / 4;
                const uint32_t v = (modulation[i] >> (2 * ((py % 4) * 4 + px % 4))) & 3;
                static constexpr float Standard[4] = { 0.0f, 3.0f / 8, 5.0f / 8, 1.0f },
                                       Punch[4] = { 0.0f, 0.5f, 0.5f, 1.0f };
                const float f = punchThrough[i] ? Punch[v] : Standard[v];
                uint8_t* p = &out[(size_t(py) * width + px) * 4];
                for (int c = 0; c < 4; c++)
                    p[c] =
                        uint8_t(std::clamp(ca[size_t(c)] + (cb[size_t(c)] - ca[size_t(c)]) * f + 0.5f, 0.0f, 255.0f));
                if (punchThrough[i] && v == 2)
                    p[3] = 0;
            }
        return out;
    }
}
