#include "launcher/game_progress.h"
#include "launcher/game_install.h"
#include "launcher/i18n.h"
#include "launcher/launcher.h"
#include "shared/art/game_art.h"
#include "shared/collection/save_backup.h"
#include <cstdlib>
#include <ctime>
#include <fmt/format.h>
#include <span>
#include <utility>

namespace
{
    std::tm LocalTime(int64_t time)
    {
        std::time_t t = std::time_t(time);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        return local;
    }

    // Days since 1970-01-01 of a civil date (proleptic Gregorian).
    int64_t DaysFromCivil(int64_t y, int64_t m, int64_t d)
    {
        y -= m <= 2;
        int64_t era = (y >= 0 ? y : y - 399) / 400;
        int64_t yoe = y - era * 400;
        int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + doe - 719468;
    }

    int64_t LocalDay(int64_t time)
    {
        std::tm local = LocalTime(time);
        return DaysFromCivil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
    }

    // What an achievement of a Wii U game asks: SuperChargers' (60 to 111), Spyro's Adventure's titles (1 to 19); `value`:
    // the number in the text, or the id of the level whose name is.
    struct Task
    {
        uint32_t id;
        const char* text;
        const char* value = "";
    };
    constexpr const char* FinishLevel = N_("Finish the level “{}”");
    constexpr const char* ReachRank = N_("Reach Portal Master rank {}");
    constexpr const char* EarnEmblems = N_("Earn {} gold emblems");
    constexpr const char* UseSkylanders = N_("Use {} different Skylanders");
    constexpr Task Tasks[] = {
        { 1, N_("Use a Skylander of every element") },
        { 2, N_("Use a Skylander that isn't in the starter pack") },
        { 3, N_("Find every story scroll") },
        { 4, UseSkylanders, "12" },
        { 5, N_("Win every Heroic Challenge with the same Skylander") },
        { 6, N_("Collect {} hats"), "10" },
        { 7, UseSkylanders, "24" },
        { 8, UseSkylanders, "16" },
        { 9, N_("Earn all the other titles") },
        { 10, N_("Use every Skylander") },
        { 11, N_("Find the Soul Gems of the starter pack's Skylanders") },
        { 12, N_("Finish the story") },
        { 13, N_("Collect {} Legendary Treasures"), "10" },
        { 14, UseSkylanders, "8" },
        { 15, N_("Finish every level completely") },
        { 16, N_("Find every Soul Gem") },
        { 17, N_("Find {} story scrolls"), "10" },
        { 18, N_("Collect every Legendary Treasure") },
        { 19, N_("Collect every hat") },
        { 60, N_("Finish the story on Nightmare difficulty") },
        { 64, FinishLevel, "intro1/intro1" },
        { 71, FinishLevel, "sky1/sky1" },
        { 74, FinishLevel, "sky2/sky2" },
        { 75, FinishLevel, "sky3/sky3" },
        { 76, FinishLevel, "quest1/quest1" },
        { 77, FinishLevel, "mag1/mag1" },
        { 78, FinishLevel, "nat1/nat1" },
        { 79, FinishLevel, "nat2/nat2" },
        { 80, FinishLevel, "nat3/nat3" },
        { 81, FinishLevel, "quest3/quest3" },
        { 82, FinishLevel, "dark1/dark1" },
        { 83, FinishLevel, "quest2/quest2" },
        { 85, N_("Earn every star of the land vehicles") },
        { 86, N_("Defeat the Darkness") },
        { 87, ReachRank, "10" },
        { 88, ReachRank, "25" },
        { 89, ReachRank, "40" },
        { 90, ReachRank, "55" },
        { 91, ReachRank, "70" },
        { 92, N_("Defeat an enemy while supercharged") },
        { 93, N_("Fit a mod to a vehicle") },
        { 94, N_("Fit {} different mods to one vehicle"), "3" },
        { 95, N_("Collect {} vehicle mods"), "4" },
        { 96, N_("Upgrade a vehicle completely") },
        { 97, N_("Sound a vehicle's horn") },
        { 98, N_("Finish a race") },
        { 99, N_("Win a race") },
        { 100, N_("Win a race on every difficulty") },
        { 101, N_("Share a vehicle with another player") },
        { 102, N_("Collect {} Skystones"), "43" },
        { 103, N_("Win {} games of Skystones"), "15" },
        { 104, N_("Show {} Legendary Treasures in the Academy at once"), "5" },
        { 105, N_("Collect {} Legendary Treasures"), "10" },
        { 106, N_("Open {} Live Wire locks"), "15" },
        { 107, EarnEmblems, "6" },
        { 108, EarnEmblems, "12" },
        { 109, N_("Finish {} of Hugo's quests"), "10" },
        { 110, N_("Finish {} of Tessa's quests"), "10" },
        { 111, N_("Finish one of Buzz's driver quests") },
    };

    // Imaginators' Wii U edition: the same numbers mean something else, and its names are the developers' ("Level_508"), so
    // what each asks is its name too. Three keep the name of their adventures.
    constexpr const char* FinishAdventures = N_("Finish 3 adventures in “{}”");
    constexpr const char* EarnStars = N_("Earn {} level stars");
    constexpr Task ImaginatorsTasks[] = {
        { 60, FinishLevel, "2016/level_508/level_508" },
        { 64, FinishLevel, "2016/level_504/level_504" },
        { 71, FinishLevel, "2016/level_509/level_509" },
        { 74, FinishLevel, "2016/level_501/level_501" },
        { 75, FinishLevel, "2016/level_503/level_503" },
        { 76, FinishLevel, "2016/level_502/level_502" },
        { 77, FinishLevel, "2016/level_500/level_500" },
        { 78, FinishLevel, "2016/level_506/level_506" },
        { 79, FinishLevel, "2016/level_505/level_505" },
        { 80, FinishLevel, "2016/level_510/level_510" },
        { 81, FinishAdventures },
        { 82, FinishAdventures },
        { 83, FinishAdventures },
        { 88, N_("Open a first Sensei Realm") },
        { 89, N_("{}: win the Gong Challenge without being hit"), "2016/level_508/level_508" },
        { 90, N_("{}: send Eruptor down the river alone on a raft"), "2016/level_504/level_504" },
        { 91, N_("{}: blow up 15 barrels and crates"), "2016/level_509/level_509" },
        { 92, N_("{}: eat 5 bunches of bananas"), "2016/level_501/level_501" },
        { 93, N_("{}: destroy every crate of the cargo ship with the wrecking ball"), "2016/level_503/level_503" },
        { 94, N_("{}: knock down 9 trees with fizzy bottles"), "2016/level_502/level_502" },
        { 95, N_("{}: score more than 4000 points in the cake video game"), "2016/level_500/level_500" },
        { 96, N_("{}: visit every island on the way down from the temple"), "2016/level_506/level_506" },
        { 97, N_("{}: destroy 25 falling boulders"), "2016/level_505/level_505" },
        { 98, N_("{}: break the scoreboard of Kaos's game show"), "2016/level_510/level_510" },
        { 99, N_("Finish the story") },
        { 100, N_("Take a selfie in the Hall of Selfies") },
        { 101, N_("Earn the 3 stars of a level") },
        { 102, N_("Win 10 Troll Radio challenges") },
        { 103, N_("Solve 10 lock puzzles") },
        { 104, N_("Win 10 Creation Clash matches") },
        { 105, N_("Win 3 Battle Gong challenges") },
        { 106, N_("Go down a rabbit hole on the M.A.P.") },
        { 107, EarnStars, "5" },
        { 108, EarnStars, "10" },
        { 109, EarnStars, "20" },
        { 110, N_("Take a Sensei to level 20") },
        { 111, N_("Open a Sensei Shrine") },
        { 115, N_("Open 50 Imaginite Chests") },
        { 116, N_("Give an Imaginator a rare weapon") },
        { 117, N_("Give an Imaginator an epic weapon") },
        { 118, N_("Give an Imaginator an ultimate weapon") },
        { 119, N_("Equip an Imaginator with ultimate gear only") },
    };
}

std::map<std::string, achievements::List> AwardLists(std::string_view game,
    const std::map<uint32_t, std::map<std::string, std::string>>& names, const collection::Json& levels)
{
    const bool imaginators = FirstEdition(game) == "imaginators";
    const std::span<const Task> tasks = imaginators ? std::span<const Task>(ImaginatorsTasks) : Tasks;
    std::map<std::string, achievements::List> lists;
    for (const i18n::Language& language : i18n::Languages())
        for (const auto& [id, byLanguage] : names)
        {
            achievements::Info info{ .id = id };
            if (const auto name = byLanguage.find(language.code); name != byLanguage.end())
                info.name = name->second;
            for (const Task& task : tasks)
                if (task.id == id)
                {
                    std::string value = task.value;
                    if (task.text == FinishAdventures)
                        value = info.name;
                    else if (value.find('/') != std::string::npos)
                    {
                        const collection::Json& level = levels[value];
                        value = level[language.code].AsString();
                        if (value.empty())
                            value = level["en"].AsString();
                    }
                    std::string& text = info.unlockedDescription = i18n::TrIn(language.code, task.text);
                    if (const size_t at = text.find("{}"); at != std::string::npos)
                        text.replace(at, 2, value);
                    if (imaginators)
                        info.name = std::exchange(text, {});
                }
            lists[language.code].items.push_back(std::move(info));
        }
    return lists;
}

std::filesystem::path AchievementCacheFolder(std::string_view game)
{
    std::filesystem::path cache = art::CacheFolder(game);
    return cache.empty() ? cache : cache / "achievements";
}

GameProgress BuildProgress(const achievements::List& list, const std::vector<progress::Unlock>& unlocks,
    const std::filesystem::path& imageFolder)
{
    GameProgress result;
    result.hasList = !list.items.empty();
    for (const achievements::Info& info : list.items)
    {
        AchievementRow row;
        row.id = info.id;
        row.gamerscore = info.gamerscore;
        row.hidden = info.hidden;
        for (const progress::Unlock& unlock : unlocks)
            if (unlock.id == info.id)
            {
                row.unlocked = true;
                row.time = unlock.time;
            }
        // The game's own text for a locked one; a hidden one keeps its name to itself until it is unlocked.
        row.name = info.hidden && !row.unlocked ? Tr("Hidden achievement") : info.name;
        row.description =
            row.unlocked || info.lockedDescription.empty() ? info.unlockedDescription : info.lockedDescription;
        if (!imageFolder.empty() && info.imageId != 0)
        {
            std::filesystem::path image = achievements::CachedImage(imageFolder, info.imageId);
            std::error_code error;
            if (std::filesystem::exists(image, error))
                row.image = image;
        }
        result.totalGamerscore += info.gamerscore;
        if (row.unlocked)
        {
            result.unlocked++;
            result.gamerscore += info.gamerscore;
        }
        result.rows.push_back(std::move(row));
    }
    return result;
}

collection::Json AddedNames(std::string_view game)
{
    collection::Json names;
    std::string error;
    if (!collection::Json::Parse(savebackup::ReadFile(GameFileOf(game, "languages") / "names.json"), names, error))
        return {};
    return names;
}

namespace
{
    // The list's names in the languages added to the game, English for one that was not: its own are in its one language.
    void TakeAddedNames(achievements::List& list, std::string_view game, std::string_view language)
    {
        const collection::Json added = AddedNames(game);
        std::map<uint32_t, std::map<std::string, std::string>> names;
        for (const auto& [id, byLanguage] : added["awards"].Members())
        {
            std::string name = byLanguage[std::string(language)].AsString();
            if (name.empty())
                name = byLanguage["en"].AsString();
            names[uint32_t(std::strtoul(id.c_str(), nullptr, 10))][std::string(language)] = std::move(name);
        }
        const auto lists = AwardLists(game, names, added["levels"]);
        const auto found = lists.find(std::string(language));
        if (found == lists.end())
            return;
        for (achievements::Info& info : list.items)
            for (const achievements::Info& named : found->second.items)
                if (named.id == info.id && !named.name.empty())
                {
                    info.name = named.name;
                    if (!named.unlockedDescription.empty())
                        info.unlockedDescription = named.unlockedDescription;
                }
    }
}

GameProgress ReadGameProgress(std::string_view game, std::string_view language)
{
    std::filesystem::path images = AchievementCacheFolder(game);
    achievements::List list = achievements::ReadCache(images, language);
    TakeAddedNames(list, game, language);
    if (const GameInfo* info = FindGame(game); info != nullptr && SharesAchievements(*info))
    {
        images = AchievementCacheFolder(info->editionOf);
        const achievements::List rewards = achievements::ReadCache(images, language);
        if (list.items.empty())
            list = rewards; // Trap Team's Wii U files name none
        else
            achievements::AddRewards(list, rewards);
    }
    GameProgress result;
    std::filesystem::path folder = progress::Folder(game);
    std::vector<progress::Unlock> unlocks;
    if (!folder.empty())
        unlocks = progress::ReadUnlocks(folder);
    if (!images.empty())
        result = BuildProgress(list, unlocks, images);
    if (!folder.empty())
        result.play = progress::ReadPlayTime(folder);
    return result;
}

std::string FormatPlayTime(int64_t seconds)
{
    int64_t minutes = seconds / 60;
    if (minutes <= 0)
        return Tr("less than a minute");
    if (minutes < 60)
        return Tf("{} min", minutes);
    return fmt::format("{} h {:02}", minutes / 60, minutes % 60);
}

std::string FormatDate(int64_t time)
{
    std::tm local = LocalTime(time);
    return fmt::format("{:04}-{:02}-{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
}

std::string FormatClock(int64_t time)
{
    const std::tm local = LocalTime(time);
    return fmt::format("{:02}:{:02}", local.tm_hour, local.tm_min);
}

std::string FormatLastPlayed(int64_t time, int64_t now)
{
    int64_t days = LocalDay(now) - LocalDay(time);
    if (days <= 0)
        return Tr("today");
    if (days == 1)
        return Tr("yesterday");
    if (days < 31)
        return Tf("{} days ago", days);
    return FormatDate(time);
}
