#include "launcher/env.h"
#include "launcher/game_names.h"
#include "launcher/i18n.h"
#include "launcher/launcher.h"
#include <algorithm>

// Hashes identify the player's own default.xex, its loaded image (decrypted, decompressed) and its files (contentSha256);
// they are not game content.
namespace
{
    const GameRelease SpyrosAdventureReleases[] = {
        // Redump "Skylanders - Spyro's Adventure (USA, Europe) (En,Fr,De,Es,It,Nl,Sv,No,Da,Fi)", XGD3, 8738846720 bytes.
        // SHA-256 of its default.xex (12595200 bytes), computed from the player's image.
        { "USA, Europe", 0x415608AB, 0x53CE7B97, 0x00000002,
            "e195f5130c1e23fb4654baf7c383ef97d02c89aeb7d4389705ae31235646ef7b",
            "f53c42d4e3575f56d39ffa2428bcf86923b7dd80e5b59927b86cf070b33b4c62" },
    };

    const GameRelease GiantsReleases[] = {
        // Redump "Skylanders - Giants (USA, Europe) (En,Fr,De,Es,It,Nl,Pt,Sv,No,Da,Fi)", XGD3, 8738846720 bytes.
        // SHA-256 of its default.xex (7020544 bytes), computed from the player's image. Its files' fingerprint (988 files,
        // 8354790081 bytes): `--disc-digest` on a good image.
        { "USA, Europe", 0x415608DA, 0x52FFE94B, 0x00000002,
            "12d1e29e4f07fbc559bc1a4988dd6bf346c3d16e30cbf862e2683e862f9fc09e",
            "43a64a6d9795408e48fd39cb655361dc1be4ef9f22f60ddc09621139aa4c4b17",
            "6d1f3cfe9bfe3b0106251414b0daf3ba1d6fa91a9129d29c6b9bd528af41fbec" },
    };

    const GameRelease SwapForceReleases[] = {
        // Redump "Skylanders - Swap Force (USA, Australia) (En,Fr)", XGD3, 8738846720 bytes.
        // SHA-256 of its default.xex (18563072 bytes), computed from the player's image.
        { "USA, Australia", 0x415608E9, 0x22F1FB91, 0x00000021,
            "5d9a3bc3c2d85ed59684a9c5f94daf6bffcfdfedcef7650a866737edbf3f4ac3",
            "f6648b7ea47b43136e82e2b7dab5935018e86983179c4db6ecef177c5a1edf26" },
        // Redump "Skylanders - Swap Force (Europe) (Es,It)", XGD3, 8738846720 bytes: the same game code, another XEX header.
        { "Europe", 0x415608E9, 0x74FDDE06, 0x0000001C,
            "3db455f6ee17e8cb3a4d58873d96583d9160396d360a0130e5eb88adad8a5518",
            "f6648b7ea47b43136e82e2b7dab5935018e86983179c4db6ecef177c5a1edf26" },
    };

    const GameRelease TrapTeamReleases[] = {
        // Redump "Skylanders - Trap Team (Europe) (En,De)" and "(Fr,Nl)", 8738846720 bytes: the same loaded image, only the XEX header differs.
        { "Europe", 0x41560911, 0x7A74A451, 0x00000014,
            "f1d2373e4507e21cc371e6f22d02e909602a1b5bc4704896c3c099cc64002a35",
            "265c807d93716525e611839fb30859c1eb8a2a7cc700074d57f7b4cb3f78d458" },
        { "Europe (Fr, Nl)", 0x41560911, 0x3AF0B6AF, 0x00000012,
            "95e273f479ad71198d7daaa6234e6ee6364861ce29b002ba782154a1fcf08d3c",
            "265c807d93716525e611839fb30859c1eb8a2a7cc700074d57f7b4cb3f78d458" },
    };

    const GameRelease SuperChargersReleases[] = {
        // Redump "Skylanders - SuperChargers (Europe)", 8738846720 bytes.
        { "Europe", 0x4156091F, 0x74144F53, 0x00000007,
            "02ff6672d460c9aaa54e69d584af67a7138c6c93cde5e04b0da4284207be7c61",
            "f2c26c0153255c100bd5f1baceec7f2d3f26903f79047a0dc6ceb51d9a8e70bc" },
        // Redump "Skylanders - SuperChargers (Europe) (Fr,Nl)", 8738846720 bytes: an earlier build with other strings, the
        // same functions and addresses, so the same game tools build it.
        { "Europe (Fr, Nl)", 0x4156091F, 0x504D9445, 0x00000004,
            "c6b1d7a32195ace94f31a49d750b06b01c817ed70ce3a41f3d977d3d80241f10",
            "467e8e56777fd2379ac5585338968c3a467117c22034bc89d7bfad538c25d8ff" },
    };

    const GameRelease ImaginatorsReleases[] = {
        // Redump "Skylanders - Imaginators (Europe) (Fr,Nl)", 8738846720 bytes.
        // SHA-256 of its default.xex (25739264 bytes), computed from the player's image.
        { "Europe", 0x41560930, 0x0133F901, 0x00000004,
            "1c6d7e05ef6d30ba0b86ff3a810ba115bef3050998254471230cd8c07641d0ac",
            "4f793c38af18299cc2dd71a062dcd5ab5e9c4fb8b42769b791bd947a32859d02" },
    };

    // SHA-256 of the two files of the player's own copy.
    const AndroidRelease BattlegroundsRelease = { "1.3.3", "com.activision.skylanders.battlegrounds",
        "2df49d6056957f7d5c46219f0321045f81b3bc597bf19b3682566d7c98610a5d",
        "main.29.com.activision.skylanders.battlegrounds.obb",
        "61546c15ef97d9e2118c64315c7faac0b56a35d643e9c99a2386d34e71d85960" };

    const AndroidRelease LostIslandsRelease = { "2.0.2", "com.activision.skylanders.lostislands",
        "e434caf889941c1f283b71d2881b7fb2dc12583719a93ccdb14b47c1f1bb1c35",
        "main.2551671.com.activision.skylanders.lostislands.obb",
        "cd32ad66d1c4d0552f90babab59084cfecb2246193f6e49ecb0841f83e6b41bf" };

    const AndroidRelease CloudPatrolRelease = { "1.9.6", "com.activision.skylanders.cloudpatrol",
        "3d7519cf457f95f91b3a297f6ddf1e0279be0fc738647252ae19af8f4faacd23",
        "main.39758.com.activision.skylanders.cloudpatrol.obb",
        "915c6f1045c734bce1a5e159073017fad40071bd043a99a4b8e54e9459935a14" };

    // SHA-256 of code/tfbGame_cafe.rpx: the title came out in Japan alone, and has no update.
    const WiiURelease SpyrosAdventureWiiUReleases[] = {
        { "1.0", "code/tfbGame_cafe.rpx", "8be8316c9b0518779339c0248abb1dde7baf2c2428eafe6e25ead83e91ec7dd3" },
    };

    // SHA-256 of Swap Force's code/nova-cafe-fin.rpx (Europe): the base game's, then the update's (title version 16).
    const WiiURelease SwapForceWiiUReleases[] = {
        { "1.0", "code/nova-cafe-fin.rpx", "c1834c2a276fa81e13f74fcf2e536082a431e5d64f96025f2fdadd7578d828fe" },
        { "16", "code/nova-cafe-fin.rpx", "e67af72574d69085e2a42b6c0df026901004a225f1bbadf265e573d3dd51c535" },
    };

    // SHA-256 of code/tfbGame_cafe.rpx (Europe): the base game's, then the update's (title version 16).
    const WiiURelease TrapTeamWiiUReleases[] = {
        { "1.0", "code/tfbGame_cafe.rpx", "39d435ca08fb8dc95784b62af9351313ace6c87dc0855af9d84376e41b8660af" },
        { "16", "code/tfbGame_cafe.rpx", "00ba8c3cf0142dfe19d7101a7a11c6694aa09bf909693dd3581ce98dbe17d923" },
    };

    // SHA-256 of code/nova-cafe-fin.rpx (Europe): the base game's, then the update's (title version 97).
    const WiiURelease SuperChargersWiiUReleases[] = {
        { "1.0", "code/nova-cafe-fin.rpx", "8a3e09e72faa0829585d97a85e14ae3de18dd9a92a6610f68070e55a6dad7a69" },
        { "97", "code/nova-cafe-fin.rpx", "7c6f6efc27feb997e96ef298f238204afe0b572193f94e4121f21d0f69eaead4" },
    };

    // ... and Imaginators' (Europe): the base game's, then the update's (title version 16).
    const WiiURelease ImaginatorsWiiUReleases[] = {
        { "1.0", "code/nova-cafe-fin.rpx", "3d4470c5d662a12d02ded65b1ec5ca607e16e8c7794039ec1ba7d9f7011ca74b" },
        { "16", "code/nova-cafe-fin.rpx", "f60b8ebc30f5ad4ccf2aaef4bedb2f3b66f653fc72cc6963e9d51865a0d7d18b" },
    };

    // SHA-256 of each 3DS game's program (.code, decompressed; Europe).
    constexpr char SpyrosAdventure3dsCode[] = "60bbc10fbe0f7d23a64fda80a56b63f2e393f0c3de4427ab56bd2ee61a8e5b07";
    constexpr char Giants3dsCode[] = "06b57a5fd53255c2683775f03d6982b5186b25ad9803fd9e1ffa2362a6127b99";
    constexpr char SwapForce3dsCode[] = "3d31eddc755ab151276d4b5ab2dee0d99e4011ebeb969b967a19986ad69e5bdd";
    constexpr char TrapTeam3dsCode[] = "3fe7ae31bcbcb889206eaa230e74f65dc5856ed205c35030e11141cbba802c8c";
    constexpr char Racing3dsCode[] = "14cf03fc1593a0aadc302c6af695f77dbe320990431fbdbe3cab15dfa8909f8e";

    // `runtime` is the executable the player kit builds for the game (its config/<id>/game.txt).
    const GameInfo Games[] = {
        { "ssa", GameName("ssa"), SpyrosAdventureReleases, "Skylanders Spyro's Adventure", "SSARecomp" },
        { "ssa_wiiu", GameName("ssa_wiiu"), {}, "Skylanders Spyro's Adventure Wii U", nullptr, GamePlatform::WiiU,
            "0005000010142D00", nullptr, SpyrosAdventureWiiUReleases, "ssa", "AS7" },
        { "giants", GameName("giants"), GiantsReleases, "Skylanders Giants", "SGRecomp" },
        { "swapforce", GameName("swapforce"), SwapForceReleases, "Skylanders Swap Force", "SSFRecomp" },
        { "swapforce_wiiu", GameName("swapforce_wiiu"), {}, "Skylanders Swap Force Wii U", nullptr, GamePlatform::WiiU,
            "0005000010140400", nullptr, SwapForceWiiUReleases, "swapforce", "ASF" },
        { "trapteam", GameName("trapteam"), TrapTeamReleases, "Skylanders Trap Team", "TTRecomp" },
        { "trapteam_wiiu", GameName("trapteam_wiiu"), {}, "Skylanders Trap Team Wii U", nullptr, GamePlatform::WiiU,
            "0005000010181F00", nullptr, TrapTeamWiiUReleases, "trapteam", "BK7" },
        { "superchargers", GameName("superchargers"), SuperChargersReleases, "Skylanders SuperChargers" },
        { "superchargers_wiiu", GameName("superchargers_wiiu"), {}, "Skylanders SuperChargers Wii U", nullptr,
            GamePlatform::WiiU, "00050000101BFC00", nullptr, SuperChargersWiiUReleases, "superchargers", "BS5" },
        { "racing", GameName("racing"), {}, "Skylanders SuperChargers Racing", nullptr, GamePlatform::Wii, "SKNP52" },
        { "imaginators", GameName("imaginators"), ImaginatorsReleases, "Skylanders Imaginators" },
        { "imaginators_wiiu", GameName("imaginators_wiiu"), {}, "Skylanders Imaginators Wii U", nullptr,
            GamePlatform::WiiU, "00050000101FB100", nullptr, ImaginatorsWiiUReleases, "imaginators", "BL6" },
        { "battlegrounds", GameName("battlegrounds"), {}, "Skylanders Battlegrounds", nullptr, GamePlatform::Android,
            nullptr, &BattlegroundsRelease },
        { "lostislands", GameName("lostislands"), {}, "Skylanders Lost Islands", nullptr, GamePlatform::Android,
            nullptr, &LostIslandsRelease },
        { "cloudpatrol", GameName("cloudpatrol"), {}, "Skylanders Cloud Patrol", nullptr, GamePlatform::Android,
            nullptr, &CloudPatrolRelease },
        { "ssa_3ds", GameName("ssa_3ds"), {}, "Skylanders Spyro's Adventure (3DS)", nullptr, GamePlatform::N3DS,
            "CTR-P-ASPP", nullptr, {}, "ssa", "ASP", SpyrosAdventure3dsCode },
        { "giants_3ds", GameName("giants_3ds"), {}, "Skylanders Giants (3DS)", nullptr, GamePlatform::N3DS,
            "CTR-P-AG6P", nullptr, {}, "giants", "AG6", Giants3dsCode },
        { "swapforce_3ds", GameName("swapforce_3ds"), {}, "Skylanders Swap Force (3DS)", nullptr, GamePlatform::N3DS,
            "CTR-P-BSFP", nullptr, {}, "swapforce", "BSF", SwapForce3dsCode },
        { "trapteam_3ds", GameName("trapteam_3ds"), {}, "Skylanders Trap Team (3DS)", nullptr, GamePlatform::N3DS,
            "CTR-P-BS9P", nullptr, {}, "trapteam", "BS9", TrapTeam3dsCode },
        { "racing_3ds", GameName("racing_3ds"), {}, "Skylanders SuperChargers Racing (3DS)", nullptr,
            GamePlatform::N3DS, "CTR-P-BL5P", nullptr, {}, "racing", "BL5", Racing3dsCode },
    };
}

const std::span<const GameInfo> g_games = Games;
const char* const g_launcherName = "SSARecomp";

const GameInfo* FindGame(std::string_view id)
{
    for (const GameInfo& game : g_games)
    {
        if (id == game.id)
            return &game;
    }
    return nullptr;
}

const char* ConsoleName(GamePlatform platform)
{
    switch (platform)
    {
    case GamePlatform::Xbox360: return "Xbox 360";
    case GamePlatform::Wii: return "Wii";
    case GamePlatform::WiiU: return "Wii U";
    case GamePlatform::Android: return "Android";
    case GamePlatform::PS3: return "PS3";
    case GamePlatform::PS4: return "PS4";
    case GamePlatform::N3DS: return "3DS";
    }
    return "";
}

std::string VersionLabel(const GameInfo& game, const std::string& version)
{
    const std::string console = game.platform == GamePlatform::Xbox360 ? "360"
                                : game.platform == GamePlatform::WiiU  ? "WiiU"
                                                                       : ConsoleName(game.platform);
    return version.empty() ? version : console + "-" + version;
}

std::string GameTitle(const GameInfo& game)
{
    return std::string(GameName(FirstEdition(game), GameNameForm::Short)) + " (" + ConsoleName(game.platform) + ")";
}

std::span<const GamePlatform> PlannedConsoles(std::string_view id)
{
    using enum GamePlatform;
    static constexpr GamePlatform SpyrosAdventure[] = { Wii, PS3 }, Giants[] = { Wii, WiiU, PS3 },
                                  Middle[] = { Wii, PS3, PS4 }, PlayStation[] = { PS3, PS4 };
    if (id == "ssa")
        return SpyrosAdventure;
    if (id == "giants")
        return Giants;
    if (id == "swapforce" || id == "trapteam")
        return Middle;
    if (id == "superchargers" || id == "imaginators")
        return PlayStation;
    return {};
}

bool UpdateAddsLevels(const GameInfo& game) { return std::string_view(game.id) == "imaginators_wiiu"; }

bool HasUpdate(const GameInfo& game) { return game.wiiu.size() > 1; }

bool JapaneseOnly(const GameInfo& game) { return std::string_view(game.id) == "ssa_wiiu"; }

bool SharesAchievements(const GameInfo& game)
{
    return game.platform == GamePlatform::WiiU && std::string_view(game.id) != "ssa_wiiu";
}

const char* SourceText(const GameInfo& game, const char* disc, const char* file)
{
    return Tr(game.platform == GamePlatform::Android || game.platform == GamePlatform::WiiU ||
                      game.platform == GamePlatform::N3DS
                  ? file
                  : disc);
}

namespace
{
    bool Listed(std::string_view list, std::string_view id)
    {
        for (size_t at = 0; at <= list.size();)
        {
            const size_t comma = std::min(list.find(',', at), list.size());
            if (list.substr(at, comma - at) == id)
                return true;
            at = comma + 1;
        }
        return false;
    }
}

const GameInfo* FindEnabledGame(std::string_view id, const LauncherConfig& config)
{
    const GameInfo* game = FindGame(id);
#if defined(__ANDROID__)
    // The Android kit builds no Wii U and no 3DS game: they are listed as coming later.
    if (game != nullptr && (game->platform == GamePlatform::WiiU || game->platform == GamePlatform::N3DS))
        return nullptr;
#endif
    const auto launcher = config.find("launcher");
    if (game == nullptr || launcher == config.end() || !launcher->second.contains("hidden_games"))
        return game;
    const std::string& hidden = launcher->second.at("hidden_games");
    if (!Listed(hidden, FirstEdition(*game)))
        return game;
    for (const GameInfo& other : g_games)
        if (!Listed(hidden, FirstEdition(other)))
            return nullptr;
    return game; // every game hidden: none is
}

std::string_view FirstEdition(const GameInfo& game) { return game.editionOf != nullptr ? game.editionOf : game.id; }

std::string_view FirstEdition(std::string_view id)
{
    const GameInfo* game = FindGame(id);
    return game != nullptr ? FirstEdition(*game) : id;
}

const GameInfo* DefaultGame(const LauncherConfig& config)
{
    if (const GameInfo* ssa = FindEnabledGame("ssa", config))
        return ssa;
    for (const GameInfo& game : g_games)
        if (FindEnabledGame(game.id, config) != nullptr)
            return &ShownEdition(game, config);
    return FindGame("ssa");
}

std::string HiddenGamesWith(const LauncherConfig& config, std::string_view id, bool hidden)
{
    const GameInfo* asked = FindGame(id);
    std::string list;
    for (const GameInfo& game : g_games)
        if (game.editionOf == nullptr &&
            (asked != nullptr && FirstEdition(*asked) == game.id ? hidden
                                                                 : FindEnabledGame(game.id, config) == nullptr))
            list += (list.empty() ? "" : ",") + std::string(game.id);
    return list;
}

std::vector<const GameInfo*> Editions(const GameInfo& game, const LauncherConfig& config)
{
    std::vector<const GameInfo*> editions;
    for (const GameInfo& each : g_games)
        if (FirstEdition(each) == FirstEdition(game) && FindEnabledGame(each.id, config) != nullptr)
            editions.push_back(&each);
    return editions;
}

const GameInfo& ShownEdition(const GameInfo& game, const LauncherConfig& config)
{
    const std::vector<const GameInfo*> editions = Editions(game, config);
    if (editions.size() < 2)
        return editions.empty() ? game : *editions.front();
    auto value = [&](const char* section, const char* key) -> std::string_view {
        const auto keys = config.find(section);
        if (keys == config.end())
            return {};
        const auto found = keys->second.find(key);
        return found != keys->second.end() ? std::string_view(found->second) : std::string_view();
    };
    const std::string_view picked = value(editions.front()->id, "edition");
    for (const GameInfo* each : editions)
        if (picked == each->id)
            return *each;
    for (const GameInfo* each : editions)
        if (!value(each->id, "iso").empty())
            return *each;
    return *editions.front();
}
