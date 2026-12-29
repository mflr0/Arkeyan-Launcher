// See upgrades.h. The file's format (written by art/game_text.cpp; every text keyed by the disc's language codes):
//   { "format": 1, "game": "giants", "keeps_other_path": false, "toys": { "16": {
//       "paths": [ { "name": { "en": ..., "fr": ... }, "description": { ... } }, { ... } ],
//       "groups": { "0": { "en": "Basic Upgrades" }, "3": { ... } },   (optional: the groups the disc names)
//       "upgrades": [ { "bit": 2, "path": 0, "price": 500, "name": { ... }, "description": { ... } }, ...,
//                     { "bit": 10, "path": 4, "price": 5000, "year": 1, ... } ] } } }
#include "upgrades.h"
#include "datadir.h"
#include "json.h"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>

namespace collection
{
    namespace
    {
        // Toy types a game defines as another's alternate ("Portal - Define Alt Character", Giants' Init_Setup.bld [V]):
        // they share their base toy's upgrades (the Giants archives of 28, 404-430 list the base toy's names [V]).
        uint16_t BaseToy(uint16_t type)
        {
            switch (type)
            {
            case 28:
            case 416: return 16;
            case 404: return 4;
            case 419: return 19;
            case 430: return 30;
            default: return type;
            }
        }

        // The prices both games use, in this order: the basic upgrades, a path's three, the Soul Gem, the Wow Pow [V]
        // (SSA's upgrade records, Giants' Minion_UpgradeCosts).
        constexpr int Prices[] = { 500, 700, 900, 1200, 1700, 2200, 3000, 4000, 5000 };

        // A swapper half's [V] (Swap Force's menu, art/game_text.cpp): 3 basic, 2 for each path from bit 5, the Soul Gem at
        // bit 7.
        constexpr int HalfPrices[] = { 300, 800, 1000, 1500, 2000, 3500 };

        UpgradeTable Plain(const std::string& language, bool half)
        {
            bool fr = language == "fr";
            UpgradeTable table;
            auto add = [&](int bit, UpgradePath path, int price, std::string name) {
                table.upgrades.push_back({ bit, path, price, std::move(name), {} });
            };
            const int basic = half ? 3 : 4, length = half ? 2 : 3;
            const int* prices = half ? HalfPrices : Prices;
            for (int i = 0; i < basic; i++)
                add(2 + i, UpgradePath::Basic, prices[i], (fr ? "Amélioration " : "Upgrade ") + std::to_string(i + 1));
            for (int path = 1; path <= 2; path++)
                for (int i = 0; i < length; i++)
                    add(2 + basic + i, UpgradePath(path), prices[basic + i],
                        (fr ? "Voie " : "Path ") + std::to_string(path) + (fr ? ", amélioration " : ", upgrade ") +
                            std::to_string(i + 1));
            add(half ? 7 : UpgradeSoulGemBit, UpgradePath::SoulGem, prices[basic + length],
                fr ? "Gemme d'âme" : "Soul Gem");
            for (int path = 0; path < 2; path++)
                table.pathNames[path] = (fr ? "Voie " : "Path ") + std::to_string(path + 1);
            return table;
        }

        // Swap Force's swapper halves name their basic group like an object, "BasicUpgrades" (seen by a player):
        // a name with no space gets one between a lowercase and an uppercase letter.
        std::string GroupName(std::string name)
        {
            if (name.find(' ') != std::string::npos)
                return name;
            for (size_t i = 1; i < name.size(); i++)
                if (name[i - 1] >= 'a' && name[i - 1] <= 'z' && name[i] >= 'A' && name[i] <= 'Z')
                    name.insert(i++, 1, ' ');
            return name;
        }

        // SuperChargers' vehicles [V] (figures.md, "SuperChargers' vehicles"): the garage's two gauges, five levels each,
        // one bit a level. The game names no level.
        UpgradeTable Vehicle(const std::string& language)
        {
            UpgradeTable table;
            table.vehicle = true;
            const std::string level = language == "fr" ? "Niveau " : "Level ";
            for (int gauge = 0; gauge < 2; gauge++)
                for (int i = 0; i < 5; i++)
                    table.upgrades.push_back({ gauge * 5 + i, gauge == 0 ? UpgradePath::Shield : UpgradePath::Weapon, 0,
                        level + std::to_string(i + 1), {} });
            return table;
        }

        // The text in `language`, else English, else the first language the disc has.
        std::string Text(const Json& texts, const std::string& language)
        {
            for (const std::string& code : { language, std::string("en") })
                if (const Json& wanted = texts[code]; wanted.IsString() && !wanted.AsString().empty())
                    return wanted.AsString();
            for (const auto& [code, text] : texts.Members())
                if (text.IsString() && !text.AsString().empty())
                    return text.AsString();
            return {};
        }

        bool IsPath(const Upgrade& upgrade)
        {
            return upgrade.path == UpgradePath::First || upgrade.path == UpgradePath::Second;
        }

        // The paths' first bit: 6 (a swapper half's: 5). A path upgrade's place in its path is its bit minus that.
        int PathFirstBit(const UpgradeTable& table)
        {
            int first = 16;
            for (const Upgrade& upgrade : table.upgrades)
                if (IsPath(upgrade))
                    first = std::min(first, upgrade.bit);
            return first == 16 ? 6 : first;
        }

        // How many upgrades a path has (3; a half: 2).
        int PathLength(const UpgradeTable& table)
        {
            int length = 0;
            for (const Upgrade& upgrade : table.upgrades)
                length += upgrade.path == UpgradePath::First ? 1 : 0;
            return std::max(length, 1);
        }

        // A path upgrade's bit for `bits`: on the chosen path its own; on the other one 11 + its place in a game that keeps
        // both, else none (-1); before a path is chosen, none either.
        int PathBit(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade)
        {
            int chosen = ChosenPath(bits);
            if (chosen == 0)
                return -1;
            if (chosen == int(upgrade.path))
                return upgrade.bit;
            return table.keepsOtherPath ? UpgradeOtherPathBit + upgrade.bit - PathFirstBit(table) : -1;
        }

        // The bits of the editors' value that are upgrades (the rest is kept as it was).
        uint16_t UpgradeMask(const UpgradeTable& table) { return table.vehicle ? 0x03FF : 0x3FFF; }

        // A parsed file (upgrades.json, parts.json), read again when it changes.
        std::shared_ptr<const Json> Load(const std::filesystem::path& path)
        {
            static std::mutex mutex;
            static std::map<std::string, std::pair<std::filesystem::file_time_type, std::shared_ptr<const Json>>> cache;
            std::lock_guard lock(mutex);
            const std::string key = path.string();
            std::error_code error;
            if (path.empty() || !std::filesystem::is_regular_file(path, error))
            {
                cache.erase(key);
                return nullptr;
            }
            auto time = std::filesystem::last_write_time(path, error);
            auto it = cache.find(key);
            if (it == cache.end() || it->second.first != time)
            {
                std::ifstream in(path, std::ios::binary);
                std::stringstream text;
                text << in.rdbuf();
                Json json;
                std::string parseError;
                if (!Json::Parse(text.str(), json, parseError) || json["format"].AsInt() != 1)
                    return nullptr;
                it =
                    cache.insert_or_assign(key, std::pair{ time, std::make_shared<const Json>(std::move(json)) }).first;
            }
            return it->second.second;
        }
    }

    std::filesystem::path UpgradeFile(std::string_view game)
    {
        std::filesystem::path data = datadir::Game(game);
        return data.empty() ? data : data / "upgrades.json";
    }

    std::filesystem::path PartFile(std::string_view game)
    {
        std::filesystem::path data = datadir::Game(game);
        return data.empty() ? data : data / "parts.json";
    }

    namespace
    {
        // What was read of the crystals' upgrades, from either edition of the one game that has them.
        std::shared_ptr<const Json> CrystalFile()
        {
            const auto file = Load(UpgradeFile("imaginators"));
            return file != nullptr ? file : Load(UpgradeFile("imaginators_wiiu"));
        }
    }

    std::string CrystalUpgradeName(int battleClass, int bit, const std::string& language)
    {
        const auto file = CrystalFile();
        if (file == nullptr || bit < 0)
            return {};
        const auto& names = (*file)["crystal_names"][std::to_string(battleClass)].Items();
        return size_t(bit) < names.size() ? Text(names[size_t(bit)], language) : std::string();
    }

    namespace
    {
        constexpr const char* AttackParams[3] = { "SecondaryPower", "PrimaryPower", "TertiaryPower" };

        // The first of the element's eight secondary powers (four attacks, then their mastered forms) [V: the parts'
        // names on the disc].
        int ElementalFirst(Element element)
        {
            switch (element)
            {
            case Element::Water: return 50;
            case Element::Earth: return 100;
            case Element::Air: return 150;
            case Element::Tech: return 200;
            case Element::Life: return 250;
            case Element::Undead: return 300;
            case Element::Magic: return 350;
            case Element::Light: return 400;
            case Element::Dark: return 450;
            default: return 0; // Fire
            }
        }

        int AttackFirst(const figures::CrystalStats& c, int kind, Element element)
        {
            return kind == 0 ? ElementalFirst(element)
                             : figures::CrystalParamValues(
                                   size_t(figures::CrystalParamIndex(AttackParams[kind])), c.battleClass)
                                   .first;
        }
    }

    uint16_t VehicleLevelBits(uint16_t bits, int gauge, int level)
    {
        const int shift = gauge * figures::VehicleUpgradeSteps;
        level = std::clamp(level, 0, figures::VehicleUpgradeSteps);
        return uint16_t((bits & ~(0x1Fu << shift)) | (((1u << level) - 1) << shift));
    }

    int CrystalAttackPart(const figures::CrystalStats& c, int kind, Element element, int attack)
    {
        return figures::CrystalParams()[size_t(figures::CrystalParamIndex(AttackParams[kind]))].min +
               AttackFirst(c, kind, element) + attack;
    }

    int CrystalAttack(const figures::CrystalStats& c, int kind, Element element)
    {
        const int at = int(c.creation[size_t(figures::CrystalParamIndex(AttackParams[kind]))]) -
                       AttackFirst(c, kind, element),
                  count = figures::CrystalUpgradeGroups[size_t(kind)].count;
        return at >= 0 && at < 2 * count ? at % count : 0; // an elemental one's mastered form counts as itself
    }

    void SetCrystalAttack(figures::CrystalStats& c, int kind, Element element, int attack)
    {
        uint16_t& stored = c.creation[size_t(figures::CrystalParamIndex(AttackParams[kind]))];
        const int first = AttackFirst(c, kind, element), count = figures::CrystalUpgradeGroups[size_t(kind)].count;
        const int form = int(stored) - first >= count && int(stored) - first < 2 * count ? count : 0;
        stored = uint16_t(first + form + std::clamp(attack, 0, count - 1));
    }

    int CrystalMasteredBit(int battleClass, int kind, int attack)
    {
        // A specialist attack's place in its class's tree, by attack (TertiaryPower - the class's first) [V: the ten
        // class trees on the disc, matched by the upgrades' names].
        static constexpr int SpecialistSlot[11][4] = { { 0, 1, 2, 3 }, { 1, 0, 2, 3 }, { 1, 2, 3, 0 }, { 2, 1, 0, 3 },
            { 3, 0, 1, 2 }, { 3, 0, 1, 2 }, { 2, 3, 1, 0 }, { 0, 2, 1, 3 }, { 3, 2, 0, 1 }, { 0, 1, 3, 2 },
            { 2, 0, 3, 1 } };
        const figures::CrystalUpgradeGroup& group = figures::CrystalUpgradeGroups[size_t(kind)];
        attack = std::clamp(attack, 0, std::min(group.count, 4) - 1);
        return group.firstBit + (kind == 2 ? SpecialistSlot[std::clamp(battleClass, 0, 10)][attack] : attack);
    }

    void SetCrystalMastered(figures::CrystalStats& c, int kind, int attack, bool mastered)
    {
        const uint16_t bit = uint16_t(1u << CrystalMasteredBit(c.battleClass, kind, attack));
        c.upgrades = mastered ? c.upgrades | bit : c.upgrades & ~bit;
        if (mastered && kind == 2)
            c.upgrades |= 1u << 10;
    }

    std::string CrystalUpgradeIcon(int battleClass, Element element, int bit)
    {
        const std::shared_ptr<const Json> file = CrystalFile();
        if (file == nullptr || bit < 0)
            return {};
        const bool elemental = bit < figures::CrystalUpgradeGroups[0].count;
        const std::vector<Json>& icons = elemental ? (*file)["crystal_elements"][ElementId(element)].Items()
                                                   : (*file)["crystal_classes"][std::to_string(battleClass)].Items();
        return size_t(bit) < icons.size() ? icons[size_t(bit)].AsString() : std::string();
    }

    std::string PartName(const std::string& game, int id, std::string_view language)
    {
        std::shared_ptr<const Json> file = Load(PartFile(game));
        if (file == nullptr)
            return {};
        const Json& texts = (*file)["parts"][std::to_string(id)];
        if (const Json& wanted = texts[std::string(language)]; wanted.IsString() && !wanted.AsString().empty())
            return wanted.AsString();
        for (const auto& [code, text] : texts.Members()) // the disc's first language
            if (text.IsString() && !text.AsString().empty())
                return text.AsString();
        return {};
    }

    UpgradeTable Upgrades(const Toy& toy, const std::string& game, const std::string& language, int variant)
    {
        const bool vehicle = figures::IsVehicleType(toy.type);
        // A vehicle's names are SuperChargers' (a vehicle has its garage only there), of either edition.
        std::shared_ptr<const Json> file = Load(UpgradeFile(vehicle ? std::string_view("superchargers") : game));
        if (vehicle && file == nullptr)
            file = Load(UpgradeFile("superchargers_wiiu"));
        // An edition whose own texts are not read (Spyro's Adventure on Wii U: Japanese alone) has the original's upgrades.
        if (const Game* info = Catalogue::Get().FindGame(game);
            file == nullptr && info != nullptr && !info->editionOf.empty())
            file = Load(UpgradeFile(info->editionOf));
        const Json* entry = nullptr;
        if (file != nullptr)
            for (uint16_t type : { toy.type, BaseToy(toy.type) })
                if (const Json& found = (*file)["toys"][std::to_string(type)]; found.IsObject() && entry == nullptr)
                    entry = &found;
        if (entry == nullptr)
            return vehicle ? Vehicle(language)
                           : Plain(language, toy.category == Category::SwapTop || toy.category == Category::SwapBottom);
        UpgradeTable table;
        table.fromDisc = true;
        table.vehicle = vehicle;
        table.keepsOtherPath = (*file)["keeps_other_path"].AsBool();
        const bool repose = variant >= 0 && (variant >> 11 & 1) != 0;
        for (const Json& item : (*entry)["upgrades"].Items())
        {
            Upgrade upgrade{ int(item["bit"].AsInt()), UpgradePath(item["path"].AsInt()), int(item["price"].AsInt()),
                Text(item["name"], language), Text(item["description"], language),
                item.Has("year") ? int(item["year"].AsInt()) : -1, item["icon"].AsString() };
            if (upgrade.path == UpgradePath::WowPow && variant >= 0 &&
                (!repose || (upgrade.year >= 0 && upgrade.year != (variant >> 12 & 0xF))))
                continue;
            table.upgrades.push_back(std::move(upgrade));
        }
        const std::vector<Json>& paths = (*entry)["paths"].Items();
        for (size_t i = 0; i < 2 && i < paths.size(); i++)
        {
            table.pathNames[i] = Text(paths[i]["name"], language);
            table.pathDescriptions[i] = Text(paths[i]["description"], language);
        }
        for (const auto& [group, names] : (*entry)["groups"].Members())
        {
            int index = -1;
            std::from_chars(group.data(), group.data() + group.size(), index);
            if (index >= 0 && index < UpgradeGroupCount)
                table.groupNames[index] = GroupName(Text(names, language));
        }
        for (const Json& item : (*entry)["mods"].Items())
        {
            Upgrade mod;
            mod.bit = int(table.mods.size());
            mod.name = Text(item["name"], language);
            mod.icon = item["icon"].AsString();
            table.mods.push_back(std::move(mod));
        }
        return table;
    }

    std::vector<UpgradePath> UpgradeGroups(const UpgradeTable& table)
    {
        std::vector<UpgradePath> groups;
        for (const Upgrade& upgrade : table.upgrades)
            if (std::find(groups.begin(), groups.end(), upgrade.path) == groups.end())
                groups.push_back(upgrade.path);
        return groups;
    }

    int ChosenPath(uint16_t bits)
    {
        return !(bits >> UpgradePathChosenBit & 1) ? 0 : (bits >> UpgradePathSecondBit & 1) ? 2 : 1;
    }

    bool UpgradeBought(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade)
    {
        int bit = IsPath(upgrade) ? PathBit(table, bits, upgrade) : upgrade.bit;
        return bit >= 0 && (bits >> bit & 1) != 0;
    }

    bool UpgradeGreyed(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade)
    {
        int chosen = ChosenPath(bits);
        return IsPath(upgrade) && !table.keepsOtherPath && chosen != 0 && chosen != int(upgrade.path);
    }

    bool UpgradeShown(const UpgradeTable&, uint16_t bits, const Upgrade& upgrade)
    {
        int chosen = ChosenPath(bits);
        return !IsPath(upgrade) || chosen == 0 || chosen == int(upgrade.path);
    }

    uint16_t ToggleUpgrade(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade)
    {
        if (table.vehicle)
        {
            // Levels are bought in order: a level brings the ones below it, giving one back gives back the ones above.
            int first = upgrade.path == UpgradePath::Shield ? 0 : 5, level = upgrade.bit - first;
            uint16_t gauge = uint16_t(0x1F << first), lower = uint16_t(((1 << level) - 1) << first);
            return (bits >> upgrade.bit & 1) ? uint16_t(bits & ~(gauge & ~lower))
                                             : uint16_t(bits | lower | (1 << upgrade.bit));
        }
        if (IsPath(upgrade) && ChosenPath(bits) != int(upgrade.path))
        {
            // Choose this path, as the game does: a game that keeps both paths swaps their upgrades (the new path's come
            // from bits 11-13, the old one's go there); the others keep bits 6-8, so the bought ones move to the new path.
            if (table.keepsOtherPath && ChosenPath(bits) != 0)
            {
                const int first = PathFirstBit(table);
                const uint16_t mask = uint16_t((1 << PathLength(table)) - 1);
                uint16_t chosenPath = uint16_t(bits >> first & mask),
                         otherPath = uint16_t(bits >> UpgradeOtherPathBit & mask);
                bits = uint16_t((bits & ~(mask << first) & ~(mask << UpgradeOtherPathBit)) | otherPath << first |
                                chosenPath << UpgradeOtherPathBit);
            }
            bits |= 1 << UpgradePathChosenBit;
            bits = upgrade.path == UpgradePath::Second ? bits | (1 << UpgradePathSecondBit)
                                                       : bits & ~(1 << UpgradePathSecondBit);
            return bits | (1 << upgrade.bit);
        }
        return bits ^ uint16_t(1 << upgrade.bit);
    }

    uint16_t AllUpgrades(const UpgradeTable& table, uint16_t bits)
    {
        int chosen = ChosenPath(bits) == 0 ? 1 : ChosenPath(bits);
        for (const Upgrade& upgrade : table.upgrades)
        {
            if (IsPath(upgrade))
            {
                bits |= 1 << UpgradePathChosenBit;
                if (chosen == 2)
                    bits |= 1 << UpgradePathSecondBit;
                if (int(upgrade.path) != chosen)
                {
                    if (table.keepsOtherPath)
                        bits |= 1 << (UpgradeOtherPathBit + upgrade.bit - PathFirstBit(table));
                    continue;
                }
            }
            bits |= 1 << upgrade.bit;
        }
        return bits;
    }

    uint16_t NoUpgrades(const UpgradeTable& table, uint16_t bits) { return bits & ~UpgradeMask(table); }

    uint16_t EditorBits(const UpgradeTable& table, const figures::FigureStats& stats)
    {
        if (table.vehicle)
            return stats.upgrades;
        return uint16_t((stats.upgrades & 0x03FF) | (stats.wowPow & 1) << UpgradeWowPowBit |
                        (stats.otherPathUpgrades & 7) << UpgradeOtherPathBit);
    }

    void StoreEditorBits(const UpgradeTable& table, uint16_t bits, figures::FigureStats& stats)
    {
        constexpr uint16_t Field = 0x03FF; // the field's upgrade bits; 10-15 are not upgrades (Giants' count at 10-11)
        if (table.vehicle)
        {
            stats.upgrades = uint16_t((bits & Field) | (stats.upgrades & ~Field));
            return;
        }
        stats.upgrades = uint16_t((bits & Field) | (stats.upgrades & ~Field));
        stats.wowPow = uint8_t(bits >> UpgradeWowPowBit & 1);
        stats.otherPathUpgrades = uint8_t(bits >> UpgradeOtherPathBit & 7);
    }

    int BoughtCount(const UpgradeTable& table, uint16_t bits)
    {
        int count = 0;
        for (const Upgrade& upgrade : table.upgrades)
            count += UpgradeBought(table, bits, upgrade) ? 1 : 0;
        return count;
    }

    int MostUpgrades(const UpgradeTable& table)
    {
        int count = 0;
        for (const Upgrade& upgrade : table.upgrades)
            count += upgrade.path == UpgradePath::Second && !table.keepsOtherPath && !table.vehicle ? 0 : 1;
        return count;
    }

    std::string UpgradeLabel(const std::string& text, const std::string& language)
    {
        std::string button = language == "fr" ? "le bouton" : "the button", out;
        for (size_t i = 0; i < text.size(); i++)
        {
            char c = text[i];
            if (c == '&' && text.compare(i, 6, "&ICON(") == 0)
            {
                size_t close = text.find(')', i);
                if (close != std::string::npos)
                {
                    out += button;
                    i = close;
                    continue;
                }
            }
            if (c == '{' || c == '[' || c == '}' || c == ']')
            {
                if (c == '{' || c == '[')
                    out += button;
                continue;
            }
            out += c == '\n' || c == '\r' ? ' ' : c;
        }
        std::string tidy;
        for (char c : out)
            if (!(c == ' ' && (tidy.empty() || tidy.back() == ' ')))
                tidy += c;
        while (!tidy.empty() && tidy.back() == ' ')
            tidy.pop_back();
        return tidy;
    }

    std::string UpgradeName(const std::string& name, const std::string& language)
    {
        std::string text = UpgradeLabel(name, language);
        while (!text.empty() && text.back() == '.')
            text.pop_back();
        return text;
    }

    std::string UpgradeLine(const std::string& description, const std::string& language)
    {
        std::string text = UpgradeLabel(description, language);
        for (size_t i = 0; i + 1 < text.size(); i++)
            if ((text[i] == '.' || text[i] == '!') && text[i + 1] == ' ')
                return text.substr(0, i + (text[i] == '!' ? 1 : 0));
        while (!text.empty() && text.back() == '.')
            text.pop_back();
        return text;
    }
}
