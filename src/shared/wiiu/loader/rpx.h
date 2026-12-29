#pragma once
// A Wii U executable (RPX): a big-endian 32-bit PowerPC ELF whose sections may be zlib streams, with the console's own
// section types for its imports, checksums and file information.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wiiu::loader
{
    constexpr uint32_t SectionProgbits = 1, SectionSymbols = 2, SectionStrings = 3, SectionRelocations = 4,
                       SectionZeroed = 8, SectionImports = 0x80000002, SectionFileInfo = 0x80000004;
    constexpr uint32_t FlagAllocated = 2, FlagCode = 4;

    struct Section
    {
        std::string name;
        uint32_t type = 0, flags = 0, address = 0, size = 0, link = 0, info = 0;
        std::vector<uint8_t> data; // inflated; empty for a zeroed section
    };

    struct Symbol
    {
        uint32_t name, value, size; // name: an offset in the symbols' strings
        uint8_t type, binding;
        uint16_t section;
    };
    constexpr uint8_t SymbolFunction = 2, SymbolSection = 3, SymbolFile = 4, BindingLocal = 0;

    struct Relocation
    {
        uint32_t address, symbol;
        int32_t addend;
        uint8_t type;
    };

    struct Rpx
    {
        uint32_t entry = 0;
        uint32_t stackSize = 0, smallData = 0, smallData2 = 0; // from the file information section
        uint64_t fingerprint = 0;                              // of the whole file: which version this is
        std::vector<Section> sections;
        std::vector<Symbol> symbols;
        std::vector<Relocation> relocations;
        uint32_t strings = 0; // the symbols' string section

        std::string_view Name(const Symbol& symbol) const;
    };

    bool ReadRpx(const uint8_t* data, size_t size, Rpx& out, std::string& error);

    inline uint32_t Read32(const uint8_t* p)
    {
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }
    inline uint16_t Read16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
    inline void Write32(uint8_t* p, uint32_t value)
    {
        p[0] = uint8_t(value >> 24);
        p[1] = uint8_t(value >> 16);
        p[2] = uint8_t(value >> 8);
        p[3] = uint8_t(value);
    }
    inline void Write16(uint8_t* p, uint16_t value)
    {
        p[0] = uint8_t(value >> 8);
        p[1] = uint8_t(value);
    }
} // namespace wiiu::loader
