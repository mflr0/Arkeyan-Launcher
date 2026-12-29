#pragma once

// Each game's own pictures, read from the player's disc and cached as PNG files in the game's data folder: its logo,
// its background art, its title icon, its toy portraits, (Giants) its large toy artworks and (Swap Force) its swappers' halves. One flow for every game; what differs per game (which
// archive, which picture) is the table in game_art.cpp. Used by the in-game Toy Box and by Arkeyan Launcher (game page,
// sidebar, collection). Nothing is shipped or downloaded. docs/runtime/host/game_art.md.
#include "alchemy_archive.h"
#include "xenos_texture.h"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace art
{
    // The disc as this file reads it. The runtime's and Arkeyan Launcher's DiscFileSystem both fit: ReadFrom(disc).
    struct Disc
    {
        std::function<uint64_t(const std::string& path)> size; // 0: no such file
        std::function<bool(const std::string& path, uint64_t offset, size_t size, uint8_t* out)> read;
        std::function<std::vector<std::string>()> files; // optional: paths relative to the disc root
    };

    template <typename FileSystem>
    Disc ReadFrom(const FileSystem& disc)
    {
        return {
            [&disc](const std::string& path) -> uint64_t {
                auto entry = disc.Find(path);
                return entry != nullptr && !entry->directory ? entry->size : 0;
            },
            [&disc](const std::string& path, uint64_t offset, size_t size, uint8_t* out) {
                auto entry = disc.Find(path);
                return entry != nullptr && offset + size <= entry->size &&
                       disc.Read(*entry, offset, out, uint32_t(size)) == size;
            },
            [&disc]() {
                std::vector<std::string> names;
                if constexpr (requires { disc.Files(); })
                    for (const auto& [path, entry] : disc.Files())
                        names.push_back(path);
                return names;
            },
        };
    }

    enum class Role
    {
        Logo,       // the title's logo, with "Skylanders" on it, on a transparent background
        Background, // a full-screen painting of the game's menus
        TitleIcon,  // the dashboard icon of default.xex (its XDBF resource), given by the caller
        Count
    };

    // "logo.png", "background.png", "title_icon.png".
    const char* RoleFile(Role role);

    // <data>/<Game>/launcher-cache/ and <data>/<Game>/portraits/ (ARKEYAN_PORTRAITS overrides the second, for tests). Empty
    // when the data folder is unknown.
    std::filesystem::path CacheFolder(std::string_view game);
    std::filesystem::path PortraitFolder(std::string_view game);
    // <portraits>/artworks/: the game's large pictures of its toys and variants (Giants' versus screen art).
    std::filesystem::path ArtworkFolder(std::string_view game);
    // <portraits>/icons/: the cards' element and figure-type icons, <key>.png (the manifest's "icons";
    // collection::ElementIconPath, TypeIconPath).
    std::filesystem::path IconFolder(std::string_view game);
    // <portraits>/hats/: the hats' icons, named after their material as the catalogue's "hat_icons" names them
    // (collection::HatIconPath).
    std::filesystem::path HatFolder(std::string_view game);
    // <portraits>/upgrades/: the upgrades' pictures, <icon>.png in lower case (collection::Upgrade::icon,
    // collection::UpgradeIconPath).
    std::filesystem::path UpgradeIconFolder(std::string_view game);

    // The manifest's icons named by a pack hash instead of a picture name (`"hash"`, `"crop": [x, y, width, height]`:
    // Trap Team's pictures have no names): the entry's picture whose hash `hashOf` gives (texpack::ContentHash of its
    // top level as the renderer uploads it, 0 when it cannot say), cut to the crop. Only Arkeyan-Builder hashes
    // (hd_textures.h); Extract leaves these icons. The number written.
    using PictureHash = std::function<uint64_t(const alchemy::IgzFile& file, const alchemy::IgzFile::Picture& picture)>;
    int ExtractHashedIcons(std::string_view game, const Disc& disc, const PictureHash& hashOf);

    // The cached picture of `role` for `game`, empty if there is none yet.
    std::string CachedPath(std::string_view game, Role role);

    // True for a game whose pictures this file knows how to read (those with a manifest: "ssa", "giants", "swapforce").
    bool Known(std::string_view game);

    // [Imaginators] The manifest's "light_on_black": a logo drawn opaque on black (the title screen's picture) made
    // transparent, black as nothing and each colour at the alpha its brightest channel gives (light added on black, so
    // the glow stays a glow on any background) less the burst's faint haze, cut to what is visible.
    Image LightOnBlack(const Image& picture);

    // [Imaginators] The manifest's "title_cut": the title screen's logo, drawn on a burst of white light, cut out along its
    // letters and their 3D sides, the gaps between them closed, with an even white outline in place of the light. Cropped to
    // what is visible; empty when nothing is bright, or no letter is found.
    Image TitleCut(const Image& picture);
    // `picture` at another size (a manifest's "size"): a phone game keeps its pictures square and draws them wider.
    Image Resized(const Image& picture, uint32_t width, uint32_t height);

    // [Battlegrounds] The manifest's "without_glow": a logo without the soft glow painted around it, only its opaque texels,
    // cropped to them. Meant for a picture shown much smaller than it is, which smooths its edge; empty when none is opaque.
    Image WithoutGlow(const Image& picture);

    // [3DS] The manifest's "without_backdrop": a logo on a flat backdrop (the title model's texture: white in Giants, black
    // in Spyro's Adventure) with the backdrop, the texels near the corner's colour joined to the edges, made transparent
    // and the logo's rim faded, cut to what is left.
    Image WithoutBackdrop(const Image& picture);

    // [Imaginators] The manifest's "feather": a picture of the logo on the game's own sky (the dashboard's tile, the sky of
    // its backdrop) fading out from an ellipse to its edges, so that it melts into the backdrop behind it.
    Image Feather(const Image& picture);

    // The game's logo alone, read from the disc as the manifest says and not cached (Arkeyan-Builder makes the game's icon from it).
    // False when `game` has no manifest or the disc has no readable logo.
    bool ReadLogo(std::string_view game, const Disc& disc, Image& logo);

    // The game's scenes: whole-window pictures of its worlds with no character and no text, listed by its manifest,
    // read from the disc once (ExtractScenes, apart from Extract: Giants' take a few seconds) and cached as
    // <cache>/scenes/<name>.png. The launcher shows one of them, picked at random at each start. A scene is named after
    // its picture ("levelload_300").
    std::vector<std::string> SceneNames(std::string_view game); // the manifest's, whether or not cached
    std::string CachedScene(std::string_view game, std::string_view name); // its file, empty if not cached
    // True when this version of the reader has read the game's scenes (or the game has none): nothing left to read.
    bool ScenesRead(std::string_view game);
    // Reads the scenes the cache does not have, one by one; stops early (and reads again next time) once `stop` is raised.
    // The number of scene files afterwards.
    int ExtractScenes(std::string_view game, const Disc& disc, const std::atomic<bool>* stop = nullptr);
    // The scenes as <name>.png in `folder`, not cached (Arkeyan-Builder writes them for a Wii game's launcher pages): the
    // names written.
    std::vector<std::string> WriteScenes(std::string_view game, const Disc& disc, const std::filesystem::path& folder);
    // One of `names` at random (`random` picks), never `last` unless it is the only one; empty if `names` is.
    std::string PickScene(const std::vector<std::string>& names, std::string_view last, uint32_t random);

    enum Parts
    {
        Pictures = 1, // logo, background, title icon
        Portraits = 2, // the toy portraits (the in-game Toy Box asks for these only)
        Artworks = 4, // the large toy pictures of the games that have them (Giants: about 8 s and 60 MB the first time)
        Upgrades = 8, // the toys' upgrade names, descriptions and prices (<data>/<Game>/upgrades.json; game_text.h)
        PartNames = 16, // Imaginators' creation parts' names (<data>/<Game>/parts.json; game_text.h)
        LevelNames = 32, // localized level names (<data>/<Game>/levels.json; game_text.h)
        Icons = 64, // the element and figure-type icons of the cards
        Hats = 128, // the hats' icons of the games that have them (HatFolder)
        UpgradeIcons = 256, // the upgrades' pictures named in upgrades.json (UpgradeIconFolder), after Upgrades
        All = 511,
    };

    struct Extraction
    {
        bool logo = false, background = false, titleIcon = false; // present in the cache afterwards
        int portraits = 0; // portrait files in the folder afterwards
        int artworks = 0; // artwork files in its folder afterwards
        bool upgrades = false; // upgrades.json present afterwards
        bool partNames = false; // parts.json present afterwards
        bool levelNames = false; // current levels.json present afterwards (possibly an empty mapping)
        int icons = 0; // the manifest's icons present afterwards
        int hats = 0; // hat icon files in HatFolder afterwards
        int upgradeIcons = 0; // picture files in UpgradeIconFolder afterwards
    };

    // Reads `game`'s pictures from the player's disc into its caches; what is already cached (by this version of the
    // reader) is kept. `titleIconPng`: the XDBF icon of default.xex, written as title_icon.png when given.
    Extraction Extract(
        std::string_view game, const Disc& disc, const std::vector<uint8_t>& titleIconPng = {}, int parts = All);
}
