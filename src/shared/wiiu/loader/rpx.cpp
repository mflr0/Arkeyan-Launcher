#include "shared/wiiu/loader/rpx.h"
#include <cstring>
#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.c>

namespace wiiu::loader
{
    namespace
    {
        constexpr uint32_t FlagDeflated = 0x08000000;
        constexpr uint32_t LargestSection = 256u << 20;

        bool Fits(uint64_t offset, uint64_t length, size_t size) { return offset <= size && length <= size - offset; }

        std::string_view Text(const std::vector<uint8_t>& strings, uint32_t offset)
        {
            if (offset >= strings.size())
                return {};
            const char* start = reinterpret_cast<const char*>(strings.data()) + offset;
            return { start, strnlen(start, strings.size() - offset) };
        }

        uint64_t Fingerprint(const uint8_t* data, size_t size) // FNV-1a
        {
            uint64_t hash = 0xCBF29CE484222325ull;
            for (size_t i = 0; i < size; i++)
                hash = (hash ^ data[i]) * 0x100000001B3ull;
            return hash;
        }
    } // namespace

    std::string_view Rpx::Name(const Symbol& symbol) const { return Text(sections[strings].data, symbol.name); }

    bool ReadRpx(const uint8_t* data, size_t size, Rpx& out, std::string& error)
    {
        out = {};
        auto fail = [&error](std::string text) {
            error = std::move(text);
            return false;
        };
        if (size < 52 || memcmp(data, "\x7F\x45\x4C\x46\x01\x02", 6) != 0 || Read16(data + 18) != 20)
            return fail("not a Wii U executable (a 32-bit big-endian PowerPC ELF)");
        out.entry = Read32(data + 24);
        out.fingerprint = Fingerprint(data, size);
        const uint32_t table = Read32(data + 32), entrySize = Read16(data + 46), count = Read16(data + 48),
                       names = Read16(data + 50);
        if (entrySize < 40 || !Fits(table, uint64_t(entrySize) * count, size) || names >= count)
            return fail("the section table is cut short");
        std::vector<uint32_t> nameOffsets(count);
        out.sections.resize(count);
        for (uint32_t i = 0; i < count; i++)
        {
            const uint8_t* header = data + table + size_t(i) * entrySize;
            Section& section = out.sections[i];
            nameOffsets[i] = Read32(header);
            section.type = Read32(header + 4);
            section.flags = Read32(header + 8);
            section.address = Read32(header + 12);
            const uint32_t offset = Read32(header + 16);
            section.size = Read32(header + 20);
            section.link = Read32(header + 24);
            section.info = Read32(header + 28);
            if (section.type == 0 || section.type == SectionZeroed || section.size == 0)
                continue;
            const uint32_t stored = section.size;
            if (!Fits(offset, stored, size))
                return fail("section " + std::to_string(i) + " is cut short");
            if ((section.flags & FlagDeflated) == 0)
            {
                section.data.assign(data + offset, data + offset + stored);
                continue;
            }
            section.size = stored >= 4 ? Read32(data + offset) : 0;
            if (section.size == 0 || section.size > LargestSection)
                return fail("section " + std::to_string(i) + " has no usable size");
            section.data.resize(section.size);
            mz_ulong length = section.size;
            if (mz_uncompress(section.data.data(), &length, data + offset + 4, stored - 4) != MZ_OK ||
                length != section.size)
                return fail("section " + std::to_string(i) + " is damaged");
        }
        for (uint32_t i = 0; i < count; i++)
            out.sections[i].name = Text(out.sections[names].data, nameOffsets[i]);

        for (const Section& section : out.sections)
        {
            const uint8_t* bytes = section.data.data();
            if (section.type == SectionFileInfo && section.data.size() >= 0x30)
            {
                out.smallData = Read32(bytes + 0x24);
                out.smallData2 = Read32(bytes + 0x28);
                out.stackSize = Read32(bytes + 0x2C);
            }
            if (section.type == SectionSymbols)
            {
                if (section.link >= count)
                    return fail("the symbols have no names");
                out.strings = section.link;
                out.symbols.reserve(section.data.size() / 16);
                for (size_t at = 0; at + 16 <= section.data.size(); at += 16)
                    out.symbols.push_back({ Read32(bytes + at), Read32(bytes + at + 4), Read32(bytes + at + 8),
                        uint8_t(bytes[at + 12] & 15), uint8_t(bytes[at + 12] >> 4), Read16(bytes + at + 14) });
            }
        }
        if (out.symbols.empty())
            return fail("no symbols");
        for (const Section& section : out.sections)
        {
            if (section.type != SectionRelocations)
                continue;
            const uint8_t* bytes = section.data.data();
            out.relocations.reserve(out.relocations.size() + section.data.size() / 12);
            for (size_t at = 0; at + 12 <= section.data.size(); at += 12)
            {
                const uint32_t info = Read32(bytes + at + 4);
                if (info >> 8 >= out.symbols.size())
                    return fail("a relocation names no symbol");
                out.relocations.push_back(
                    { Read32(bytes + at), info >> 8, int32_t(Read32(bytes + at + 8)), uint8_t(info) });
            }
        }
        return true;
    }
} // namespace wiiu::loader
