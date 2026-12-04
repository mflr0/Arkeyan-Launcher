#include "assets/launcher_assets.h"
#include "launcher/kit_extract.h"
#include "shared/art/game_art.h"
#include <cstring>
#include <fstream>

namespace LauncherAssets
{
    namespace
    {
        art::Role ArtRole(Role role)
        {
            switch (role)
            {
            case Role::Logo: return art::Role::Logo;
            case Role::HeroBackground: return art::Role::Background;
            case Role::TitleIcon: return art::Role::TitleIcon;
            }
            return art::Role::Logo;
        }
    }

    void Provider::Init(const std::string& gameId)
    {
        game = gameId;
        enabled = !art::CacheFolder(gameId).empty();
    }

    void Provider::ExtractFromDisc(DiscFileSystem& disc, const TitleMetadata& meta)
    {
        if (enabled)
            art::Extract(game, art::ReadFrom(disc), meta.iconPng);
    }

    Asset Provider::Get(Role role) const { return enabled ? Cached(game, role) : Asset{}; }

    Asset Cached(const std::string& gameId, Role role)
    {
        std::string path = art::CachedPath(gameId, ArtRole(role));
        return { path, !path.empty() };
    }

    bool ExtractArt(const std::string& gameId, const std::string& image, const std::filesystem::path& builder,
        const std::string& kitVersion)
    {
        const std::filesystem::path folder = art::CacheFolder(gameId);
        if (folder.empty())
            return false;
        auto png = [](const std::filesystem::path& file) {
            std::ifstream in(file, std::ios::binary);
            char magic[8] = {};
            return in.read(magic, sizeof magic) && memcmp(magic, "\x89PNG\r\n\x1a\n", sizeof magic) == 0;
        };
        const bool logo = kitextract::Extract(
            folder / art::RoleFile(art::Role::Logo), "--logo", image, builder, "1:" + kitVersion, png);
        // The scenes (art::SceneNames) beside a list of their names, which stands for them all.
        const bool scenes = kitextract::Extract(folder / "scenes" / "list.txt", "--scenes", image, builder,
            "1:" + kitVersion, [](const std::filesystem::path& file) {
                std::error_code error;
                const uintmax_t size = std::filesystem::file_size(file, error);
                return !error && size > 0;
            });
        return logo && scenes;
    }
} // namespace LauncherAssets
