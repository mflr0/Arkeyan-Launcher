#pragma once

// What the game page shows of a player's progress in a game: the achievements (the list read from the player's disc and cached
// by the disc check, with what the game recorded as unlocked) and the play time. docs/launcher_ui.md, "Achievements and play time".
#include "shared/collection/achievements.h"
#include "shared/collection/json.h"
#include "shared/collection/progress.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct AchievementRow
{
    uint32_t id = 0;
    std::string name;        // a hidden one that is still locked shows "Hidden achievement"
    std::string description; // unlocked: what it was for; locked: the game's own text for it
    uint32_t gamerscore = 0;
    bool hidden = false;
    bool unlocked = false;
    int64_t time = 0; // unix time of the unlock
    std::filesystem::path image; // the cached picture; empty when there is none
};

struct GameProgress
{
    bool hasList = false; // the cached list exists (the disc was checked by this version)
    std::vector<AchievementRow> rows;
    uint32_t unlocked = 0;
    uint32_t gamerscore = 0;      // of the unlocked ones
    uint32_t totalGamerscore = 0;
    progress::PlayTime play;
};

// The folder of a game's cached achievements (a game_art cache folder).
std::filesystem::path AchievementCacheFolder(std::string_view game);

// A Wii U edition keeps the names of the Xbox 360's achievements, by their number (art::ReadAwardNames), but neither their
// texts nor their pictures and points: the list in each of the launcher's languages, with what each asks in our own words.
// Imaginators' names are the developers' own: what each asks is its name. `levels`: the levels' names (art::ReadLevelNames).
std::map<std::string, achievements::List> AwardLists(std::string_view game,
    const std::map<uint32_t, std::map<std::string, std::string>>& names, const collection::Json& levels);

// The names of the levels and the awards in the languages added to a game that has one ("levels" and "awards", by language:
// Arkeyan-Builder's languages/names.json). Null when it has none.
collection::Json AddedNames(std::string_view game);

// Rows from a list and the unlocks, in the list's order; the texts are those of the list already (its language).
GameProgress BuildProgress(const achievements::List& list, const std::vector<progress::Unlock>& unlocks,
    const std::filesystem::path& imageFolder);

// The cached list in `language` (the launcher's language code) with the game's unlocks and play time. A Wii U
// edition's have the Xbox 360's points and pictures once that disc was read too, if they are the same (SharesAchievements).
GameProgress ReadGameProgress(std::string_view game, std::string_view language);

// "12 h 34", "34 min", "less than a minute".
std::string FormatPlayTime(int64_t seconds);
// "today", "yesterday", "3 days ago", else the date "2026-10-28". `now` and `time` are unix times, compared by local day.
std::string FormatLastPlayed(int64_t time, int64_t now);
// "2026-10-28" in local time.
std::string FormatDate(int64_t time);
std::string FormatClock(int64_t time); // "14:05", local time
