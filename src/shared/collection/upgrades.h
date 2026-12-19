#pragma once

// What each upgrade of a figure is and where the figure keeps it, with the names, descriptions and prices the game
// shows: read from the player's disc at install (art::ExtractUpgrades, art/game_text.cpp) into
// <data>/<Game>/upgrades.json (game text: never shipped), with a plain fallback ("Upgrade 1"...) when nothing was
// extracted. For the Toy Box and Arkeyan Launcher. docs/runtime/host/figures.md ("Upgrades"),
// docs/runtime/host/collection.md ("Upgrades").
#include "catalogue.h"
#include "../figures/figure_tag.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace collection
{
    // The editors' working bits [V]: the figure's upgrade field (figures::FigureStats::upgrades, block 8 +0x10) bits
    // 0-9, then the extra area's +0x06 bits 0-3 as bits 10-13 (FigureStats::wowPow, otherPathUpgrades). One 16-bit
    // value drives the Edit sheets; EditorBits / StoreEditorBits convert. A vehicle's are its field as it is.
    constexpr int UpgradePathChosenBit = 0; // a path is chosen
    constexpr int UpgradePathSecondBit = 1; // ...and it is the second one (clear: the first)
    constexpr int UpgradeSoulGemBit = 9;
    constexpr int UpgradeWowPowBit = 10; // a repose figure's Wow Pow; a Sensei's Sky-Chi power
    // 11-13: the upgrades of the path not chosen, by their place in the path, which SuperChargers and Imaginators keep
    // when the path changes (UpgradeTable::keepsOtherPath); the chosen path's are bits 6-8 (a swapper half's: 5-6).
    constexpr int UpgradeOtherPathBit = 11;

    // The groups the games show, in this order. A vehicle's (SuperChargers' garage) are the shield's and the weapon's
    // five levels.
    enum class UpgradePath
    {
        Basic = 0,
        First = 1, // bits 6-8 (a swapper half: 5-6) when the first path is chosen
        Second = 2, // the same bits when the second path is chosen
        SoulGem = 3,
        WowPow = 4,
        Shield = 5, // a vehicle: bits 0-4, one a level
        Weapon = 6, // a vehicle: bits 5-9
    };
    constexpr int UpgradeGroupCount = 7;

    struct Upgrade
    {
        int bit = 0; // in the editors' bits; a path upgrade: its bit when its path is the chosen one (6-8; a half: 5-6)
        UpgradePath path = UpgradePath::Basic;
        int price = 0; // gold; 0 when it is not sold (a vehicle's: not known)
        std::string name; // as the game writes it; its button marks are kept (UpgradeLabel makes them words)
        std::string description;
        int year = -1; // a Wow Pow: the year code of the figures that have it (1 Giants, 2 Swap Force, 3 Trap Team)
        std::string icon = {}; // its picture on the disc, "<file>.<material>" (Swap Force and later); UpgradeIconPath
    };

    struct UpgradeTable
    {
        std::vector<Upgrade> upgrades; // group by group, in the game's order
        // The group's name as the game writes it, when the disc has one (Swap Force and later: "Basic Upgrades", "Soul
        // Gem"); the paths' are pathNames. Empty: the UI's own word.
        std::string groupNames[UpgradeGroupCount];
        std::string pathNames[2], pathDescriptions[2];
        bool fromDisc = false; // false: the plain fallback
        bool keepsOtherPath =
            false; // SuperChargers and Imaginators: the path not chosen keeps its upgrades (bits 11-13)
        bool vehicle = false; // the shield's and the weapon's levels
        // A vehicle's mods from SuperChargers' disc: four Performance, four Specialty, four Horns (figures::VehicleModsOwned's
        // kinds), name and icon only. Empty without the disc.
        std::vector<Upgrade> mods;
    };

    // The upgrades of `toy` in `game`, in `language` (any code the disc has; else English, else the disc's first
    // language). A toy type the game defines as another's alternate (Legendary Bash, Dark Spyro) gets its base toy's
    // list. With a `variant` (the figure's variant id), the Wow Pow listed is only the one of its year, and none for a
    // figure that is not a repose; -1 keeps every Wow Pow the toy has.
    UpgradeTable Upgrades(
        const Toy& toy, const std::string& game, const std::string& language = "en", int variant = -1);

    // The groups the table has, in order.
    std::vector<UpgradePath> UpgradeGroups(const UpgradeTable& table);
    // 0: no path chosen; 1 or 2: the chosen one.
    int ChosenPath(uint16_t bits);

    // The Edit sheets' rules (Toy Box and Arkeyan Launcher). A path upgrade counts as bought on the chosen path (bits
    // 6-8) and, in a game that keeps both paths, on the other one (bits 11-13); elsewhere the other path's are greyed.
    bool UpgradeBought(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade);
    bool UpgradeGreyed(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade);
    // The sheet's list: every upgrade, but once a path is chosen only that path's.
    bool UpgradeShown(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade);
    // Buys or gives back one upgrade. On a path that is not chosen it first switches to it as the game does (a game
    // that keeps both paths swaps their upgrades; the others move the bought ones to the new path), then toggles. A
    // vehicle's level buys the levels below it, and giving one back gives back the ones above.
    uint16_t ToggleUpgrade(const UpgradeTable& table, uint16_t bits, const Upgrade& upgrade);
    // Everything of the table bought (the chosen path, else the first; both in a game that keeps both); nothing.
    uint16_t AllUpgrades(const UpgradeTable& table, uint16_t bits);
    uint16_t NoUpgrades(const UpgradeTable& table, uint16_t bits);
    int BoughtCount(const UpgradeTable& table, uint16_t bits);
    // How many can be bought at once: one path's, unless the game keeps both.
    int MostUpgrades(const UpgradeTable& table);
    // The Edit sheets' working bits from a figure, and back. Bits 10-15 of the upgrade field are not upgrades (Giants'
    // collection count at 10-11) and stay as they were; so do the extra area's other bits.
    uint16_t EditorBits(const UpgradeTable& table, const figures::FigureStats& stats);
    // A vehicle's gauge (0 shield, 1 weapon) at `level` 0-5 in the upgrade bits: one bit a level, from its first.
    uint16_t VehicleLevelBits(uint16_t bits, int gauge, int level);
    void StoreEditorBits(const UpgradeTable& table, uint16_t bits, figures::FigureStats& stats);

    // A name or description for display: the game's button marks become "the button" / "le bouton", line breaks and
    // doubled spaces go; the description is cut to its first sentence.
    std::string UpgradeLabel(const std::string& text, const std::string& language);
    std::string UpgradeName(
        const std::string& name, const std::string& language); // UpgradeLabel without a final full stop
    std::string UpgradeLine(const std::string& description, const std::string& language);

    // A creation crystal's upgrade picture (Imaginators' upgrades.json, "crystal_classes" and "crystal_elements"): bit
    // 0-11 of figures::CrystalUpgradeGroups, the elemental attack's by the crystal's element, the others by its battle
    // class. Upgrade::icon's form (UpgradeIconPath, game "imaginators"); empty when none was read.
    std::string CrystalUpgradeIcon(int battleClass, Element element, int bit);
    // The creation crystal's class upgrade name from the disc, with English fallback.
    std::string CrystalUpgradeName(int battleClass, int bit, const std::string& language);

    // A creation crystal's attacks, by kind (the first three figures::CrystalUpgradeGroups: 0 elemental, 1 primary, 2
    // specialist): the creation holds the one chosen per kind, each attack its own mastered bit.
    int CrystalAttackPart(const figures::CrystalStats& c, int kind, Element element, int attack); // its part id
    int CrystalAttack(const figures::CrystalStats& c, int kind, Element element); // the chosen one
    void SetCrystalAttack(figures::CrystalStats& c, int kind, Element element, int attack);
    // The upgrade bit mastering `attack`: its place in the class's tree, which orders the specialist attacks its own way.
    int CrystalMasteredBit(int battleClass, int kind, int attack);
    // Masters `attack` or not; a specialist one also sets the specialist unlock (bit 10), never cleared here.
    void SetCrystalMastered(figures::CrystalStats& c, int kind, int attack, bool mastered);

    // <data>/<Game>/upgrades.json (ARKEYAN_DATA moves the data root for tests).
    std::filesystem::path UpgradeFile(std::string_view game);

    // Imaginators' creation parts: the name the game shows for a part id (a crystal recipe's head, weapon, power...), in
    // `language` or else the disc's first language; empty when <data>/<Game>/parts.json (art::ExtractPartNames, read
    // from the player's disc) does not have it.
    std::string PartName(const std::string& game, int id, std::string_view language);
    std::filesystem::path PartFile(std::string_view game);
}
