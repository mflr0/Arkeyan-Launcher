// "Ask for this version" (launcher/edition_file.h) on invented code: another build of the same functions, its data moved,
// has the same places and hashes; one changed instruction changes its function's line only.
#include "launcher/edition_file.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <image.h>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;
#define EXPECT(cond)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            g_failures++;                                                                                              \
            printf("FAIL line %d: %s\n", __LINE__, #cond);                                                             \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t Base = 0x82000000, Code = 0x100, Pdata = 0x200, Data = 0x300, Size = 0x400;

    void Put(Image& image, uint32_t offset, std::initializer_list<uint32_t> words)
    {
        for (uint32_t word : words)
        {
            for (int i = 0; i < 4; i++)
                image.data[offset + i] = uint8_t(word >> (24 - 8 * i));
            offset += 4;
        }
    }

    // Three functions: the first, listed in .pdata, loads a data address, calls the second and has a jump table; the
    // second is only called; the third only held in the data.
    Image Build(uint32_t dataAt, uint32_t compared, uint32_t firstCase = Base + Code + 8)
    {
        Image image;
        image.base = Base;
        image.size = Size;
        image.data = std::make_unique<uint8_t[]>(Size);
        Put(image, Code,
            { 0x3D608200, 0x396B0000 | dataAt, 0x2C030000 | compared, 0x48000015, 0x4E800420, 0, 0, 0, // 0x82000100
                0x38600001, 0x4E800020, 0, // 0x82000120
                0x38600002, 0x4E800020 }); // 0x8200012C
        Put(image, Pdata, { Base + Code, 0x40000000 | 5 << 8 });
        Put(image, Data, { Base + Code + 0x2C });
        Put(image, dataAt, { firstCase, Base + dataAt }); // the jump table, then a pointer to data
        image.Map(".text", Code, 0x34, SectionFlags_Code, &image.data[Code]);
        image.Map(".pdata", Pdata, 8, SectionFlags_Data, &image.data[Pdata]);
        image.Map("\x80 sevens.", Data, 0x100, SectionFlags_Data, &image.data[Data]);
        return image;
    }

    // Field `field` of the line of the function at `address`.
    std::string Field(const CodeMap& map, const std::string& address, int field)
    {
        size_t at = map.text.find("\n" + address + " ");
        if (at == std::string::npos)
            return "no line";
        const std::string line = map.text.substr(at + 1, map.text.find('\n', at + 1) - at - 1);
        size_t from = 0;
        while (field-- > 0)
            from = line.find(' ', from) + 1;
        return line.substr(from, line.find(' ', from) - from);
    }
}

int RunEditionFileTests()
{
    const CodeMap ours = MapCode(Build(0x310, 7)), moved = MapCode(Build(0x350, 7)), changed = MapCode(Build(0x310, 8));
    EXPECT(ours.functions.starts_with("Functions: 3, places "));
    EXPECT(ours.text.find("\n.text 82000100 34 ") != std::string::npos);
    EXPECT(ours.text.find("\n??sevens 82000300 100 ") != std::string::npos);
    EXPECT(Field(ours, "82000100", 1) == "5" && Field(ours, "82000120", 1) == "2" && Field(ours, "8200012C", 1) == "2");
    EXPECT(Field(ours, "82000100", 3) == "82000120" && Field(ours, "82000100", 4) == "82000310");
    EXPECT(Field(ours, "82000100", 5) != "-" && Field(ours, "82000120", 5) == "-");

    EXPECT(moved.functions == ours.functions);
    EXPECT(Field(moved, "82000100", 2) == Field(ours, "82000100", 2) && Field(moved, "82000100", 4) == "82000350");

    EXPECT(Field(moved, "82000100", 5) == Field(ours, "82000100", 5));
    EXPECT(Field(MapCode(Build(0x310, 7, Base + Code + 12)), "82000100", 5) != Field(ours, "82000100", 5));

    EXPECT(changed.functions == ours.functions);
    EXPECT(Field(changed, "82000100", 2) != Field(ours, "82000100", 2));
    EXPECT(Field(changed, "82000120", 2) == Field(ours, "82000120", 2));

    printf("Edition file: %d failures\n", g_failures);
    return g_failures;
}
