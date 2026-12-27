#include "launcher/game_progress.h"
#include "launcher/i18n.h"
#include "launcher/launcher.h"
#include "shared/art/game_art.h"
#include <ctime>
#include <fmt/format.h>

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

    // What an achievement of SuperChargers asks; `value`: the number in the text, or the id of the level whose name is.
    struct Task
    {
        uint32_t id;
        const char* text;
        const char* value = "";
    };
    constexpr const char* FinishLevel = N_("Finish the level “{}”");
    constexpr const char* ReachRank = N_("Reach Portal Master rank {}");
    constexpr const char* EarnEmblems = N_("Earn {} gold emblems");
    constexpr Task Tasks[] = {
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
}

std::map<std::string, achievements::List> AwardLists(
    const std::map<uint32_t, std::map<std::string, std::string>>& names, const collection::Json& levels)
{
    std::map<std::string, achievements::List> lists;
    for (const i18n::Language& language : i18n::Languages())
        for (const auto& [id, byLanguage] : names)
        {
            achievements::Info info{ .id = id };
            if (const auto name = byLanguage.find(language.code); name != byLanguage.end())
                info.name = name->second;
            for (const Task& task : Tasks)
                if (task.id == id)
                {
                    std::string value = task.value;
                    if (task.text == FinishLevel)
                    {
                        const collection::Json& level = levels[value];
                        value = level[language.code].AsString();
                        if (value.empty())
                            value = level["en"].AsString();
                    }
                    std::string& text = info.unlockedDescription = i18n::TrIn(language.code, task.text);
                    if (const size_t at = text.find("{}"); at != std::string::npos)
                        text.replace(at, 2, value);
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

GameProgress ReadGameProgress(std::string_view game, std::string_view language)
{
    std::filesystem::path images = AchievementCacheFolder(game);
    achievements::List list = achievements::ReadCache(images, language);
    if (const GameInfo* info = FindGame(game); info != nullptr && info->editionOf != nullptr)
    {
        images = AchievementCacheFolder(info->editionOf);
        achievements::AddRewards(list, achievements::ReadCache(images, language));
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
