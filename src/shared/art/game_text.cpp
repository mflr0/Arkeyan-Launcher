// See game_text.h. The tables and how they were found: docs/runtime/host/figures.md ("Upgrades"), the dump tool
// tools/toy_tables.py (the same reading, in Python).
#include "game_text.h"
#include "alchemy_archive.h"
#include "lux_images.h"
#include "../collection/catalogue.h"
#include "../collection/datadir.h"
#include "../collection/upgrades.h"
#include "../figures/figure_tag.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>

namespace art
{
    namespace
    {
        // Where each entry of a toy's upgrade list goes [V] (the games' menus): { bit in the editors' bits
        // (collection::EditorBits), group (collection::UpgradePath), index in the price list }. A Skylander's 12: 4 basic
        // upgrades, 3 for each path, the Soul Gem, the Wow Pow (a repose figure's, bit 10). A swapper half's 8 (Swap Force
        // and later): 3 basic, 2 for each path, the Soul Gem, one after the other from bit 2 [V: Swap Force's menu].
        struct Slot
        {
            int bit, path, price;
        };
        constexpr Slot Slots[] = { { 2, 0, 0 }, { 3, 0, 1 }, { 4, 0, 2 }, { 5, 0, 3 }, { 6, 1, 4 }, { 7, 1, 5 },
            { 8, 1, 6 }, { 6, 2, 4 }, { 7, 2, 5 }, { 8, 2, 6 }, { 9, 3, 7 }, { 10, 4, 8 } };
        constexpr Slot HalfSlots[] = { { 2, 0, 0 }, { 3, 0, 1 }, { 4, 0, 2 }, { 5, 1, 3 }, { 6, 1, 4 }, { 5, 2, 3 },
            { 6, 2, 4 }, { 7, 3, 5 } };
        // The prices when the disc's own table is not read (Trap Team: not found in its data [?]): Giants'
        // Minion_UpgradeCosts, and a half's as Swap Force's halves have them (their character data, [V]).
        constexpr int Prices[] = { 500, 700, 900, 1200, 1700, 2200, 3000, 4000, 5000 };
        constexpr int HalfPrices[] = { 300, 800, 1000, 1500, 2000, 3500 };

        // The disc's language names (Alchemy's packs, Lux's text folders) as the two-letter codes the texts are keyed by.
        std::string LanguageCode(std::string name)
        {
            std::transform(
                name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            static const std::pair<const char*, const char*> Codes[] = { { "english", "en" }, { "eng", "en" },
                { "french", "fr" }, { "fre", "fr" }, { "german", "de" }, { "ger", "de" }, { "spanish", "es" },
                { "spa", "es" }, { "italian", "it" }, { "ita", "it" }, { "dutch", "nl" }, { "dut", "nl" },
                { "portuguese", "pt" }, { "por", "pt" }, { "swedish", "sv" }, { "swe", "sv" }, { "norwegian", "no" },
                { "nor", "no" }, { "danish", "da" }, { "dan", "da" }, { "finnish", "fi" }, { "fin", "fi" } };
            for (const auto& [from, to] : Codes)
                if (name == from)
                    return to;
            return name.size() == 2 ? name : std::string(); // Swap Force and later name their files by the code itself
        }

        uint32_t Be32(const std::vector<uint8_t>& b, size_t at)
        {
            return at + 4 <= b.size() ? uint32_t(b[at]) << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3] : 0;
        }

        std::vector<uint8_t> ReadAll(const Disc& disc, const std::string& path)
        {
            uint64_t size = disc.size(path);
            if (size == 0 || size > (512ull << 20)) // before allocating: the size comes from the disc's directory
                return {};
            std::vector<uint8_t> bytes(static_cast<size_t>(size));
            if (!disc.read(path, 0, bytes.size(), bytes.data()))
                return {};
            return bytes;
        }

        void AppendUtf8(std::string& out, uint32_t c)
        {
            if (c < 0x80)
                out += char(c);
            else if (c < 0x800)
                out += char(0xC0 | c >> 6), out += char(0x80 | (c & 0x3F));
            else if (c < 0x10000)
                out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 0x3F)), out += char(0x80 | (c & 0x3F));
            else
                out += char(0xF0 | c >> 18), out += char(0x80 | (c >> 12 & 0x3F)), out += char(0x80 | (c >> 6 & 0x3F)),
                    out += char(0x80 | (c & 0x3F));
        }

        // The texts by language code, the empty ones left out.
        collection::Json Texts(const std::map<std::string, std::string>& byLanguage)
        {
            collection::Json out = collection::Json::Object();
            for (const auto& [language, text] : byLanguage)
                if (!text.empty())
                    out.Set(language, text);
            return out;
        }

        collection::Json Item(int bit, int path, int price, collection::Json name, collection::Json description,
            int year = -1, const std::string& icon = {})
        {
            collection::Json item = collection::Json::Object();
            item.Set("bit", bit);
            item.Set("path", path);
            item.Set("price", price);
            item.Set("name", std::move(name));
            item.Set("description", std::move(description));
            if (year >= 0)
                item.Set("year", year);
            if (!icon.empty())
                item.Set("icon", icon);
            return item;
        }

        collection::Json Entry(
            int index, int price, collection::Json name, collection::Json description, const std::string& icon = {})
        {
            return Item(Slots[index].bit, Slots[index].path, price, std::move(name), std::move(description), -1, icon);
        }

        // Writes `file` to `out` (a temporary file renamed over).
        bool WriteFile(const collection::Json& file, const std::filesystem::path& out)
        {
            std::string text = file.Dump(), target = datadir::Text(out), temporary = target + ".part";
            {
                std::ofstream stream(std::filesystem::path(temporary), std::ios::binary | std::ios::trunc);
                stream.write(text.data(), std::streamsize(text.size()));
                if (!stream.good())
                    return false;
            }
            return SDL_RenamePath(temporary.c_str(), target.c_str());
        }

        // --- Giants [Alchemy] -----------------------------------------------------------------------------------------

        // An archive, read from the disc as its entries are asked for.
        struct Archive
        {
            std::optional<alchemy::IgaArchive> iga;

            bool Open(const Disc& disc, const std::string& path)
            {
                uint64_t size = disc.size(path);
                iga = size == 0
                          ? std::nullopt
                          : alchemy::IgaArchive::Open([&disc, path](uint64_t offset, size_t count,
                                                          uint8_t* out) { return disc.read(path, offset, count, out); },
                                size);
                return iga.has_value();
            }

            std::optional<alchemy::IgzFile> Entry(const std::string& name) const
            {
                if (!iga)
                    return std::nullopt;
                std::optional<size_t> index = iga->Find(name);
                return index ? alchemy::IgzFile::Parse(iga->Read(*index)) : std::nullopt;
            }

            // The entries whose name (lower case, '/' separators) ends with `suffix`.
            std::vector<size_t> Ending(std::string_view suffix) const
            {
                std::vector<size_t> out;
                for (size_t i = 0; iga && i < iga->Count(); i++)
                {
                    std::string name = iga->Name(i);
                    std::transform(name.begin(), name.end(), name.begin(),
                        [](unsigned char c) { return c == '\\' ? '/' : char(std::tolower(c)); });
                    if (name.ends_with(suffix))
                        out.push_back(i);
                }
                return out;
            }
        };

        struct Script
        {
            const alchemy::IgzFile& z;
            std::vector<uint64_t> objects;

            explicit Script(const alchemy::IgzFile& file) : z(file), objects(file.ObjectOffsets()) {}

            std::optional<uint64_t> At(uint32_t pointer) const
            {
                return pointer != 0 ? z.Pointer(pointer) : std::nullopt;
            }
            std::string Text(uint32_t pointer) const
            {
                std::optional<uint64_t> at = At(pointer);
                return at ? z.String(*at) : std::string();
            }
            // A ScriptSet's members (file offsets).
            std::vector<uint64_t> Items(uint64_t set) const
            {
                std::vector<uint64_t> out;
                std::optional<uint64_t> list = At(z.Word(set, 6));
                std::optional<uint64_t> data = list ? At(z.Word(*list, 5)) : std::nullopt;
                if (!list || !data)
                    return out;
                const uint32_t count = z.Word(*list, 2);
                for (uint32_t i = 0; i < count && i < 4096; i++)
                    if (std::optional<uint64_t> item = At(z.Be32(*data + 4 * i)))
                        out.push_back(*item);
                return out;
            }
            std::optional<uint64_t> Set(const std::string& name) const
            {
                for (uint64_t o : objects)
                    if (z.TypeName(o) == "ScriptSet" && Text(z.Word(o, 2)) == name)
                        return o;
                return std::nullopt;
            }
        };

        // A language pack (ENGLISH.pak...): every string, UTF-16, in the order of its archive's StringInfo objects.
        std::vector<std::string> PakTexts(const alchemy::IgzFile& pak)
        {
            std::vector<std::string> out;
            for (uint64_t o : pak.ObjectOffsets())
            {
                if (pak.TypeName(o) != "LanguagePackInfo")
                    continue;
                std::optional<uint64_t> block = pak.Pointer(pak.Word(o, 7));
                size_t size = pak.Word(o, 6) & 0xFFFFFFF;
                const std::vector<uint8_t>& b = pak.Bytes();
                if (!block || *block + size > b.size())
                    break;
                const size_t start = *block, end = start + size;
                std::string text;
                for (size_t i = start; i + 1 < end; i += 2)
                {
                    uint32_t c = uint32_t(b[i]) << 8 | b[i + 1];
                    if (c >= 0xD800 && c <= 0xDBFF && i + 3 < *block + size)
                    {
                        uint32_t low = uint32_t(b[i + 2]) << 8 | b[i + 3];
                        if (low >= 0xDC00 && low <= 0xDFFF)
                        {
                            c = 0x10000 + ((c - 0xD800) << 10) + low - 0xDC00;
                            i += 2;
                        }
                    }
                    if (c >= 0xD800 && c <= 0xDFFF)
                        c = 0xFFFD;
                    if (c == 0)
                        out.push_back(std::move(text)), text.clear();
                    else
                        AppendUtf8(text, c);
                }
                out.push_back(std::move(text));
                break;
            }
            return out;
        }

        // Giants and Trap Team [Alchemy]: each toy's archive calls the macro that defines it ("Portal - Define Minion";
        // Trap Team's "Portal - Define - Minion", and "Portal - Define - Swap Force Bottom" for a swapper's legs) with
        // its upgrades' names and descriptions as string sets, in the order of `Slots` (a swapper half's: `HalfSlots`,
        // Trap Team's "upgrade 1, 2, 3, 4a, 5a, 4b, 5b, soul gem"), and its paths' names and descriptions. An upgrade
        // with no name in any language is one the game does not have (Trap Team leaves some Wow Pows empty). The
        // prices: global.bld's Minion_UpgradeCosts (Giants); Trap Team's table is not found, so its prices are Giants' [?].
        // The pictures: "unlock images", sprites in the same order, each pointing to the texture it draws (an
        // AnimatableTextureDataInfo named by its source path, "Models/.../AirDragon_Up1.png"), an entry of the .arc next
        // to the .bld; kept as "<archive>.<texture>" ("000_airdragon.airdragon_up1") [V: every toy of both discs].
        int MinionUpgrades(const collection::Json& manifest, const Disc& disc, collection::Json& toys)
        {
            // The prices: global.bld's ScriptSet of ValueInfo (value at word 8).
            std::vector<int> prices(std::begin(Prices), std::end(Prices));
            if (const collection::Json& costs = manifest["costs"]; costs.IsObject())
            {
                Archive global;
                std::optional<alchemy::IgzFile> level =
                    global.Open(disc, costs["archive"].AsString()) ? global.Entry("level.bld") : std::nullopt;
                if (!level)
                    return 0;
                Script script(*level);
                prices.clear();
                if (std::optional<uint64_t> set = script.Set(costs["set"].AsString()))
                    for (uint64_t value : script.Items(*set))
                        prices.push_back(int(level->Word(value, 8)));
                if (prices.size() != std::size(Prices))
                    return 0;
            }
            std::vector<std::string> macroNames;
            for (const collection::Json& name : manifest["macros"].Items())
                macroNames.push_back(name.AsString());
            if (macroNames.empty())
                macroNames.push_back("Portal - Define Minion");

            int count = 0;
            for (const auto& [type, path] : manifest["archives"].Members())
            {
                Archive archive;
                std::optional<alchemy::IgzFile> z =
                    archive.Open(disc, path.AsString()) ? archive.Entry("level.bld") : std::nullopt;
                if (!z)
                    continue;
                Script script(*z);
                std::vector<uint64_t> infos; // StringInfo objects, in file order: the language packs follow it
                for (uint64_t o : script.objects)
                    if (z->TypeName(o) == "StringInfo")
                        infos.push_back(o);
                std::map<std::string, std::vector<std::string>> packs;
                for (const auto& [language, pak] : manifest["languages"].Members())
                    if (std::optional<alchemy::IgzFile> file = archive.Entry(pak.AsString() + ".pak"))
                        packs[language] = PakTexts(*file);
                auto text = [&](uint64_t info) {
                    size_t index = std::lower_bound(infos.begin(), infos.end(), info) - infos.begin();
                    std::map<std::string, std::string> out;
                    for (const auto& [language, texts] : packs)
                        if (index < infos.size() && infos[index] == info && index < texts.size())
                            out[language] = texts[index];
                    return Texts(out);
                };
                // The toy's defining call: its parameters that are references (a string or a set).
                std::map<std::string, uint64_t> params;
                for (uint64_t op : script.objects)
                {
                    if (z->TypeName(op) != "OpMacroParameter" || (z->Word(op, 6) & 0x80000000) != 0)
                        continue;
                    std::optional<uint64_t> macro = script.At(z->Word(op, 14)), value = script.At(z->Word(op, 12));
                    if (!macro ||
                        std::find(macroNames.begin(), macroNames.end(), script.Text(z->Word(*macro, 2))) ==
                            macroNames.end() ||
                        !value || z->TypeName(*value) != "RHSReferenceStack")
                        continue;
                    if (std::optional<uint64_t> target = script.At(z->Word(*value, 12)))
                        params[script.Text(z->Word(op, 7))] = *target;
                }
                if (!params.contains("unlock names") || !params.contains("unlock descriptions"))
                    continue;
                std::vector<uint64_t> names = script.Items(params["unlock names"]),
                                      descriptions = script.Items(params["unlock descriptions"]),
                                      images = params.contains("unlock images") ? script.Items(params["unlock images"])
                                                                                : std::vector<uint64_t>{};
                const std::string stem = std::filesystem::path(path.AsString()).stem().string();
                auto icon = [&](size_t i) {
                    for (int word = 3; i < images.size() && word < 64; word++)
                        if (std::optional<uint64_t> data = script.At(z->Word(images[i], word));
                            data && z->TypeName(*data) == "AnimatableTextureDataInfo")
                        {
                            std::string texture = std::filesystem::path(script.Text(z->Word(*data, 2))).stem().string();
                            if (texture.empty())
                                return texture;
                            texture = stem + "." + texture;
                            std::transform(texture.begin(), texture.end(), texture.begin(),
                                [](unsigned char c) { return char(std::tolower(c)); });
                            return texture;
                        }
                    return std::string();
                };
                const bool half = names.size() == std::size(HalfSlots);
                const Slot* slots = half ? HalfSlots : Slots;
                const size_t slotCount = half ? std::size(HalfSlots) : std::size(Slots);
                collection::Json entry = collection::Json::Object(), list = collection::Json::Array(),
                                 paths = collection::Json::Array();
                for (size_t i = 0; i < names.size() && i < descriptions.size() && i < slotCount; i++)
                {
                    const Slot& slot = slots[i];
                    int price = half ? HalfPrices[slot.price] : prices[size_t(slot.price)];
                    collection::Json name = text(names[i]);
                    if (!name.Members().empty())
                        list.Push(
                            Item(slot.bit, slot.path, price, std::move(name), text(descriptions[i]), -1, icon(i)));
                }
                for (int k = 1; k <= 2; k++)
                {
                    std::string prefix = "upgrade path " + std::to_string(k);
                    if (!params.contains(prefix + " name"))
                        continue;
                    collection::Json one = collection::Json::Object();
                    one.Set("name", text(params[prefix + " name"]));
                    if (params.contains(prefix + " desc"))
                        one.Set("description", text(params[prefix + " desc"]));
                    paths.Push(std::move(one));
                }
                entry.Set("paths", std::move(paths));
                entry.Set("upgrades", std::move(list));
                toys.Set(type, std::move(entry));
                count++;
            }
            return count;
        }

        // --- Spyro's Adventure [Lux] ----------------------------------------------------------------------------------

        // A Lux text file (text/<language>/*.lxb): CRC-32 of the key -> UTF-8 text.
        std::unordered_map<uint32_t, std::string> LxbTexts(const std::vector<uint8_t>& b)
        {
            std::unordered_map<uint32_t, std::string> out;
            uint32_t count = Be32(b, 0x7C);
            for (uint32_t i = 0; i < count && 0x88 + 8 * size_t(i) <= b.size(); i++)
            {
                uint32_t key = Be32(b, 0x80 + 8 * size_t(i));
                size_t at = 0x84 + 8 * size_t(i) + size_t(int32_t(Be32(b, 0x84 + 8 * size_t(i))));
                if (at >= b.size())
                    continue;
                const uint8_t* end = static_cast<const uint8_t*>(memchr(&b[at], 0, b.size() - at));
                if (end != nullptr)
                    out[key] = std::string(reinterpret_cast<const char*>(&b[at]), reinterpret_cast<const char*>(end));
            }
            return out;
        }

        int SsaUpgrades(const collection::Json& manifest, const Disc& disc, collection::Json& toys)
        {
            std::map<std::string, std::unordered_map<uint32_t, std::string>> texts;
            for (const auto& [language, code] : manifest["languages"].Members())
            {
                std::string path = manifest["text"].AsString();
                if (size_t at = path.find("{language}"); at != std::string::npos)
                    path.replace(at, 10, code.AsString());
                texts[language] = LxbTexts(ReadAll(disc, path));
            }
            const auto& english = texts["en"];
            std::vector<uint8_t> stream;
            if (english.empty() || !lux::UnpackStream(ReadAll(disc, manifest["stream"].AsString()), stream))
                return 0;
            std::map<std::string, uint16_t> types; // the toys' English names, as the catalogue gives them
            for (const collection::Toy* toy : collection::Catalogue::Get().Accepted("ssa"))
                types[toy->name] = toy->type;
            auto text = [&](uint32_t key) {
                std::map<std::string, std::string> out;
                for (const auto& [language, table] : texts)
                    if (auto it = table.find(key); it != table.end())
                        out[language] = it->second;
                return Texts(out);
            };
            // A toy's upgrade records: 12 of 0x54 bytes (index, name key, description key, price, ...: index 0-3 basic,
            // 8 "choose your path", 4-6 twice for the two paths, 7 the Soul Gem), after its header (name key, the two
            // paths' name keys) 0x60 bytes before the first. Not 4-aligned in the stream.
            constexpr size_t Record = 0x54;
            int count = 0;
            for (size_t at = 0x60; at + 12 * Record <= stream.size(); at++)
            {
                if (Be32(stream, at) != 0 || Be32(stream, at + 12) != 500 || !english.contains(Be32(stream, at + 4)) ||
                    !english.contains(Be32(stream, at + 8)) || !english.contains(Be32(stream, at - 0x60)))
                    continue;
                auto toy = types.find(english.at(Be32(stream, at - 0x60)));
                std::vector<size_t> basic, paths, soul;
                for (size_t k = 0; k < 12; k++)
                {
                    uint32_t index = Be32(stream, at + k * Record);
                    (index < 4       ? basic
                        : index <= 6 ? paths
                        : index == 7 ? soul
                                     : basic)
                        .push_back(index == 8 ? SIZE_MAX : at + k * Record);
                }
                std::erase(basic, SIZE_MAX);
                if (toy == types.end() || basic.size() != 4 || paths.size() != 6 || soul.size() != 1 ||
                    toys.Has(std::to_string(toy->second)))
                {
                    at += 12 * Record - 1;
                    continue;
                }
                std::vector<size_t> order = basic;
                order.insert(order.end(), paths.begin(), paths.end());
                order.push_back(soul[0]);
                collection::Json entry = collection::Json::Object(), list = collection::Json::Array(),
                                 pathList = collection::Json::Array();
                // The pictures: textures "<prefix>_up1" ... of the toy's character stream, as the manifest's "pictures"
                // names it ("<stream>" or "<stream>:<prefix>"), in Slots' order [V: every toy of the disc].
                std::string picture = manifest["pictures"][std::to_string(toy->second)].AsString();
                const size_t colon = picture.find(':');
                const std::string prefix =
                    picture.empty()
                        ? picture
                        : picture.substr(0, colon) + "." + picture.substr(colon == std::string::npos ? 0 : colon + 1);
                static const char* const Suffixes[] = { "up1", "up2", "up3", "up4", "up5a", "up6a", "up7a", "up5b",
                    "up6b", "up7b", "up8" };
                for (size_t i = 0; i < order.size(); i++)
                    list.Push(Entry(int(i), int(Be32(stream, order[i] + 12)), text(Be32(stream, order[i] + 4)),
                        text(Be32(stream, order[i] + 8)),
                        prefix.empty() || i >= std::size(Suffixes) ? std::string() : prefix + "_" + Suffixes[i]));
                for (size_t k = 0; k < 2; k++)
                {
                    collection::Json one = collection::Json::Object();
                    one.Set("name", text(Be32(stream, at - 0x5C + 4 * k)));
                    pathList.Push(std::move(one));
                }
                entry.Set("paths", std::move(pathList));
                entry.Set("upgrades", std::move(list));
                toys.Set(std::to_string(toy->second), std::move(entry));
                count++;
                at += 12 * Record - 1;
            }
            return count;
        }

        // --- Swap Force and later [Alchemy] ----------------------------------------------------------------------------

        // A list object's members (file offsets): igObjectList, igNameList... keep their count at word 2 and their data at
        // word 5; an igNameList's members are { name pointer, hash } pairs (`stride` 8).
        std::vector<uint64_t> ListItems(const alchemy::IgzFile& z, uint64_t list, uint32_t stride = 4)
        {
            std::vector<uint64_t> out;
            std::optional<uint64_t> data = z.Pointer(z.Word(list, 5));
            for (uint32_t i = 0; data && i < z.Word(list, 2) && i < 0x10000; i++)
                out.push_back(*data + uint64_t(stride) * i);
            return out;
        }

        // The objects a file names (file offset -> name): its root list (ROOT) and its name list (ONAM) hold them in the
        // same order.
        std::map<uint64_t, std::string> NamedObjects(const alchemy::IgzFile& z)
        {
            std::map<uint64_t, std::string> out;
            std::vector<uint32_t> root = z.RecordWords("ROOT"), names = z.RecordWords("ONAM");
            std::optional<uint64_t> rootList = root.empty() ? std::nullopt : z.Pointer(root[0]);
            std::optional<uint64_t> nameList = names.empty() ? std::nullopt : z.Pointer(names[0]);
            if (!rootList || !nameList)
                return out;
            std::vector<uint64_t> objects = ListItems(z, *rootList), named = ListItems(z, *nameList, 8);
            for (size_t i = 0; i < objects.size() && i < named.size(); i++)
            {
                std::optional<uint64_t> object = z.Pointer(z.Be32(objects[i])), name = z.Pointer(z.Be32(named[i]));
                if (object && name)
                    out[*object] = z.String(*name);
            }
            return out;
        }

        // A language's file (<name>_<code>.lng): one igLocalizedStringDataList of { text (word 2), object (word 3), field
        // (word 4) }; the object and the field are external names, 0x80000000 | an index in the EXNM pairs { file, name }
        // (TSTR indices) whose file word has the top bit (objects) or not (fields). (object name, field) -> text.
        std::map<std::pair<std::string, std::string>, std::string> LngTexts(const alchemy::IgzFile& lng)
        {
            std::map<std::pair<std::string, std::string>, std::string> out;
            std::vector<uint32_t> pairs = lng.RecordWords("EXNM"), lngRoot = lng.RecordWords("ROOT");
            const std::vector<std::string>& strings = lng.StringTable();
            std::vector<std::string> objectNames, fieldNames;
            for (size_t i = 0; i + 1 < pairs.size(); i += 2)
                (pairs[i] & 0x80000000 ? objectNames : fieldNames)
                    .push_back(pairs[i + 1] < strings.size() ? strings[pairs[i + 1]] : std::string());
            std::optional<uint64_t> top = lngRoot.empty() ? std::nullopt : lng.Pointer(lngRoot[0]);
            std::vector<uint64_t> lists = top ? ListItems(lng, *top) : std::vector<uint64_t>();
            std::optional<uint64_t> list = lists.empty() ? std::nullopt : lng.Pointer(lng.Be32(lists[0]));
            for (uint64_t item : list ? ListItems(lng, *list) : std::vector<uint64_t>())
            {
                std::optional<uint64_t> data = lng.Pointer(lng.Be32(item));
                if (!data || lng.TypeName(*data) != "igLocalizedStringData")
                    continue;
                uint32_t objectIndex = lng.Word(*data, 3) & 0xFFFFFF, fieldIndex = lng.Word(*data, 4) & 0xFFFFFF;
                std::optional<uint64_t> text = lng.Pointer(lng.Word(*data, 2));
                if (text && objectIndex < objectNames.size() && fieldIndex < fieldNames.size())
                    out[{ objectNames[objectIndex], fieldNames[fieldIndex] }] = lng.String(*text);
            }
            return out;
        }

        // The texts of numbered objects, by number and language. The manifest's `list` file holds objects of `type` that keep
        // their number at `word`; their `field` text is in each language's file (`texts`<code>.lng).
        std::map<uint32_t, std::map<std::string, std::string>> NumberedTexts(const collection::Json& manifest,
            const Disc& disc, const char* list, std::string_view type, int word, std::string_view field)
        {
            std::map<uint32_t, std::map<std::string, std::string>> texts;
            Archive archive;
            if (!archive.Open(disc, manifest["archive"].AsString()))
                return texts;
            std::optional<alchemy::IgzFile> file = archive.Entry(manifest[list].AsString());
            if (!file)
                return texts;
            std::map<std::string, uint32_t> idByName;
            for (const auto& [object, name] : NamedObjects(*file))
                if (file->TypeName(object) == type)
                    idByName[name] = file->Word(object, word);

            const std::string prefix = manifest["texts"].AsString();
            for (size_t entry = 0; archive.iga && entry < archive.iga->Count(); entry++)
            {
                // "<prefix><code>.lng", any separator and case.
                std::string path = archive.iga->Name(entry);
                std::replace(path.begin(), path.end(), '\\', '/');
                size_t at = path.find(prefix);
                if (at == std::string::npos || path.size() < at + prefix.size() + 4 ||
                    path.compare(path.size() - 4, 4, ".lng") != 0)
                    continue;
                const std::string language = path.substr(at + prefix.size(), path.size() - 4 - at - prefix.size());
                std::optional<alchemy::IgzFile> lng = alchemy::IgzFile::Parse(archive.iga->Read(entry));
                if (!lng)
                    continue;
                for (const auto& [key, text] : LngTexts(*lng))
                    if (key.second == field)
                        if (auto id = idByName.find(key.first); id != idByName.end())
                            texts[id->second][language] = text;
            }
            return texts;
        }

        // The creation parts' names by part id (docs/runtime/host/figures.md, "The parts' names") [Imaginators]. The
        // trackers' file (LooseData/CollectibleTrackers.igz): a CCYOSLootCollectibleTracker keeps its part id (the id a
        // crystal's recipe stores) at word 36; its "CCYOSLootCollectibleTracker::_name" text in each language's file
        // (CollectibleTrackers_<code>.lng) is the part's name.
        int ImaginatorsParts(const collection::Json& manifest, const Disc& disc, collection::Json& parts)
        {
            const auto texts = NumberedTexts(
                manifest, disc, "trackers", "CCYOSLootCollectibleTracker", 36, "CCYOSLootCollectibleTracker::_name");
            for (const auto& [id, byLanguage] : texts)
                parts.Set(std::to_string(id), Texts(byLanguage));
            return int(texts.size());
        }

        // A character's upgrade tree as Swap Force and the later games keep it (its character data's
        // CSkillsUpgradeComponentData) [V: every hero's data on the three discs]: a list of groups (CSkillsUpgradePath:
        // the basic upgrades, the two paths, the Soul Gem, then one per Wow Pow, a CSkillUpgradeWowpow with its year
        // code), each a list of skills (CSkillUpgrade) with their price. Objects are named; the texts are keyed by
        // (object name, field) in each language's file. A skill's picture (its _previewImage) is a material of another
        // file, kept as "<file>.<material>" (collection::Upgrade::icon).
        struct Skill
        {
            std::string name;
            int price = 0, year = -1;
            bool wowPow = false;
            std::string icon = {};
        };
        struct Group
        {
            std::string name;
            std::vector<Skill> skills;
        };
        using Localized = std::map<std::pair<std::string, std::string>, std::map<std::string, std::string>>;

        // The upgrades.json entry of a tree. The groups by place: 0 basic (bits 2-5), 1 and 2 the paths (bits 6-8), 3 the
        // Soul Gem (bit 9; a second skill there is a Sensei's Sky-Chi, bit 10 [?]), 4 and on the Wow Pows (bit 10, one a
        // figure year). A swapper half (3 basic upgrades, 2 per path) packs them from bit 2: basic 2-4, paths 5-6, the
        // Soul Gem 7 (HalfSlots).
        std::optional<collection::Json> TreeEntry(const std::vector<Group>& groups, const Localized& texts)
        {
            if (groups.size() < 4 || groups[0].skills.empty())
                return std::nullopt;
            // A field by its class: SuperChargers and Imaginators keep the description on CUpgrade, the skill's base.
            auto text = [&](const std::string& object, const std::string& field) {
                auto found = texts.find({ object, field });
                if (found == texts.end() && field.starts_with("CSkillUpgrade::"))
                    found = texts.find({ object, "CUpgrade::" + field.substr(15) });
                std::map<std::string, std::string> kept;
                if (found != texts.end())
                    for (const auto& [language, value] : found->second)
                        if (!value.empty() && value[0] != '[') // "[Description Missing]"
                            kept[language] = value;
                return Texts(kept);
            };
            const bool half = groups[0].skills.size() == 3 && groups[1].skills.size() == 2;
            collection::Json entry = collection::Json::Object(), list = collection::Json::Array(),
                             paths = collection::Json::Array(), names = collection::Json::Object();
            for (size_t g = 0; g < groups.size(); g++)
            {
                const Group& group = groups[g];
                int path = g < 4 ? int(g) : 4;
                if (g == 1 || g == 2)
                {
                    collection::Json one = collection::Json::Object();
                    one.Set("name", text(group.name, "igNamedObject::_name"));
                    one.Set("description", text(group.name, "CSkillsUpgradePath::_description"));
                    paths.Push(std::move(one));
                }
                else if (g <= 4)
                    names.Set(std::to_string(path), text(group.name, "igNamedObject::_name"));
                for (size_t i = 0; i < group.skills.size(); i++)
                {
                    const Skill& skill = group.skills[i];
                    int bit = g == 0   ? 2 + int(i)
                              : g <= 2 ? (half ? 5 : 6) + int(i)
                              : g == 3 ? (half ? 7 : 9) + int(i)
                                       : collection::UpgradeWowPowBit;
                    if ((g == 0 && i >= 4) || (g >= 1 && g <= 2 && i >= 3) || (g == 3 && i >= (half ? 1u : 2u)) ||
                        (g >= 4 && !skill.wowPow))
                        continue;
                    list.Push(Item(bit, path, skill.price, text(skill.name, "CSkillUpgrade::_skillName"),
                        text(skill.name, "CSkillUpgrade::_upgradeDescription"), skill.wowPow ? skill.year : -1,
                        skill.icon));
                }
            }
            entry.Set("paths", std::move(paths));
            entry.Set("groups", std::move(names));
            entry.Set("upgrades", std::move(list));
            return entry;
        }

        // Swap Force's character data is text ("igx": XML objects of `<var>`s and `<listitem>`s). Each object by its
        // name: its class, its values and references (a reference "this.Name" or "File.Name" kept as "Name"), its list.
        struct IgxObject
        {
            std::string type;
            std::map<std::string, std::string> vars;
            std::map<std::string, std::string> refs; // the references as written ("File.Name")
            std::vector<std::string> items;
        };

        std::string IgxAttribute(std::string_view tag, std::string_view name)
        {
            std::string key = " " + std::string(name) + "=\"";
            size_t at = tag.find(key);
            if (at == std::string_view::npos)
                return {};
            at += key.size();
            size_t end = tag.find('"', at);
            std::string_view raw = tag.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
            std::string out;
            for (size_t i = 0; i < raw.size(); i++)
            {
                static const std::pair<std::string_view, char> Entities[] = { { "&amp;", '&' }, { "&lt;", '<' },
                    { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' } };
                bool replaced = false;
                for (const auto& [entity, c] : Entities)
                    if (raw.substr(i, entity.size()) == entity)
                    {
                        out += c;
                        i += entity.size() - 1;
                        replaced = true;
                        break;
                    }
                if (!replaced)
                    out += raw[i];
            }
            return out;
        }

        // A whole decimal number, else `fallback`.
        int Number(const std::string& text, int fallback)
        {
            int value = fallback;
            auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            return error == std::errc() && end == text.data() + text.size() ? value : fallback;
        }

        std::string IgxReference(const std::string& ref)
        {
            size_t dot = ref.find('.');
            return dot == std::string::npos ? ref : ref.substr(dot + 1);
        }

        std::map<std::string, IgxObject> IgxObjects(const std::vector<uint8_t>& bytes)
        {
            std::map<std::string, IgxObject> out;
            std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            IgxObject* current = nullptr;
            for (size_t at = text.find('<'); at != std::string_view::npos; at = text.find('<', at + 1))
            {
                size_t end = text.find('>', at);
                if (end == std::string_view::npos)
                    break;
                std::string_view tag = text.substr(at, end - at + 1);
                if (tag.starts_with("<object "))
                {
                    current = &out[IgxAttribute(tag, "refname")];
                    current->type = IgxAttribute(tag, "type");
                }
                else if (tag.starts_with("</object"))
                    current = nullptr;
                else if (current != nullptr && tag.starts_with("<var "))
                {
                    std::string value = IgxAttribute(tag, "value"), ref = IgxAttribute(tag, "ref");
                    current->vars[IgxAttribute(tag, "name")] = value.empty() ? IgxReference(ref) : value;
                    if (!ref.empty())
                        current->refs[IgxAttribute(tag, "name")] = ref;
                }
                else if (current != nullptr && tag.starts_with("<listitem "))
                    current->items.push_back(IgxReference(IgxAttribute(tag, "ref")));
                at = end;
            }
            return out;
        }

        std::optional<collection::Json> SwapForceTree(const Archive& archive)
        {
            std::vector<size_t> data = archive.Ending("_characterdata.igx");
            if (data.size() != 1)
                return std::nullopt;
            std::map<std::string, IgxObject> objects = IgxObjects(archive.iga->Read(data[0]));
            // The texts: "<name>_characterdata_<code>.igx", igLocalizedString objects { _string, _object, _field }.
            std::string base = archive.iga->Name(data[0]);
            base = base.substr(0, base.size() - 4);
            std::transform(
                base.begin(), base.end(), base.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            Localized texts;
            for (size_t entry = 0; entry < archive.iga->Count(); entry++)
            {
                std::string name = archive.iga->Name(entry);
                std::transform(
                    name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                if (name.size() != base.size() + 7 || !name.starts_with(base + "_") || !name.ends_with(".igx"))
                    continue;
                const std::string language = LanguageCode(name.substr(base.size() + 1, 2));
                for (const auto& [ref, object] : IgxObjects(archive.iga->Read(entry)))
                    if (object.type == "igLocalizedString" && object.vars.contains("_object") &&
                        object.vars.contains(
                            "_field")) // the field is "metafield.<Class>::<name>", kept as "<Class>::<name>"
                    {
                        auto value = object.vars.find("_string");
                        texts[{ object.vars.at("_object"), object.vars.at("_field") }][language] =
                            value != object.vars.end() ? value->second : std::string();
                    }
            }
            auto at = [&](const std::string& name) -> const IgxObject* {
                auto found = objects.find(name);
                return found != objects.end() ? &found->second : nullptr;
            };
            auto var = [](const IgxObject* object, const char* name) -> std::string {
                if (object == nullptr)
                    return {};
                auto found = object->vars.find(name);
                return found != object->vars.end() ? found->second : std::string();
            };
            for (const auto& [name, object] : objects)
            {
                if (object.type != "CSkillsUpgradeComponentData")
                    continue;
                const IgxObject* list = at(var(&object, "_upgrades"));
                if (list == nullptr)
                    continue;
                std::vector<Group> groups;
                for (const std::string& groupName : list->items)
                {
                    Group group{ groupName, {} };
                    if (const IgxObject* skills = at(var(at(groupName), "_skills")))
                        for (const std::string& skillName : skills->items)
                        {
                            const IgxObject* skill = at(skillName);
                            std::string year = var(skill, "_yearCode"), icon;
                            if (skill != nullptr)
                                if (auto ref = skill->refs.find("_previewImage"); ref != skill->refs.end())
                                    icon = ref->second;
                            group.skills.push_back({ skillName, Number(var(skill, "_cost"), 0), Number(year, -1),
                                skill != nullptr && skill->type == "CSkillUpgradeWowpow", icon });
                        }
                    groups.push_back(std::move(group));
                }
                return TreeEntry(groups, texts);
            }
            return std::nullopt;
        }

        // SuperChargers' and Imaginators' character data: the same objects in binary IGZ. A skill's price is its word 4,
        // a Wow Pow's year code its word 13, its picture its word 9: 0x80000000 | an index among the EXNM pairs { file,
        // name } whose file word has the top bit [V: every hero's data on both discs].
        std::optional<collection::Json> LaterTree(
            const Archive& archive, std::vector<Group>* read = nullptr, Localized* readTexts = nullptr)
        {
            std::vector<size_t> data = archive.Ending("_characterdata.igz");
            if (data.size() != 1)
                return std::nullopt;
            std::optional<alchemy::IgzFile> parsed = alchemy::IgzFile::Parse(archive.iga->Read(data[0]));
            if (!parsed)
                return std::nullopt;
            const alchemy::IgzFile& z = *parsed;
            std::map<uint64_t, std::string> names = NamedObjects(z);
            std::string base = archive.iga->Name(data[0]);
            base = base.substr(0, base.size() - 4);
            std::transform(
                base.begin(), base.end(), base.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            Localized texts;
            for (size_t entry = 0; entry < archive.iga->Count(); entry++)
            {
                std::string name = archive.iga->Name(entry);
                std::transform(
                    name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                if (name.size() != base.size() + 7 || !name.starts_with(base + "_") || !name.ends_with(".lng"))
                    continue;
                std::optional<alchemy::IgzFile> lng = alchemy::IgzFile::Parse(archive.iga->Read(entry));
                if (!lng)
                    continue;
                const std::string language = LanguageCode(name.substr(base.size() + 1, 2));
                for (auto& [key, text] : LngTexts(*lng))
                    texts[key][language] = text;
            }
            // The object a word points to, when it is of `type`.
            auto pointee = [&](uint64_t object, int from, int to, const char* type) -> std::optional<uint64_t> {
                for (int i = from; i <= to; i++)
                    if (std::optional<uint64_t> target = z.Pointer(z.Word(object, i));
                        target && z.TypeName(*target) == type)
                        return target;
                return std::nullopt;
            };
            auto members = [&](uint64_t list) {
                std::vector<uint64_t> out;
                for (uint64_t item : ListItems(z, list))
                    if (std::optional<uint64_t> member = z.Pointer(z.Be32(item)))
                        out.push_back(*member);
                return out;
            };
            const std::vector<std::string>& strings = z.StringTable();
            std::vector<std::string> handles;
            std::vector<uint32_t> pairs = z.RecordWords("EXNM");
            for (size_t i = 0; i + 1 < pairs.size(); i += 2)
                if (pairs[i] & 0x80000000)
                {
                    uint32_t file = pairs[i] & 0x7FFFFFFF, name = pairs[i + 1] & 0x7FFFFFFF;
                    handles.push_back(file < strings.size() && name < strings.size()
                                          ? strings[file] + "." + strings[name]
                                          : std::string());
                }
            auto icon = [&](uint64_t skill) {
                uint32_t handle = z.Word(skill, 9);
                return handle & 0x80000000 && (handle & 0x7FFFFFFF) < handles.size() ? handles[handle & 0x7FFFFFFF]
                                                                                     : std::string();
            };
            for (uint64_t object : z.ObjectOffsets())
            {
                if (z.TypeName(object) != "CSkillsUpgradeComponentData")
                    continue;
                std::optional<uint64_t> list = pointee(object, 2, 12, "CSkillsUpgradePathList");
                if (!list)
                    continue;
                std::vector<Group> groups;
                for (uint64_t path : members(*list))
                {
                    Group group{ names[path], {} };
                    if (std::optional<uint64_t> skills = pointee(path, 2, 8, "CSkillUpgradeList"))
                        for (uint64_t skill : members(*skills))
                        {
                            bool wowPow = z.TypeName(skill) == "CSkillUpgradeWowpow";
                            group.skills.push_back({ names[skill], int(z.Word(skill, 4)),
                                wowPow ? int(z.Word(skill, 13)) : -1, wowPow, icon(skill) });
                        }
                    groups.push_back(std::move(group));
                }
                if (read != nullptr)
                    *read = groups;
                if (readTexts != nullptr)
                    *readTexts = texts;
                return TreeEntry(groups, texts);
            }
            // A SuperChargers vehicle: the garage's shield path then its weapon path, five levels each (bits 0-4, 5-9),
            // named and described in the vehicle's texts; no pictures [V: the vehicles' data on the disc].
            for (uint64_t object : z.ObjectOffsets())
            {
                if (z.TypeName(object) != "CVehicleUpgradeComponentData")
                    continue;
                auto text = [&](const std::string& name, const char* field) {
                    auto found = texts.find({ name, field });
                    return found != texts.end() ? Texts(found->second) : collection::Json::Object();
                };
                collection::Json entry = collection::Json::Object(), list = collection::Json::Array(),
                                 groupNames = collection::Json::Object();
                int gauge = 0;
                for (int i = 2; i <= 8 && gauge < 2; i++)
                {
                    std::optional<uint64_t> path = z.Pointer(z.Word(object, i));
                    if (!path || z.TypeName(*path) != "CVehicleUpgradePath")
                        continue;
                    groupNames.Set(std::to_string(5 + gauge), text(names[*path], "igNamedObject::_name"));
                    if (std::optional<uint64_t> levels = pointee(*path, 2, 8, "CVehicleUpgradeList"))
                    {
                        int level = 0;
                        for (uint64_t upgrade : members(*levels))
                            if (level < figures::VehicleUpgradeSteps)
                                list.Push(Item(gauge * figures::VehicleUpgradeSteps + level++, 5 + gauge, 0,
                                    text(names[upgrade], "CVehicleUpgrade::_upgradeName"),
                                    text(names[upgrade], "CUpgrade::_upgradeDescription")));
                    }
                    gauge++;
                }
                if (gauge != 2 || list.Items().size() != size_t(2 * figures::VehicleUpgradeSteps))
                    return std::nullopt;
                entry.Set("upgrades", std::move(list));
                entry.Set("groups", std::move(groupNames));
                return entry;
            }
            return std::nullopt;
        }

        // Imaginators' creation crystals (the manifest's "crystals"): each class's tree (its archive in "classes", by
        // battle class 1-10) lists the elemental attack's 4 upgrades, the primary's 2, the specialist's 5 and the Soul Gem,
        // in the order of the crystal's upgrade bits (figures::CrystalUpgradeGroups) [V: the ten class archives; each
        // group's own order taken as the bits' [?]]. The elemental ones have no picture there: the element's own are
        // "elements" with {element} (the disc's name: "Fire") and {n} (0-3). Writes "crystal_classes" (class -> 12 icons
        // by bit, empty where none) and "crystal_elements" (element id -> 4).
        void CrystalIcons(const collection::Json& crystals, const Disc& disc, collection::Json& file)
        {
            collection::Json classes = collection::Json::Object(), elements = collection::Json::Object(),
                             names = collection::Json::Object();
            for (const auto& [battleClass, path] : crystals["classes"].Members())
            {
                Archive archive;
                std::vector<Group> groups;
                Localized texts;
                if (!archive.Open(disc, path.AsString()) || !LaterTree(archive, &groups, &texts) ||
                    groups.size() != figures::CrystalUpgradeGroups.size())
                    continue;
                collection::Json icons = collection::Json::Array(), labels = collection::Json::Array();
                for (size_t g = 0; g < groups.size(); g++)
                    for (int i = 0; i < figures::CrystalUpgradeGroups[g].count; i++)
                    {
                        const Skill* skill =
                            size_t(i) < groups[g].skills.size() ? &groups[g].skills[size_t(i)] : nullptr;
                        icons.Push(skill != nullptr ? skill->icon : std::string());
                        auto found =
                            skill != nullptr ? texts.find({ skill->name, "CSkillUpgrade::_skillName" }) : texts.end();
                        labels.Push(found != texts.end() ? Texts(found->second) : collection::Json::Object());
                    }
                classes.Set(battleClass, std::move(icons));
                names.Set(battleClass, std::move(labels));
            }
            const std::string pattern = crystals["elements"].AsString();
            for (const collection::Json& name : crystals["element_names"].Items())
            {
                collection::Json icons = collection::Json::Array();
                for (int n = 0; n < figures::CrystalUpgradeGroups[0].count; n++)
                {
                    std::string icon = pattern;
                    for (size_t at; (at = icon.find("{element}")) != std::string::npos;)
                        icon.replace(at, 9, name.AsString());
                    for (size_t at; (at = icon.find("{n}")) != std::string::npos;)
                        icon.replace(at, 3, std::to_string(n));
                    icons.Push(icon);
                }
                std::string id = name.AsString();
                std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                elements.Set(id, std::move(icons));
            }
            file.Set("crystal_names", std::move(names));
            file.Set("crystal_classes", std::move(classes));
            file.Set("crystal_elements", std::move(elements));
        }

        // Swap Force, SuperChargers, Imaginators: each toy's archive (the manifest's "archives") holds its character data.
        int TreeUpgrades(const collection::Json& manifest, const Disc& disc, collection::Json& toys)
        {
            const bool text = manifest["reader"].AsString() == "igx";
            std::map<std::string, std::optional<collection::Json>> read; // by archive: alternate toys share one
            int count = 0;
            for (const auto& [type, path] : manifest["archives"].Members())
            {
                auto found = read.find(path.AsString());
                if (found == read.end())
                {
                    Archive archive;
                    std::optional<collection::Json> entry;
                    if (archive.Open(disc, path.AsString()))
                        entry = text ? SwapForceTree(archive) : LaterTree(archive);
                    found = read.emplace(path.AsString(), std::move(entry)).first;
                }
                if (const std::optional<collection::Json>& tree = found->second; tree)
                {
                    toys.Set(type, *tree);
                    count++;
                }
            }
            return count;
        }

        // SuperChargers' vehicle mods (docs/collection_ui.md): four Performance, four Specialty, four Horns. Their names are
        // the trackers' titles (CollectibleTrackers_<code>.lng of the manifest's "mods" "archive"), keyed
        // "VehicleMod_<name>_Primary01..." or "..._VehicleMods_<name>_Horn1...", <name> the trackers' own for the vehicle
        // ("mods" "vehicles", by toy type); their pictures are materials of the vehicle's "<archive>_blueprints" file.
        void VehicleMods(const collection::Json& manifest, const Disc& disc, collection::Json& toys)
        {
            const collection::Json& mods = manifest["mods"];
            Archive archive;
            if (!archive.Open(disc, mods["archive"].AsString()))
                return;
            static constexpr std::string_view kinds[] = { "Primary", "Secondary", "Horn" };
            const std::string prefix = mods["texts"].AsString();
            std::map<std::string, std::array<std::map<std::string, std::string>, 12>> texts; // name -> slot -> language
            for (size_t entry = 0; archive.iga && entry < archive.iga->Count(); entry++)
            {
                std::string path = archive.iga->Name(entry);
                std::replace(path.begin(), path.end(), '\\', '/');
                size_t at = path.find(prefix);
                if (at == std::string::npos || path.size() < at + prefix.size() + 4 ||
                    path.compare(path.size() - 4, 4, ".lng") != 0)
                    continue;
                const std::string language = path.substr(at + prefix.size(), path.size() - 4 - at - prefix.size());
                std::optional<alchemy::IgzFile> lng = alchemy::IgzFile::Parse(archive.iga->Read(entry));
                if (!lng)
                    continue;
                for (const auto& [key, text] : LngTexts(*lng))
                {
                    std::string_view name = key.first;
                    if (key.second != "CModCollectibleTracker::_title")
                        continue;
                    for (std::string_view start : { "CollectibleTrackerData_collectibles_VehicleMods_", "VehicleMod_" })
                        if (name.starts_with(start))
                            name.remove_prefix(start.size());
                    const size_t cut = name.find('_');
                    if (cut == std::string_view::npos)
                        continue;
                    std::string_view rest = name.substr(cut + 1);
                    for (int kind = 0; kind < 3; kind++)
                    {
                        if (!rest.starts_with(kinds[kind]))
                            continue;
                        std::string_view number = rest.substr(kinds[kind].size());
                        if (number.starts_with('0'))
                            number.remove_prefix(1);
                        if (!number.empty() && number[0] >= '1' && number[0] <= '4')
                            texts[std::string(name.substr(0, cut))][size_t(kind * 4 + number[0] - '1')][language] =
                                text;
                    }
                }
            }
            for (const auto& [type, name] : mods["vehicles"].Members())
            {
                auto found = texts.find(name.AsString());
                std::string base = manifest["archives"][type].AsString();
                if (found == texts.end() || !toys[type].IsObject() || !base.ends_with(".pak"))
                    continue;
                base = base.substr(base.rfind('/') + 1, base.size() - base.rfind('/') - 5);
                collection::Json list = collection::Json::Array();
                for (size_t slot = 0; slot < 12; slot++)
                {
                    collection::Json item = collection::Json::Object();
                    item.Set("name", Texts(found->second[slot]));
                    std::string material(kinds[slot / 4]);
                    std::transform(material.begin(), material.end(), material.begin(),
                        [](unsigned char c) { return char(std::tolower(c)); });
                    item.Set("icon", base + "_blueprints." + material + std::to_string(slot % 4 + 1) + "_unlocked");
                    list.Push(std::move(item));
                }
                collection::Json toy = toys[type];
                toy.Set("mods", std::move(list));
                toys.Set(type, std::move(toy));
            }
        }

        // --- Level display names -------------------------------------------------------------------------------------

        std::string Normal(std::string text)
        {
            for (char& c : text)
                c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        bool LevelId(const std::string& id)
        {
            return !id.empty() && id.back() != '_' && std::all_of(id.begin(), id.end(), [](unsigned char c) {
                return std::isalnum(c) || c == '_' || c == '/' || c == '-';
            });
        }

        void AddLevel(
            collection::Json& levels, const std::string& id, const std::string& language, const std::string& name)
        {
            if (!LevelId(id) || language.empty() || name.empty() ||
                std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c); }))
                return;
            collection::Json texts = levels.Has(id) ? levels[id] : collection::Json::Object();
            texts.Set(language, name);
            levels.Set(id, std::move(texts));
        }

        uint32_t TextKey(std::string_view name)
        {
            uint32_t crc = 0xFFFFFFFF;
            for (unsigned char c : name)
            {
                crc ^= c;
                for (int bit = 0; bit < 8; bit++)
                    crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320 : 0);
            }
            return ~crc;
        }

        void LuxLevels(const collection::Json& manifest, const Disc& disc, collection::Json& levels)
        {
            std::vector<uint8_t> stream;
            if (!lux::UnpackStream(ReadAll(disc, manifest["stream"].AsString()), stream))
                return;
            // The load identifiers also serve as LXB keys. Keep their original case for the CRC; the runtime reports
            // lower case. Only complete, NUL-terminated identifiers are candidates, never a title inferred from a path.
            std::map<std::string, uint32_t> keys;
            for (size_t at = 0; at < stream.size(); at++)
            {
                if (stream[at] != 'L' && stream[at] != 'P' && stream[at] != 'C')
                    continue;
                size_t end = at;
                while (end < stream.size() && end - at < 128 && (std::isalnum(stream[end]) || stream[end] == '_'))
                    end++;
                if (end == stream.size() || stream[end] != 0)
                    continue;
                std::string key(reinterpret_cast<const char*>(stream.data() + at), end - at), id = Normal(key);
                if (id.starts_with("challenge_level_") && manifest["challengePrefix"].IsString())
                    key = manifest["challengePrefix"].AsString() + key.substr(16);
                if (id.starts_with("level_") || id.starts_with("pvp_level_") || id.starts_with("challenge_level_"))
                    keys[id] = TextKey(key);
                at = end;
            }
            for (const auto& [language, code] : manifest["languages"].Members())
            {
                std::string path = manifest["text"].AsString();
                if (size_t at = path.find("{language}"); at != std::string::npos)
                    path.replace(at, 10, code.AsString());
                auto texts = LxbTexts(ReadAll(disc, path));
                for (const auto& [id, key] : keys)
                    if (auto text = texts.find(key); text != texts.end())
                        AddLevel(levels, id, language, text->second);
            }
        }

        void ScriptLevels(const collection::Json& manifest, const Disc& disc, collection::Json& levels)
        {
            Archive archive;
            auto file = archive.Open(disc, manifest["archive"].AsString()) ? archive.Entry(manifest["entry"].AsString())
                                                                           : std::nullopt;
            if (!file)
                return;
            Script script(*file);
            std::vector<uint64_t> infos;
            std::map<std::string, uint64_t> byName;
            for (uint64_t object : script.objects)
                if (file->TypeName(object) == "StringInfo")
                {
                    infos.push_back(object);
                    byName[script.Text(file->Word(object, 2))] = object;
                }
            std::map<std::string, std::vector<std::string>> packs;
            for (const auto& [language, name] : manifest["languages"].Members())
                if (auto pack = archive.Entry(name.AsString() + ".pak"))
                    packs[language] = PakTexts(*pack);
            if (packs.empty())
                return;
            auto text = [&](uint64_t object, const std::vector<std::string>& pack) -> std::string {
                auto at = std::lower_bound(infos.begin(), infos.end(), object);
                size_t index = size_t(at - infos.begin());
                return at != infos.end() && *at == object && index < pack.size() ? pack[index] : std::string();
            };
            const auto& paths = packs.contains("en") ? packs.at("en") : packs.begin()->second;
            const auto files = disc.files ? disc.files() : std::vector<std::string>();
            std::set<std::string> levelFiles;
            for (const auto& path : files)
                levelFiles.insert(Normal(path));
            auto present = [&](const std::string& id) {
                return files.empty() || levelFiles.contains("level/" + id + ".bld");
            };
            auto pair = [&](uint64_t load, uint64_t title) {
                std::string id = Normal(text(load, paths));
                if (!LevelId(id) || !present(id))
                    return;
                for (const auto& [language, pack] : packs)
                    AddLevel(levels, id, language, text(title, pack));
            };
            for (const collection::Json& sets : manifest["sets"].Items())
            {
                auto loads = script.Set(sets["loads"].AsString()), titles = script.Set(sets["titles"].AsString());
                if (!loads || !titles)
                    continue;
                auto loadItems = script.Items(*loads), titleItems = script.Items(*titles);
                // A truncated pair of lists must not shift names onto other levels.
                if (loadItems.size() != titleItems.size())
                    continue;
                for (size_t i = 0; i < loadItems.size(); i++)
                    pair(loadItems[i], titleItems[i]);
            }
            for (const auto& pattern : manifest["numbered"].Items())
            {
                auto base = byName.find(pattern["load"].AsString());
                const std::string prefix = pattern["titlePrefix"].AsString();
                if (base == byName.end() || prefix.empty())
                    continue;
                for (const auto& [name, title] : byName)
                {
                    if (!name.starts_with(prefix))
                        continue;
                    std::string number = name.substr(prefix.size());
                    if (number.empty() ||
                        !std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c); }))
                        continue;
                    std::string id = Normal(text(base->second, paths) + number);
                    if (!present(id))
                        continue;
                    for (const auto& [language, pack] : packs)
                        AddLevel(levels, id, language, text(title, pack));
                }
            }
            // Hub load strings end in a stage prefix. Match actual level files, including any leading zeroes.
            for (const auto& named : manifest["prefixes"].Items())
            {
                auto load = byName.find(named["load"].AsString()), title = byName.find(named["title"].AsString());
                if (load == byName.end() || title == byName.end())
                    continue;
                const std::string prefix = Normal(text(load->second, paths));
                if (prefix.empty())
                    continue;
                for (const auto& path : files)
                {
                    std::string level = Normal(path);
                    if (!level.starts_with("level/" + prefix) || !level.ends_with(".bld"))
                        continue;
                    std::string id = level.substr(6, level.size() - 10);
                    if (!std::all_of(
                            id.begin() + prefix.size(), id.end(), [](unsigned char c) { return std::isdigit(c); }))
                        continue;
                    for (const auto& [language, pack] : packs)
                        AddLevel(levels, id, language, text(title->second, pack));
                }
            }
        }

        struct LocalizedText
        {
            std::string object, field, text;
        };

        std::vector<LocalizedText> LocalizedTexts(const alchemy::IgzFile& file)
        {
            std::vector<std::string> objects, fields;
            const auto& strings = file.StringTable();
            auto pairs = file.RecordWords("EXNM");
            for (size_t i = 0; i + 1 < pairs.size(); i += 2)
                (pairs[i] & 0x80000000 ? objects : fields)
                    .push_back(pairs[i + 1] < strings.size() ? strings[pairs[i + 1]] : std::string());
            std::vector<LocalizedText> out;
            for (uint64_t object : file.ObjectOffsets())
            {
                if (file.TypeName(object) != "igLocalizedStringData")
                    continue;
                uint32_t target = file.Word(object, 3), field = file.Word(object, 4);
                auto text = file.Pointer(file.Word(object, 2));
                if (!(target & 0x80000000) || !(field & 0x80000000) || !text || (target & 0xFFFFFF) >= objects.size() ||
                    (field & 0xFFFFFF) >= fields.size())
                    continue;
                out.push_back({ objects[target & 0xFFFFFF], fields[field & 0xFFFFFF], file.String(*text) });
            }
            return out;
        }

        // The zone metadata's named root objects link the language files' external object names to runtime paths.
        std::map<std::string, std::string> ZoneObjects(const alchemy::IgzFile& file)
        {
            std::map<std::string, std::string> out;
            auto roots = file.RecordWords("ROOT"), names = file.RecordWords("ONAM");
            auto root = roots.empty() ? std::nullopt : file.Pointer(roots[0]);
            auto named = names.empty() ? std::nullopt : file.Pointer(names[0]);
            if (!root || !named)
                return out;
            auto objects = ListItems(file, *root), labels = ListItems(file, *named, 8);
            for (size_t i = 0; i < objects.size() && i < labels.size(); i++)
            {
                auto object = file.Pointer(file.Be32(objects[i])), name = file.Pointer(file.Be32(labels[i]));
                if (!object || !name || file.TypeName(*object) != "CZoneInfo")
                    continue;
                auto path = file.Pointer(file.Word(*object, 2));
                if (path)
                    out[file.String(*name)] = Normal(file.String(*path));
            }
            return out;
        }

        std::string XmlText(std::string_view value)
        {
            std::string out;
            for (size_t i = 0; i < value.size(); i++)
            {
                if (value[i] != '&')
                {
                    out += value[i];
                    continue;
                }
                size_t end = value.find(';', i);
                if (end == std::string_view::npos)
                    return {};
                std::string entity(value.substr(i + 1, end - i - 1));
                if (entity == "amp")
                    out += '&';
                else if (entity == "lt")
                    out += '<';
                else if (entity == "gt")
                    out += '>';
                else if (entity == "quot")
                    out += '"';
                else if (entity == "apos")
                    out += '\'';
                else if (entity.starts_with('#'))
                {
                    uint32_t code = 0;
                    bool hex = entity.size() > 1 && entity[1] == 'x';
                    const char* first = entity.data() + (hex ? 2 : 1);
                    auto parsed = std::from_chars(first, entity.data() + entity.size(), code, hex ? 16 : 10);
                    if (parsed.ec != std::errc() || parsed.ptr != entity.data() + entity.size() || code == 0 ||
                        code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
                        return {};
                    AppendUtf8(out, code);
                }
                else
                    return {};
                i = end;
            }
            return out;
        }

        struct XmlObject
        {
            std::string name, type;
            std::map<std::string, std::string> values, references;
        };

        // MUA's flat object/var records. Tokenize quoted attributes so a '>' in translated text cannot end a tag.
        // No entities beyond XML's built-ins and numeric character references are expanded.
        std::vector<XmlObject> MuaObjects(const std::vector<uint8_t>& bytes)
        {
            std::string_view xml(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            std::vector<XmlObject> out;
            bool inObject = false;
            for (size_t at = 0; (at = xml.find('<', at)) != std::string_view::npos;)
            {
                if (xml.substr(at, 4) == "<!--")
                {
                    size_t end = xml.find("-->", at + 4);
                    if (end == std::string_view::npos)
                        return {};
                    at = end + 3;
                    continue;
                }
                size_t end = at + 1;
                char quote = 0;
                for (; end < xml.size(); end++)
                {
                    char c = xml[end];
                    if (quote != 0)
                    {
                        if (c == quote)
                            quote = 0;
                    }
                    else if (c == '\'' || c == '"')
                        quote = c;
                    else if (c == '>')
                        break;
                }
                if (end == xml.size())
                    return {};
                std::string_view tag = xml.substr(at + 1, end - at - 1);
                at = end + 1;
                size_t word = tag.find_first_of(" \t\r\n/");
                if (tag.starts_with("/object"))
                {
                    inObject = false;
                    continue;
                }
                std::string kind(tag.substr(0, word));
                if (kind != "object" && kind != "var")
                    continue;
                std::map<std::string, std::string> attrs;
                size_t pos = word;
                while (pos < tag.size())
                {
                    pos = tag.find_first_not_of(" \t\r\n/", pos);
                    if (pos == std::string_view::npos)
                        break;
                    size_t equal = tag.find('=', pos);
                    if (equal == std::string_view::npos)
                        return {};
                    size_t keyEnd = tag.find_last_not_of(" \t\r\n", equal - 1);
                    std::string key(tag.substr(pos, keyEnd + 1 - pos));
                    pos = tag.find_first_not_of(" \t\r\n", equal + 1);
                    if (pos == std::string_view::npos || (tag[pos] != '"' && tag[pos] != '\''))
                        return {};
                    size_t close = tag.find(tag[pos], pos + 1);
                    if (close == std::string_view::npos)
                        return {};
                    attrs[key] = XmlText(tag.substr(pos + 1, close - pos - 1));
                    pos = close + 1;
                }
                if (kind == "object")
                {
                    out.push_back({ attrs["refname"], attrs["type"], {}, {} });
                    inObject = !tag.ends_with('/');
                }
                else if (inObject)
                {
                    if (attrs.contains("value"))
                        out.back().values[attrs["name"]] = attrs["value"];
                    if (attrs.contains("ref"))
                        out.back().references[attrs["name"]] = attrs["ref"];
                }
            }
            return inObject ? std::vector<XmlObject>() : out;
        }

        void ZoneLevels(const collection::Json& manifest, const Disc& disc, collection::Json& levels)
        {
            Archive archive;
            if (!archive.Open(disc, manifest["archive"].AsString()))
                return;
            bool mua = manifest["kind"].AsString() == "mua";
            std::map<std::string, size_t> entries;
            for (size_t i = 0; i < archive.iga->Count(); i++)
            {
                std::string path = Normal(archive.iga->Name(i));
                path = path.substr(path.find_last_of('/') + 1);
                entries[path] = i;
            }
            const std::string suffix = mua ? ".mua" : ".igz", localized = mua ? ".mua" : ".lng";
            for (const auto& [name, index] : entries)
            {
                if (!name.ends_with("_zoneinfo" + suffix))
                    continue;
                std::map<std::string, std::string> objects;
                auto bytes = archive.iga->Read(index);
                if (mua)
                {
                    for (const auto& object : MuaObjects(bytes))
                        if (object.type == "CZoneInfo" && object.values.contains("_zoneName"))
                            objects[object.name] = Normal(object.values.at("_zoneName"));
                }
                else if (auto file = alchemy::IgzFile::Parse(std::move(bytes)))
                    objects = ZoneObjects(*file);
                if (objects.empty())
                    continue;
                std::string prefix = name.substr(0, name.size() - suffix.size()) + "_";
                for (const auto& [path, entry] : entries)
                {
                    if (!path.starts_with(prefix) || !path.ends_with(localized))
                        continue;
                    std::string language = path.substr(prefix.size(), path.size() - prefix.size() - localized.size());
                    std::vector<LocalizedText> texts;
                    auto data = archive.iga->Read(entry);
                    if (mua)
                    {
                        for (auto object : MuaObjects(data))
                            if (object.type == "igLocalizedString")
                            {
                                std::string target = object.references["_object"], field = object.references["_field"];
                                target = target.substr(target.find_last_of('.') + 1);
                                if (field.starts_with("metafield."))
                                    field.erase(0, 10);
                                texts.push_back({ target, field, object.values["_string"] });
                            }
                    }
                    else if (auto file = alchemy::IgzFile::Parse(std::move(data)))
                        texts = LocalizedTexts(*file);
                    for (const auto& text : texts)
                        if (text.field == "CZoneInfo::_displayName")
                            if (auto target = objects.find(text.object); target != objects.end())
                                AddLevel(levels, target->second, language, text.text);
                }
            }
        }
    }

    // Spyro's Adventure's awards (its script engine's texts, as the level names above): "<titles><number>)_<Name>" in the
    // languages' packs. The disc has no English, but the keys do: it is the name in it.
    static std::map<uint32_t, std::map<std::string, std::string>> ScriptAwards(
        const collection::Json& manifest, const Disc& disc)
    {
        std::map<uint32_t, std::map<std::string, std::string>> names;
        Archive archive;
        auto file = archive.Open(disc, manifest["archive"].AsString()) ? archive.Entry(manifest["entry"].AsString())
                                                                       : std::nullopt;
        if (!file)
            return names;
        std::map<std::string, std::vector<std::string>> packs;
        for (const auto& [language, name] : manifest["languages"].Members())
            if (auto pack = archive.Entry(name.AsString() + ".pak"))
                packs[language] = PakTexts(*pack);
        const Script script(*file);
        const std::string prefix = manifest["titles"].AsString();
        size_t index = 0;
        for (uint64_t object : script.objects)
        {
            if (file->TypeName(object) != "StringInfo")
                continue;
            const std::string key = script.Text(file->Word(object, 2));
            const size_t at = index++, end = key.find(")_");
            if (prefix.empty() || !key.starts_with(prefix) || end == std::string::npos)
                continue;
            auto& award = names[uint32_t(std::strtoul(key.c_str() + prefix.size(), nullptr, 10)) + 1];
            for (const auto& [language, pack] : packs)
                if (at < pack.size())
                    award[language] = pack[at];
            for (char c : key.substr(end + 2))
                award["en"] += (std::isupper((unsigned char)c) && !award["en"].empty() ? " " : "") + std::string(1, c);
            if (const size_t of = award["en"].find(" Of "); of != std::string::npos)
                award["en"][of + 1] = 'o';
        }
        return names;
    }

    collection::Json ReadLevelNamesFrom(const collection::Json& manifest, const Disc& disc)
    {
        collection::Json levels = collection::Json::Object();
        const std::string kind = manifest["kind"].AsString();
        if (kind == "lux")
            LuxLevels(manifest, disc, levels);
        else if (kind == "script")
            ScriptLevels(manifest, disc, levels);
        else if (kind == "mua" || kind == "igz")
            ZoneLevels(manifest, disc, levels);
        return levels;
    }

    bool ExtractLevelNames(
        std::string_view game, const collection::Json& manifest, const Disc& disc, const std::filesystem::path& out)
    {
        collection::Json file = collection::Json::Object();
        file.Set("format", 1);
        file.Set("reader", LevelNamesVersion);
        file.Set("game", std::string(game));
        file.Set("levels", ReadLevelNamesFrom(manifest, disc));
        return WriteFile(file, out);
    }

    std::map<uint32_t, std::map<std::string, std::string>> ReadAwardNamesFrom(
        const collection::Json& manifest, const Disc& disc)
    {
        if (manifest["titles"].IsString())
            return ScriptAwards(manifest, disc);
        return NumberedTexts(manifest, disc, "list", "CAccoladeData", 7, "igNamedObject::_name");
    }

    int ExtractPartNames(
        std::string_view game, const collection::Json& manifest, const Disc& disc, const std::filesystem::path& out)
    {
        collection::Json parts = collection::Json::Object();
        int count = ImaginatorsParts(manifest, disc, parts);
        if (count == 0)
            return 0;
        collection::Json file = collection::Json::Object();
        file.Set("format", 1);
        file.Set("game", std::string(game));
        file.Set("about", "Read from the player's own disc (docs/runtime/host/figures.md, \"The parts' names\"). Game "
                          "text: never share "
                          "it.");
        file.Set("parts", std::move(parts));
        return WriteFile(file, out) ? count : 0;
    }

    int ExtractUpgrades(
        std::string_view game, const collection::Json& manifest, const Disc& disc, const std::filesystem::path& out)
    {
        collection::Json toys = collection::Json::Object();
        const std::string reader = manifest["reader"].AsString();
        int count = reader == "igx" || reader == "igz" ? TreeUpgrades(manifest, disc, toys)
                    : manifest.Has("archives")         ? MinionUpgrades(manifest, disc, toys)
                    : manifest.Has("stream")           ? SsaUpgrades(manifest, disc, toys)
                                                       : 0;
        if (count == 0)
            return 0;
        if (manifest["mods"].IsObject())
            VehicleMods(manifest, disc, toys);
        collection::Json file = collection::Json::Object();
        file.Set("format", 1);
        file.Set("version", UpgradesVersion);
        file.Set("game", std::string(game));
        file.Set("about",
            "Read from the player's own disc (docs/runtime/host/figures.md, \"Upgrades\"). Game text: never share it.");
        if (manifest["keeps_other_path"].AsBool())
            file.Set("keeps_other_path", true);
        file.Set("toys", std::move(toys));
        if (manifest["crystals"].IsObject())
            CrystalIcons(manifest["crystals"], disc, file);
        return WriteFile(file, out) ? count : 0;
    }
}
