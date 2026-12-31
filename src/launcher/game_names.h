#pragma once

// Every game's name, in one place: the full official name ("Skylanders: Giants") and the short one ("Giants"). No screen,
// message or file name builds a game's name itself; it asks GameName (docs/launcher_ui.md, "Consistency"):
// the full name in titles, headers, Home's cards, messages and file names; the short name where room is tight (the
// sidebar's rows, chips, filters, a select's rows). Names are never translated.
#include <string_view>

enum class GameNameForm
{
    Full,
    Short
};

struct GameNames
{
    const char* id;
    const char* full;
    const char* shortName;
};

// The Skylanders games, the console ones in release order.
inline constexpr GameNames g_gameNames[] = {
    { "ssa", "Skylanders: Spyro's Adventure", "Spyro's Adventure" },
    { "ssa_wiiu", "Skylanders: Spyro's Adventure (Wii U)", "Spyro's Adventure (Wii U)" },
    { "giants", "Skylanders: Giants", "Giants" },
    { "swapforce", "Skylanders: Swap Force", "Swap Force" },
    { "swapforce_wiiu", "Skylanders: Swap Force (Wii U)", "Swap Force (Wii U)" },
    { "trapteam", "Skylanders: Trap Team", "Trap Team" },
    { "trapteam_wiiu", "Skylanders: Trap Team (Wii U)", "Trap Team (Wii U)" },
    { "superchargers", "Skylanders: SuperChargers", "SuperChargers" },
    { "superchargers_wiiu", "Skylanders: SuperChargers (Wii U)", "SuperChargers (Wii U)" },
    { "racing", "Skylanders: SuperChargers Racing", "SuperChargers Racing" },
    { "imaginators", "Skylanders: Imaginators", "Imaginators" },
    { "imaginators_wiiu", "Skylanders: Imaginators (Wii U)", "Imaginators (Wii U)" },
    // The phone and tablet games.
    { "battlegrounds", "Skylanders: Battlegrounds", "Battlegrounds" },
    { "lostislands", "Skylanders: Lost Islands", "Lost Islands" },
    { "cloudpatrol", "Skylanders: Cloud Patrol", "Cloud Patrol" },
    { "ssa_3ds", "Skylanders: Spyro's Adventure (3DS)", "Spyro's Adventure (3DS)" },
    { "giants_3ds", "Skylanders: Giants (3DS)", "Giants (3DS)" },
    { "swapforce_3ds", "Skylanders: Swap Force (3DS)", "Swap Force (3DS)" },
    { "trapteam_3ds", "Skylanders: Trap Team (3DS)", "Trap Team (3DS)" },
    { "racing_3ds", "Skylanders: SuperChargers Racing (3DS)", "SuperChargers Racing (3DS)" },
};

// The game's name by its id ("ssa", "giants"...); nullptr for an id that is not a game.
constexpr const char* GameName(std::string_view id, GameNameForm form = GameNameForm::Full)
{
    for (const GameNames& names : g_gameNames)
        if (id == names.id)
            return form == GameNameForm::Full ? names.full : names.shortName;
    return nullptr;
}
