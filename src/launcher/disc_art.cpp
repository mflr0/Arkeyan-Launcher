#include "launcher/disc_art.h"
#include "launcher/android_package.h"
#include "launcher/game_progress.h"
#include "shared/art/ctr_disc.h"
#include "shared/art/game_art.h"
#include "shared/art/game_text.h"
#include "shared/collection/datadir.h"
#include "shared/vfs.h"
#include <fstream>
#include <iterator>

GameArt ReadGameArt(const GameInfo& game, const std::string& image, const std::string& xexSha256)
{
    GameArt art;
    art.assets.Init(game.id);
    const std::filesystem::path awards = AchievementCacheFolder(game.id);
    // The achievements: the list, its texts and pictures, cached once for this program (game_progress.h).
    const bool awardsMissing = !awards.empty() && !achievements::CacheIsCurrent(awards, xexSha256);
    switch (game.platform)
    {
    case GamePlatform::Xbox360:
    {
        DiscFileSystem disc;
        if (!disc.Open(image.c_str()))
            break;
        if (const std::vector<uint8_t> xex = disc.ReadAll("default.xex"); !xex.empty())
        {
            art.meta = ReadTitleMetadata(xex);
            if (awardsMissing)
                achievements::WriteCache(awards, xexSha256, xex);
        }
        art.assets.ExtractFromDisc(disc, art.meta);
        break;
    }
    case GamePlatform::Wii:
    case GamePlatform::WiiU:
    {
        DiscFileSystem disc;
        if (!disc.Open(image.c_str()))
            break;
        art.assets.ExtractFromDisc(disc, art.meta);
        // The achievements its Xbox 360 edition has: their names.
        if (game.platform == GamePlatform::WiiU && awardsMissing)
        {
            const art::Disc files = art::ReadFrom(disc);
            achievements::WriteCache(awards, xexSha256,
                AwardLists(game.id, art::ReadAwardNames(game.id, files), art::ReadLevelNames(game.id, files)));
        }
        break;
    }
    case GamePlatform::N3DS:
    {
        disc::CtrTitle title;
        if (std::string error; !title.Open(image.c_str(), error))
            break;
        art.assets.ExtractFrom(art::ReadFrom(title));
        std::ifstream icon(datadir::FromText(art::CachedPath(game.id, art::Role::TitleIcon)), std::ios::binary);
        art.meta.iconPng.assign(std::istreambuf_iterator<char>(icon), std::istreambuf_iterator<char>());
        break;
    }
    case GamePlatform::Android: art.assets.ExtractFrom(androidpackage::ReadData(image)); break;
    case GamePlatform::PS3:
    case GamePlatform::PS4: break;
    }
    return art;
}
