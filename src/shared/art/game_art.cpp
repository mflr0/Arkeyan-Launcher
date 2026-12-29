// See game_art.h. Where each game keeps its pictures is data: its manifest, games/<id>/art.json, built in
// (g_embeddedArtManifests); this file reads any manifest with the engine's reader. Described in
// docs/runtime/host/game_art.md, with the Giants logo composition.
#include "game_art.h"
#include "alchemy_archive.h"
#include "game_text.h"
#include "lux_images.h"
#include "stfs.h"
#include "pkz.h"
#include "unity_assets.h"
#include "../dir_list.h"
#include "../collection/catalogue.h"
#include "../collection/datadir.h"
#include "../collection/json.h"
#include "../collection/upgrades.h"
#include <SDL3/SDL.h>
#include <stb_image.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include "../env.h"

extern const unsigned char g_embeddedArtManifests[];
extern const size_t g_embeddedArtManifestsSize;

namespace art
{
    namespace
    {
        // Bump when a picture is read or composed differently: the cached pictures (not the portraits) are made again.
        constexpr int CacheVersion =
            9; // 9: Imaginators' logo cut along its letters, with a white outline; 8: Imaginators' logo kept in its cloud of light; 7: Imaginators' logo cut from the title screen's picture (title_cut); 6: Imaginators' logo made transparent; 5: the scenes (<cache>/scenes/); 4: Swap Force's logo from its
        // lossless 32-bit picture

        std::string Lower(std::string text)
        {
            std::transform(
                text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return text;
        }

        std::string Text(const std::filesystem::path& path) { return datadir::Text(path); }

        bool Exists(const std::filesystem::path& path)
        {
            std::error_code error;
            return std::filesystem::is_regular_file(path, error);
        }

        // Written next to the target first, so that an interrupted run leaves no truncated PNG behind.
        bool SavePng(const Image& image, const std::filesystem::path& path)
        {
            SDL_Surface* surface = SDL_CreateSurfaceFrom(int(image.width), int(image.height), SDL_PIXELFORMAT_RGBA32,
                const_cast<uint32_t*>(image.rgba.data()), int(image.width * 4));
            if (surface == nullptr)
                return false;
            std::string target = Text(path), temporary = target + ".part";
            bool saved = SDL_SavePNG(surface, temporary.c_str()) && SDL_RenamePath(temporary.c_str(), target.c_str());
            SDL_DestroySurface(surface);
            if (!saved)
                fprintf(stderr, "[art] cannot write %s\n", target.c_str());
            return saved;
        }

        int ReadVersion(const std::filesystem::path& manifest)
        {
            std::ifstream in(manifest);
            std::string line;
            while (std::getline(in, line))
                if (line.starts_with("version="))
                    return atoi(line.c_str() + 8);
            return 0;
        }

        // The JSON file at `path`; null when it is missing or does not parse.
        collection::Json ReadJson(const std::filesystem::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            std::string text(std::istreambuf_iterator<char>(in), {}), error;
            collection::Json json;
            return collection::Json::Parse(text, json, error) ? json : collection::Json();
        }

        bool SaveBytes(const std::vector<uint8_t>& bytes, const std::filesystem::path& path)
        {
            std::string target = Text(path), temporary = target + ".part";
            {
                std::ofstream out(std::filesystem::path(temporary), std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
                if (!out.good())
                    return false;
            }
            return SDL_RenamePath(temporary.c_str(), target.c_str());
        }

        std::vector<uint8_t> ReadAll(const Disc& disc, const std::string& path)
        {
            uint64_t size = disc.size(path);
            if (size == 0 || size > (512ull << 20)) // before allocating: the size comes from the disc's directory
                return {};
            std::vector<uint8_t> bytes(static_cast<size_t>(size));
            if (!disc.read(path, 0, bytes.size(), bytes.data()))
                return {};
            return bytes;
        }

        std::optional<alchemy::IgaArchive> OpenArchive(const Disc& disc, const std::string& path)
        {
            uint64_t size = disc.size(path);
            if (size == 0)
                return std::nullopt;
            return alchemy::IgaArchive::Open([&disc, path](uint64_t offset, size_t count,
                                                 uint8_t* out) { return disc.read(path, offset, count, out); },
                size);
        }

        // The IGZ file of archive entry `part` (a name fragment), parsed.
        std::optional<alchemy::IgzFile> OpenScene(const alchemy::IgaArchive& archive, const std::string& part)
        {
            std::optional<size_t> index = archive.Find(part);
            if (!index)
                return std::nullopt;
            return alchemy::IgzFile::Parse(archive.Read(*index));
        }

        // [x, y, width, height] of `image` (a manifest's "crop"); empty when outside it.
        Image Cropped(const Image& image, const int (&crop)[4])
        {
            const int x = crop[0], y = crop[1], w = crop[2], h = crop[3];
            if (x < 0 || y < 0 || w <= 0 || h <= 0 || uint32_t(x + w) > image.width || uint32_t(y + h) > image.height)
                return {};
            Image out{ uint32_t(w), uint32_t(h), {} };
            out.rgba.reserve(size_t(w) * h);
            for (int row = y; row < y + h; row++)
                out.rgba.insert(out.rgba.end(), image.rgba.begin() + ptrdiff_t(size_t(row) * image.width + x),
                    image.rgba.begin() + ptrdiff_t(size_t(row) * image.width + x + w));
            return out;
        }

        // `image` cut to its texels that are not wholly transparent; empty when none is.
        Image Visible(const Image& image)
        {
            uint32_t left = image.width, right = 0, top = image.height, bottom = 0;
            for (uint32_t y = 0; y < image.height; y++)
                for (uint32_t x = 0; x < image.width; x++)
                    if (image.rgba[size_t(y) * image.width + x] >> 24 != 0)
                        left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y),
                        bottom = std::max(bottom, y + 1);
            if (left >= right)
                return {};
            const int crop[4] = { int(left), int(top), int(right - left), int(bottom - top) };
            return Cropped(image, crop);
        }

        // The rows and columns of `image` whose alpha is above `threshold`, in bands of consecutive rows.
        struct Band
        {
            uint32_t top, bottom, left, right; // [top, bottom) x [left, right)
        };

        std::vector<Band> OpaqueBands(const Image& image, uint8_t threshold = 16)
        {
            std::vector<Band> bands;
            bool inside = false;
            for (uint32_t y = 0; y <= image.height; y++)
            {
                uint32_t left = image.width, right = 0;
                if (y < image.height)
                    for (uint32_t x = 0; x < image.width; x++)
                        if ((image.rgba[size_t(y) * image.width + x] >> 24) > threshold)
                            left = std::min(left, x), right = std::max(right, x + 1);
                bool row = left < right;
                if (row && !inside)
                    bands.push_back({ y, y, left, right });
                if (row)
                {
                    bands.back().bottom = y + 1;
                    bands.back().left = std::min(bands.back().left, left);
                    bands.back().right = std::max(bands.back().right, right);
                }
                inside = row;
            }
            return bands;
        }

        // Draws `band` of `from` at (x, y) of `to`; `under`: behind what is there (straight alpha, "over" blending).
        void Blit(const Image& from, const Band& band, Image& to, int x, int y, bool under)
        {
            for (uint32_t sy = band.top; sy < band.bottom; sy++)
                for (uint32_t sx = band.left; sx < band.right; sx++)
                {
                    int dx = x + int(sx - band.left), dy = y + int(sy - band.top);
                    if (dx < 0 || dy < 0 || dx >= int(to.width) || dy >= int(to.height))
                        continue;
                    uint32_t source = from.rgba[size_t(sy) * from.width + sx],
                             &target = to.rgba[size_t(dy) * to.width + dx];
                    uint32_t top = under ? target : source, bottom = under ? source : target;
                    float ta = float(top >> 24) / 255, ba = float(bottom >> 24) / 255, alpha = ta + ba * (1 - ta);
                    if (alpha <= 0)
                        continue;
                    uint32_t out = uint32_t(std::lround(alpha * 255)) << 24;
                    for (int shift = 0; shift < 24; shift += 8)
                    {
                        float c =
                            (float((top >> shift) & 0xFF) * ta + float((bottom >> shift) & 0xFF) * ba * (1 - ta)) /
                            alpha;
                        out |= uint32_t(std::clamp(c + 0.5f, 0.0f, 255.0f)) << shift;
                    }
                    target = out;
                }
        }

        // The runs of columns of `band` that hold opaque texels, apart by more than `gap` columns.
        std::vector<Band> ColumnRuns(const Image& image, const Band& band, uint32_t gap)
        {
            std::vector<Band> runs;
            uint32_t last = 0;
            for (uint32_t x = band.left; x < band.right; x++)
            {
                uint32_t top = band.bottom, bottom = band.top;
                for (uint32_t y = band.top; y < band.bottom; y++)
                    if ((image.rgba[size_t(y) * image.width + x] >> 24) > 16)
                        top = std::min(top, y), bottom = y + 1;
                if (top >= bottom)
                    continue;
                if (runs.empty() || x - last > gap)
                    runs.push_back({ top, bottom, x, x });
                runs.back().right = x + 1, last = x;
                runs.back().top = std::min(runs.back().top, top),
                runs.back().bottom = std::max(runs.back().bottom, bottom);
            }
            return runs;
        }

        // The dark blue plate that backs the logo (the title's mesh draws it from title_giants_3d.png): the silhouette of
        // `pieces` grown by `radius`, each row filled from its first to its last texel, with soft edges and a darker rim.
        // `base` is the plate's blue, sampled from the game's own texture.
        Image BackingPlate(const Image& pieces, uint32_t radius, uint32_t base)
        {
            const int w = int(pieces.width), h = int(pieces.height), r = int(radius);
            std::vector<int> count(size_t(h) * (w + 1), 0); // per row: opaque texels before column x
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    count[size_t(y) * (w + 1) + x + 1] =
                        count[size_t(y) * (w + 1) + x] + ((pieces.rgba[size_t(y) * w + x] >> 24) > 16 ? 1 : 0);
            std::vector<float> mask(size_t(w) * h, 0.0f);
            for (int y = 0; y < h; y++)
            {
                int first = w, last = -1;
                for (int x = 0; x < w; x++)
                {
                    bool grown = false;
                    for (int dy = -r; dy <= r && !grown; dy++)
                    {
                        int row = y + dy, half = int(std::sqrt(float(r * r - dy * dy)));
                        if (row < 0 || row >= h)
                            continue;
                        int from = std::max(0, x - half), to = std::min(w, x + half + 1);
                        grown = count[size_t(row) * (w + 1) + to] > count[size_t(row) * (w + 1) + from];
                    }
                    if (grown)
                        first = std::min(first, x), last = x;
                }
                for (int x = first; x <= last; x++)
                    mask[size_t(y) * w + x] = 1.0f;
            }
            // Three box blurs of 3 texels: soft edges.
            std::vector<float> tmp(mask.size());
            for (int pass = 0; pass < 6; pass++)
            {
                const bool horizontal = pass % 2 == 0;
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++)
                    {
                        float sum = 0;
                        for (int d = -3; d <= 3; d++)
                        {
                            int xx = horizontal ? std::clamp(x + d, 0, w - 1) : x,
                                yy = horizontal ? y : std::clamp(y + d, 0, h - 1);
                            sum += mask[size_t(yy) * w + xx];
                        }
                        tmp[size_t(y) * w + x] = sum / 7;
                    }
                mask.swap(tmp);
            }
            Image plate;
            plate.width = pieces.width, plate.height = pieces.height;
            plate.rgba.assign(mask.size(), 0);
            for (size_t i = 0; i < mask.size(); i++)
            {
                float coverage = std::clamp((mask[i] - 0.25f) * 2.0f, 0.0f, 1.0f); // the edge, antialiased
                float body = std::clamp((mask[i] - 0.55f) / 0.35f, 0.0f, 1.0f); // 0 on the rim, 1 inside
                uint32_t out = uint32_t(std::lround(coverage * 255)) << 24;
                for (int shift = 0; shift < 24; shift += 8)
                    out |= uint32_t(std::lround(float((base >> shift) & 0xFF) * (0.35f + 0.65f * body))) << shift;
                plate.rgba[i] = out;
            }
            return plate;
        }

        // The plate's blue in the game's own flat title picture (title_giants_3d.png): the mean of its blue, dark texels.
        uint32_t PlateBlue(const Image& flat)
        {
            uint64_t r = 0, g = 0, b = 0, n = 0;
            for (uint32_t y = 0; y < flat.height / 2; y++)
                for (uint32_t x = 0; x < flat.width; x++)
                {
                    uint32_t p = flat.rgba[size_t(y) * flat.width + x];
                    uint32_t pr = p & 0xFF, pg = (p >> 8) & 0xFF, pb = (p >> 16) & 0xFF;
                    if (pb > 60 && pb > pr * 2 + 40 && pb > pg && pr + pg + pb < 240)
                        r += pr, g += pg, b += pb, n++;
                }
            if (n == 0)
                return 0xFF642E00; // R 0, G 46, B 100: the same blue, if the texture is not there
            return 0xFF000000 | uint32_t(b / n) << 16 | uint32_t(g / n) << 8 | uint32_t(r / n);
        }

        // [Giants] The manifest's "sprite_sheet_logo": the title's logo is a sprite sheet (spritelogo.png, 1024x1024):
        // "SKYLANDERS" (the arch), "GIANTS", the row of 8 element medallions and the TM mark, apart. The title draws
        // "GIANTS" under the arch's middle, behind it (as in the title's own flat picture, title_giants_3d.png), the
        // medallions under it, the TM at their height on the right, and the dark blue plate behind all but the TM.
        // `flat` is the manifest's "plate" picture (title_giants_3d.png: the plate's blue).
        bool ComposeSpriteSheetLogo(const Image& sheet, const Image* flat, Image& logo)
        {
            std::vector<Band> bands = OpaqueBands(sheet);
            // Top to bottom (once the right way up): the arch, the word, the medallions with the TM.
            if (bands.size() < 3)
                return false;
            const Band& arch = bands[0];
            const Band& word = bands[1];
            std::vector<Band> row = ColumnRuns(sheet, bands[2], 24);
            if (row.size() < 2)
                return false;
            const Band& tm = row.back();
            Band medals = row.front();
            for (size_t i = 1; i + 1 < row.size(); i++)
                medals.left = std::min(medals.left, row[i].left), medals.right = std::max(medals.right, row[i].right),
                medals.top = std::min(medals.top, row[i].top), medals.bottom = std::max(medals.bottom, row[i].bottom);
            const uint32_t archH = arch.bottom - arch.top, archW = arch.right - arch.left,
                           wordH = word.bottom - word.top;
            const uint32_t medalsH = medals.bottom - medals.top,
                           margin = 10; // the plate reaches 10 texels past the pieces
            // "GIANTS" starts 0.48 of the arch's height down, the medallions 0.08 of the word's height under it (both
            // measured on the press logo, scaled to the sheet; title_giants_3d.png says 0.507, drawn in perspective).
            const int wordTop = int(std::lround(float(archH) * 0.48f)),
                      medalsTop = wordTop + int(wordH) + int(std::lround(float(wordH) * 0.08f));
            const int origin = int(arch.left); // sheet column of the logo's left edge (without the margin)
            Image pieces;
            pieces.width = std::max(archW, tm.right - arch.left) + 2 * margin;
            pieces.height = uint32_t(medalsTop) + medalsH + 2 * margin;
            pieces.rgba.assign(size_t(pieces.width) * pieces.height, 0);
            const int m = int(margin);
            Blit(sheet, arch, pieces, m, m, false);
            Blit(sheet, word, pieces, m + int(word.left) - origin, m + wordTop,
                true); // as aligned on the sheet: centred
            Blit(sheet, medals, pieces, m + int(medals.left) - origin, m + medalsTop, false);
            Image plate = BackingPlate(pieces, margin, flat != nullptr ? PlateBlue(*flat) : PlateBlue(Image()));
            Blit(sheet, tm, pieces, m + int(tm.left) - origin, m + medalsTop + int(tm.top) - int(medals.top),
                false); // not on the plate
            logo = plate;
            Band all{ 0, pieces.height, 0, pieces.width };
            Blit(pieces, all, logo, 0, 0, false);
            return true;
        }

        // --- The manifests: where each game keeps its pictures -------------------------------------------------------

        struct Art
        {
            Image logo, background;
        };

        // One picture's place on the disc.
        struct Source
        {
            std::string stream; // [Lux] the strm file of UI images...
            std::string archive, entry; // [Alchemy] ...or the IGA archive and its IGZ entry (a fragment of its name)
            std::string
                picture; // the picture: its name [Lux], the end of its source path [Alchemy]; empty: the entry's first
            std::string compose, plate; // a composition step ("sprite_sheet_logo") and the second picture it uses
            uint32_t width = 0, height = 0; // "size": what it is drawn at, when its texture has other proportions
            std::string package, file; // ...or a JPEG or PNG file of an STFS package on the disc (stfs.h: `nxeart`)
            std::string pkz; // ...or [Wii] a texture of a .pkz package, `picture` its name (pkz.h)
            std::string unity; // ...or [Unity] a texture of this serialized file, `picture` its name (unity_assets.h)
            uint64_t hash = 0; // [icons] ...or the entry's picture of this pack hash (ExtractHashedIcons)...
            int crop[4] = {}; // ...cut to x, y, width, height
            std::string tint; // [icons] "white", "glyph", "element", "black": Tint
            std::string underArchive,
                underEntry; // [icons] a plate drawn under the picture (Swap Force's hexagon): Under
        };

        // [Alchemy] A folder of material instances in an archive, each naming its texture, an entry of the same archive
        // (Swap Force: "materialinstances\toycollection\collection_zook_normal.igz" names
        // "textures:/JuiceStandard_Collections_Zook_10.igz"). The picture is named after the material.
        struct Materials
        {
            std::string archive, folder, ending; // the entries whose name starts with `folder` (and ends with `ending`)
        };

        // Whole-window scenes with no character and no text, one picture each: the stream's `names`, or the entries of an
        // archive (name fragments). The first of the manifest is the one shown while the others are not read yet.
        struct SceneGroup
        {
            std::string stream, archive;
            std::vector<std::string> names;
            std::string package; // ...or the files of an STFS package (stfs.h: the dashboard's backdrop)
            std::string pkz; // ...or [Wii] the textures of a .pkz package (pkz.h)
            std::string entry; // [Alchemy] with `archive`: the names are pictures of this entry (source path endings)
            int crop[4] = {}; // each cut to x, y, width, height
        };

        struct Manifest
        {
            std::string game;
            Source logo, background;
            std::string titleIcon; // [3DS] the SMDH file whose large icon is the title icon ("exefs/icon": ctr_disc.h)
            std::vector<SceneGroup> scenes;
            // Portraits. [Lux]: the stream, the picture names per toy the catalogue names ("toy_{name}_hud": {name} is
            // the catalogue's internal name, lower case) and, with `images`, the catalogue's other images. [Alchemy]:
            // every square picture of the archive's entry under `folder`, named as on the disc.
            Source portraits;
            std::vector<Materials> portraitMaterials; // [Alchemy] instead of the archive's entry: materials, by folder
            std::vector<Materials>
                portraitStreams; // [Alchemy] instead: streamed pictures (one IGZ per entry), by folder
            // [3DS] "by_type": each toy's portrait written as <type>.png (TypedPortraits); `portraitArchives`, the prefix
            // of the toys' own archives, `halfArchives` the other one some swapper halves have theirs in;
            // `portraitEnding`, what follows a toy's name in a picture's name.
            bool typedPortraits = false;
            std::string portraitArchives, halfArchives, portraitEnding;
            std::vector<std::string> pictures;
            bool images = false;
            std::string folder;
            // Artworks [Alchemy]: the archive whose entries under `artworksFolder` are one large picture each (Giants'
            // versus screen), named after the entry's picture ("ui_pvp_sprites/eruptorseries2.png/0x....igz").
            Source artworks;
            std::string artworksFolder;
            std::vector<Materials> artworkMaterials;
            // The toys' upgrades (game_text.cpp): the manifest's "upgrades" part as it is.
            collection::Json upgrades;
            // Imaginators' creation parts' names (game_text.cpp): the manifest's "parts" part as it is.
            collection::Json parts;
            collection::Json levels;
            collection::Json awards;
            // The cards' corner icons, by key ("element_fire", "type_giant", "swap_climber"): one picture each.
            std::map<std::string, Source> icons;
            // [Alchemy] The hats' icons: materials, as the portraits' (Swap Force's collectibleicons.pak).
            std::vector<Materials> hatMaterials;
        };

        std::vector<Materials> ReadMaterials(const collection::Json& json)
        {
            std::vector<Materials> out;
            for (const collection::Json& item : json.Items())
                out.push_back({ item["archive"].AsString(), item["folder"].AsString(), item["ending"].AsString() });
            return out;
        }

        Source ReadSource(const collection::Json& json)
        {
            Source source;
            source.stream = json["stream"].AsString();
            source.archive = json["archive"].AsString();
            source.entry = json["entry"].AsString();
            source.picture = json["picture"].AsString();
            source.compose = json["compose"].AsString();
            source.plate = json["plate"].AsString();
            if (const auto& size = json["size"].Items(); size.size() == 2)
            {
                source.width = uint32_t(std::clamp<int64_t>(size[0].AsInt(), 1, 4096));
                source.height = uint32_t(std::clamp<int64_t>(size[1].AsInt(), 1, 4096));
            }
            source.package = json["package"].AsString();
            source.file = json["file"].AsString();
            source.pkz = json["pkz"].AsString();
            for (size_t i = 0; i < 4 && i < json["crop"].Items().size(); i++)
                source.crop[i] = int(json["crop"].Items()[i].AsInt());
            source.unity = json["unity"].AsString();
            return source;
        }

        const std::vector<Manifest>& Manifests()
        {
            static const std::vector<Manifest> manifests = [] {
                std::vector<Manifest> out;
                collection::Json all;
                std::string error;
                if (!collection::Json::Parse(
                        std::string(reinterpret_cast<const char*>(g_embeddedArtManifests), g_embeddedArtManifestsSize),
                        all, error))
                {
                    fprintf(stderr, "[art] the built-in manifests do not load: %s\n", error.c_str());
                    return out;
                }
                for (const collection::Json& json : all.Items())
                {
                    Manifest m;
                    m.game = json["game"].AsString();
                    m.logo = ReadSource(json["logo"]);
                    m.background = ReadSource(json["background"]);
                    m.titleIcon = json["title_icon"].AsString();
                    for (const collection::Json& group : json["scenes"].Items())
                    {
                        SceneGroup scenes{ group["stream"].AsString(), group["archive"].AsString(), {},
                            group["package"].AsString(), group["pkz"].AsString(), group["entry"].AsString(), {} };
                        for (const collection::Json& name : group["names"].Items())
                            scenes.names.push_back(name.AsString());
                        for (size_t i = 0; i < 4 && i < group["crop"].Items().size(); i++)
                            scenes.crop[i] = int(group["crop"].Items()[i].AsInt());
                        m.scenes.push_back(std::move(scenes));
                    }
                    m.portraits = ReadSource(json["portraits"]);
                    for (const collection::Json& name : json["portraits"]["pictures"].Items())
                        m.pictures.push_back(name.AsString());
                    m.images = json["portraits"]["images"].AsBool();
                    m.folder = json["portraits"]["folder"].AsString();
                    m.portraitMaterials = ReadMaterials(json["portraits"]["materials"]);
                    m.portraitStreams = ReadMaterials(json["portraits"]["streams"]);
                    m.typedPortraits = json["portraits"]["by_type"].AsBool();
                    m.portraitArchives = json["portraits"]["archives"].AsString();
                    m.halfArchives = json["portraits"]["half_archives"].AsString();
                    m.portraitEnding = json["portraits"]["ending"].AsString();
                    m.artworks = ReadSource(json["artworks"]);
                    m.artworksFolder = json["artworks"]["folder"].AsString();
                    m.artworkMaterials = ReadMaterials(json["artworks"]["materials"]);
                    m.hatMaterials = ReadMaterials(json["hats"]["materials"]);
                    m.upgrades = json["upgrades"];
                    m.parts = json["parts"];
                    m.levels = json["levels"];
                    m.awards = json["awards"];
                    for (const auto& [key, icon] : json["icons"].Members())
                    {
                        Source source = ReadSource(icon);
                        source.hash = strtoull(icon["hash"].AsString().c_str(), nullptr, 16);
                        source.tint = icon["tint"].AsString();
                        source.underArchive = icon["under"]["archive"].AsString();
                        source.underEntry = icon["under"]["entry"].AsString();
                        m.icons[key] = source;
                    }
                    if (!m.game.empty())
                        out.push_back(std::move(m));
                }
                return out;
            }();
            return manifests;
        }

        const Manifest* FindManifest(std::string_view game)
        {
            for (const Manifest& manifest : Manifests())
                if (game == manifest.game)
                    return &manifest;
            return nullptr;
        }

        // [Lux] The pictures `names` of a strm stream, decoded in one pass.
        std::map<std::string, Image> LuxPictures(
            const Disc& disc, const std::string& stream, std::set<std::string> names)
        {
            std::map<std::string, Image> out;
            std::vector<uint8_t> bytes;
            if (names.empty() || !lux::UnpackStream(ReadAll(disc, stream), bytes))
                return out;
            lux::DecodeImages(
                bytes, [&](const std::string& name) { return names.erase(name) > 0; },
                [&](const std::string& name, const Image& image) { out[name] = image; });
            return out;
        }

        // [Alchemy] A picture of an archive's entry: the one whose source path ends with `picture`, or the first one.
        bool AlchemyPicture(const Disc& disc, const Source& source, const std::string& picture, Image& out)
        {
            auto archive = OpenArchive(disc, source.archive);
            std::optional<alchemy::IgzFile> scene = archive ? OpenScene(*archive, source.entry) : std::nullopt;
            if (!scene)
                return false;
            for (const alchemy::IgzFile::Picture& candidate : scene->Pictures())
                if ((picture.empty() || Lower(candidate.name).ends_with(Lower(picture))) &&
                    alchemy::DecodePicture(*scene, candidate, out))
                    return true;
            return false;
        }

        // A scene's name: its file's name without the folder and the extension ("ui_sky4/x/levelload_300.png" ->
        // "levelload_300", "textures\\juicestandard_bg_verdant_10.igz" -> "juicestandard_bg_verdant_10").
        std::string SceneName(const std::string& entry)
        {
            size_t from = entry.find_last_of("/\\");
            std::string name = from == std::string::npos ? entry : entry.substr(from + 1);
            if (size_t dot = name.find('.'); dot != std::string::npos)
                name.resize(dot);
            return name;
        }

        // A picture file (JPEG, PNG) of an STFS package on the disc: the dashboard's backdrop of the game (stfs.h).
        bool PackagePicture(const Disc& disc, const std::string& package, const std::string& file, Image& out)
        {
            const std::vector<uint8_t> bytes = StfsFile(disc, package, file);
            int width = 0, height = 0, channels = 0;
            stbi_uc* pixels =
                bytes.empty() || bytes.size() > size_t(INT32_MAX)
                    ? nullptr
                    : stbi_load_from_memory(bytes.data(), int(bytes.size()), &width, &height, &channels, 4);
            if (pixels == nullptr)
                return false;
            out.width = uint32_t(width);
            out.height = uint32_t(height);
            out.rgba.resize(size_t(width) * size_t(height));
            memcpy(out.rgba.data(), pixels, out.rgba.size() * 4); // R, G, B, A in memory: R in the low byte
            stbi_image_free(pixels);
            return true;
        }

        // Reads the scenes of `m` into `folder`, one by one (a disc that lacks one skips it); false when `stop` was raised
        // before the end.
        bool ReadScenes(
            const Manifest& m, const Disc& disc, const std::filesystem::path& folder, const std::atomic<bool>* stop)
        {
            std::error_code error;
            for (const SceneGroup& group : m.scenes)
            {
                std::optional<alchemy::IgaArchive> archive;
                if (!group.archive.empty() && group.entry.empty())
                    archive = OpenArchive(disc, group.archive);
                std::map<std::string, Image> streamed;
                if (!group.stream.empty())
                    streamed = LuxPictures(disc, group.stream, { group.names.begin(), group.names.end() });
                const std::vector<uint8_t> package =
                    group.pkz.empty() ? std::vector<uint8_t>() : ReadAll(disc, group.pkz);
                for (const std::string& entry : group.names)
                {
                    if (stop != nullptr && *stop)
                        return false;
                    Image picture;
                    if (!group.pkz.empty())
                        PkzPicture(package, entry, picture);
                    else if (!group.package.empty())
                        PackagePicture(disc, group.package, entry, picture);
                    else if (auto found = streamed.find(entry); found != streamed.end())
                        picture = found->second;
                    else if (!group.entry.empty())
                    {
                        Source source;
                        source.archive = group.archive, source.entry = group.entry;
                        AlchemyPicture(disc, source, entry, picture);
                    }
                    else if (archive)
                        if (std::optional<alchemy::IgzFile> scene = OpenScene(*archive, entry))
                        {
                            const alchemy::IgzFile& file = *scene;
                            for (const alchemy::IgzFile::Picture& candidate : file.Pictures())
                                if (alchemy::DecodePicture(file, candidate, picture))
                                    break;
                        }
                    if (group.crop[2] > 0 && !picture.rgba.empty())
                        picture = Cropped(picture, group.crop);
                    std::filesystem::path file = folder / (SceneName(entry) + ".png");
                    if (picture.rgba.empty() || !SavePng(picture, file))
                        std::filesystem::remove(file, error);
                }
            }
            return true;
        }

        // The logo and the background, as the manifest says.
        void ReadPictures(const Manifest& m, const Disc& disc, Image& logo, Image& background)
        {
            // [Lux] Pictures of one stream are decoded together.
            std::map<std::string, std::set<std::string>> streams;
            for (const Source* source : { &m.logo, &m.background })
                if (!source->stream.empty())
                    streams[source->stream].insert(source->picture);
            std::map<std::string, std::map<std::string, Image>> decoded;
            for (const auto& [stream, names] : streams)
                decoded[stream] = LuxPictures(disc, stream, names);
            auto read = [&](const Source& source, Image& out) {
                if (!source.stream.empty())
                {
                    auto& found = decoded[source.stream];
                    if (auto it = found.find(source.picture); it != found.end())
                        out = it->second;
                    return;
                }
                Image picture;
                if (!source.unity.empty())
                {
                    if (!unity::Picture(disc, source.unity, source.picture, picture))
                        return;
                }
                else if (!source.pkz.empty())
                {
                    if (!PkzPicture(ReadAll(disc, source.pkz), source.picture, picture))
                        return;
                }
                else if (!source.package.empty())
                {
                    if (!PackagePicture(disc, source.package, source.file, picture))
                        return;
                }
                else if (source.archive.empty() || !AlchemyPicture(disc, source, source.picture, picture))
                    return;
                if (source.crop[2] > 0)
                    picture = Cropped(picture, source.crop);
                if (source.width != 0)
                    picture = Resized(picture, source.width, source.height);
                if (source.compose == "sprite_sheet_logo")
                {
                    Image flat;
                    bool haveFlat = !source.plate.empty() && AlchemyPicture(disc, source, source.plate, flat);
                    ComposeSpriteSheetLogo(picture, haveFlat ? &flat : nullptr, out);
                }
                else if (source.compose == "light_on_black")
                    out = LightOnBlack(picture);
                else if (source.compose == "feather")
                    out = Feather(picture);
                else if (source.compose == "title_cut")
                    out = TitleCut(picture);
                else if (source.compose == "without_glow")
                    out = WithoutGlow(picture);
                else if (source.compose ==
                         "opaque") // its transparency is a mask of the game's screen, not the picture's
                {
                    for (uint32_t& texel : picture.rgba)
                        texel |= 0xFF000000u;
                    out = std::move(picture);
                }
                else if (source.compose == "without_backdrop")
                    out = WithoutBackdrop(picture);
                else if (source.compose.empty())
                    out = std::move(picture);
                else
                    fprintf(stderr, "[art] %s: unknown composition \"%s\"\n", m.game.c_str(), source.compose.c_str());
            };
            read(m.logo, logo);
            read(m.background, background);
        }

        int CountPngs(const std::filesystem::path& folder)
        {
            int present = 0;
            std::error_code error;
            for (const auto& entry : ListDirectory(folder, error))
                present += entry.path().extension() == ".png";
            return present;
        }

        // [Lux] The pictures the manifest's patterns give for each toy the catalogue names, and its other images.
        int LuxPortraits(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            std::set<std::string> wanted;
            if (const collection::Game* game = collection::Catalogue::Get().FindGame(m.game))
            {
                for (const auto& [type, name] : game->names)
                    for (std::string pattern : m.pictures)
                    {
                        if (size_t at = pattern.find("{name}"); at != std::string::npos)
                            pattern.replace(at, 6, Lower(name));
                        wanted.insert(pattern);
                    }
                if (m.images)
                {
                    for (const auto& [type, name] : game->images)
                        wanted.insert(name);
                    for (const auto& [category, name] : game->kindPictures)
                        wanted.insert(name);
                }
            }
            int present = 0;
            for (auto it = wanted.begin(); it != wanted.end();)
                if (Exists(folder / (*it + ".png")))
                    present++, it = wanted.erase(it);
                else
                    ++it;
            if (wanted.empty())
                return present;
            std::vector<uint8_t> stream;
            if (!lux::UnpackStream(ReadAll(disc, m.portraits.stream), stream))
            {
                fprintf(stderr, "[art] cannot read the UI images (%s) of the disc\n", m.portraits.stream.c_str());
                return present;
            }
            lux::DecodeImages(
                stream, [&](const std::string& name) { return wanted.erase(name) > 0; },
                [&](const std::string& name, const Image& image) {
                    present += SavePng(image, folder / (name + ".png"));
                });
            return present;
        }

        // True when every picture of `names` (the catalogue's portraits or artworks) is in `folder`.
        bool Complete(const std::map<uint32_t, std::string>& names, const std::filesystem::path& folder)
        {
            bool complete = !names.empty();
            for (const auto& [key, name] : names)
                complete = complete && Exists(folder / (name + ".png"));
            return complete;
        }

        // [Alchemy] Every material instance under each source's folder: its texture's first picture, named after the
        // material ("collection_zook_normal.png"). Swap Force (IGZ v7): the material names its texture in its
        // dependencies (TDEP), and the texture is an entry of the same archive ("textures\<name>.igz").
        int AlchemyMaterials(
            const std::vector<Materials>& sources, const Disc& disc, const std::filesystem::path& folder)
        {
            int present = CountPngs(folder);
            for (const Materials& source : sources)
            {
                auto archive = OpenArchive(disc, source.archive);
                if (!archive)
                {
                    fprintf(stderr, "[art] cannot read %s of the disc\n", source.archive.c_str());
                    continue;
                }
                const std::string under = Lower(source.folder), ending = Lower(source.ending);
                for (size_t i = 0; i < archive->Count(); i++)
                {
                    std::string name = Lower(archive->Name(i));
                    if (under.empty() || !name.starts_with(under) || !name.ends_with(".igz") || !name.ends_with(ending))
                        continue;
                    name = name.substr(0, name.size() - 4);
                    name = name.substr(name.find_last_of("\\/") + 1);
                    std::filesystem::path path = folder / (name + ".png");
                    if (Exists(path))
                        continue;
                    std::optional<alchemy::IgzFile> material = alchemy::IgzFile::Parse(archive->Read(i));
                    for (const std::string& dependency :
                        material ? material->Dependencies() : std::vector<std::string>{})
                    {
                        std::string texture = Lower(dependency);
                        if (!texture.starts_with("textures:/"))
                            continue;
                        std::optional<alchemy::IgzFile> scene = OpenScene(*archive, "textures\\" + texture.substr(10));
                        std::vector<alchemy::IgzFile::Picture> pictures =
                            scene ? scene->Pictures() : std::vector<alchemy::IgzFile::Picture>{};
                        Image image;
                        if (!pictures.empty() && alchemy::DecodePicture(*scene, pictures[0], image) &&
                            SavePng(image, path))
                            present++;
                        break;
                    }
                }
            }
            return present;
        }

        // [Alchemy] Streamed pictures: every entry of each source's archive whose name has `folder` then a ".png" is one
        // picture (its own IGZ), written as the last part of that path ("traps/square/216_12291.png/0x....igz" gives
        // "216_12291.png"; Trap Team's toys sit in year folders, the file name is the toy type, variant and name).
        int AlchemyStreamed(
            const std::vector<Materials>& sources, const Disc& disc, const std::filesystem::path& folder)
        {
            int present = CountPngs(folder);
            for (const Materials& source : sources)
            {
                auto archive = OpenArchive(disc, source.archive);
                if (!archive)
                {
                    fprintf(stderr, "[art] cannot read %s of the disc\n", source.archive.c_str());
                    continue;
                }
                const alchemy::IgaArchive& iga = *archive;
                const std::string under = Lower(source.folder);
                for (size_t i = 0; i < iga.Count(); i++)
                {
                    std::string name = Lower(iga.Name(i));
                    size_t at = name.find(under),
                           end = at == std::string::npos ? at : name.find(".png", at + under.size());
                    if (end == std::string::npos)
                        continue;
                    name = name.substr(at + under.size(), end - at - under.size());
                    std::filesystem::path path = folder / (name.substr(name.find_last_of('/') + 1) + ".png");
                    if (Exists(path))
                        continue;
                    std::optional<alchemy::IgzFile> scene = alchemy::IgzFile::Parse(iga.Read(i));
                    if (!scene)
                        continue;
                    const alchemy::IgzFile& file = *scene;
                    std::vector<alchemy::IgzFile::Picture> pictures = file.Pictures();
                    Image image;
                    if (!pictures.empty() && alchemy::DecodePicture(file, pictures[0], image) && SavePng(image, path))
                        present++;
                }
            }
            return present;
        }

        // [Alchemy] Every square picture of the entry under the manifest's folder (Giants' collection screen: all
        // Skylanders and their decos, sidekicks and items), named as on the disc ("eruptor_lightcore.png"). Done when
        // every portrait the catalogue's "portraits" names is there.
        int AlchemyPortraits(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            const collection::Game* game = collection::Catalogue::Get().FindGame(m.game);
            int present = CountPngs(folder);
            if (game != nullptr && Complete(game->portraits, folder))
                return present;
            if (!m.portraitMaterials.empty())
                return AlchemyMaterials(m.portraitMaterials, disc, folder);
            if (!m.portraitStreams.empty())
                return AlchemyStreamed(m.portraitStreams, disc, folder);
            auto archive = OpenArchive(disc, m.portraits.archive);
            std::optional<alchemy::IgzFile> scene = archive ? OpenScene(*archive, m.portraits.entry) : std::nullopt;
            if (!scene)
            {
                fprintf(stderr, "[art] cannot read %s of the disc\n", m.portraits.archive.c_str());
                return present;
            }
            const std::string under = Lower(m.folder);
            for (const alchemy::IgzFile::Picture& picture : scene->Pictures())
            {
                std::string name = Lower(picture.name);
                size_t at = name.find(under);
                if (under.empty() || at == std::string::npos || picture.width != picture.height ||
                    !name.ends_with(".png"))
                    continue;
                name = name.substr(at + under.size(), name.size() - at - under.size() - 4);
                name.erase(0, name.rfind('/') + 1); // a folder for each character in some games
                std::filesystem::path path = folder / (name + ".png");
                Image image;
                if (!Exists(path) && alchemy::DecodePicture(*scene, picture, image) && SavePng(image, path))
                    present++;
            }
            return present;
        }

        // [Alchemy] Every entry of the artworks archive under the manifest's folder: one picture each, named after the
        // entry ("eruptorseries2.png"). Done when every picture the catalogue's "artworks" and "halves" name is there
        // (Swap Force has halves alone).
        int AlchemyArtworks(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            const collection::Game* game = collection::Catalogue::Get().FindGame(m.game);
            int present = CountPngs(folder);
            if (game != nullptr && !(game->artworks.empty() && game->halves.empty()) &&
                (game->artworks.empty() || Complete(game->artworks, folder)) &&
                (game->halves.empty() || Complete(game->halves, folder)))
                return present;
            if (!m.artworkMaterials.empty())
                return AlchemyMaterials(m.artworkMaterials, disc, folder);
            if (m.artworks.archive.empty() || m.artworksFolder.empty())
                return present;
            return AlchemyStreamed({ { m.artworks.archive, m.artworksFolder, "" } }, disc, folder);
        }

        // [Alchemy] The hats' icons: every material of the manifest's "hats" (a picture each, named after the material).
        // Done when every hat of the game that the catalogue gives an icon has its file.
        int AlchemyHats(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            const collection::Catalogue& catalogue = collection::Catalogue::Get();
            const collection::Game* game = catalogue.FindGame(m.game);
            bool complete = game != nullptr && !game->hats.empty();
            for (const auto& [hat, name] : game != nullptr ? game->hats : std::map<uint16_t, std::string>{})
                if (std::string icon = catalogue.HatIcon(hat); !icon.empty())
                    complete = complete && Exists(folder / (icon + ".png"));
            return complete ? CountPngs(folder) : AlchemyMaterials(m.hatMaterials, disc, folder);
        }

        // The engine's name hash (external ids): FNV-1a of the name in lower case.
        uint32_t NameHash(std::string_view name)
        {
            uint32_t hash = 0x811C9DC5;
            for (unsigned char c : name)
                hash = (hash ^ uint32_t(std::tolower(c))) * 0x01000193;
            return hash;
        }

        // [Alchemy] A material file's materials, by name in lower case: the texture each draws, as its dependency's name
        // ("JuiceStandard_Eruptor_Up1_10.igz"). The root list (ROOT) and the name list (ONAM) hold the materials in the
        // same order; a material's texture object follows it in the file [V: Swap Force, SuperChargers, Imaginators]. v7:
        // an igTextureAttr2 whose word 15 indexes the EXID pairs { namespace, NameHash of the dependency's name }; the
        // name list keeps string indices. v9: an igGraphicsTexture whose word 4 is 0x80000000 | an index among the EXNM
        // pairs { name, namespace } whose first word has the top bit; the name list keeps pointers.
        std::map<std::string, std::string> MaterialTextures(const alchemy::IgzFile& z)
        {
            std::map<std::string, std::string> out;
            std::vector<uint32_t> root = z.RecordWords("ROOT"), onam = z.RecordWords("ONAM");
            std::optional<uint64_t> rootList = root.empty() ? std::nullopt : z.Pointer(root[0]);
            std::optional<uint64_t> nameList = onam.empty() ? std::nullopt : z.Pointer(onam[0]);
            if (!rootList || !nameList)
                return out;
            const bool v7 = z.Version() == 7;
            const std::vector<std::string>& strings = z.StringTable();
            std::vector<std::string> textures; // the dependencies' names, "textures:/" dropped
            for (const std::string& dependency : z.Dependencies())
                if (dependency.starts_with("textures:/"))
                    textures.push_back(dependency.substr(10));
            std::vector<uint32_t> ids = z.RecordWords(v7 ? "EXID" : "EXNM"), handles;
            for (size_t i = 0; !v7 && i + 1 < ids.size(); i += 2)
                if (ids[i] & 0x80000000)
                    handles.push_back(ids[i] & 0x7FFFFFFF);
            auto texture = [&](uint64_t object) -> std::string {
                const std::string type = z.TypeName(object);
                if (v7 && type == "igTextureAttr2")
                {
                    const size_t id = z.Word(object, 15);
                    for (const std::string& name : textures)
                        if (2 * id + 1 < ids.size() && NameHash(name.substr(0, name.size() - 4)) == ids[2 * id + 1])
                            return name;
                }
                else if (!v7 && type == "igGraphicsTexture")
                {
                    const size_t handle = z.Word(object, 4) & 0x7FFFFFFF;
                    if (handle < handles.size() && handles[handle] < strings.size())
                        return strings[handles[handle]] + ".igz";
                }
                return {};
            };
            auto items = [&](uint64_t list, uint32_t stride) {
                std::vector<uint32_t> words;
                std::optional<uint64_t> data = z.Pointer(z.Word(list, 5));
                for (uint32_t i = 0; data && i < z.Word(list, 2) && i < 0x10000; i++)
                    words.push_back(z.Be32(*data + uint64_t(stride) * i));
                return words;
            };
            std::vector<uint32_t> materials = items(*rootList, 4), names = items(*nameList, 8);
            std::vector<uint64_t> objects = z.ObjectOffsets(), starts;
            for (uint32_t material : materials)
                if (std::optional<uint64_t> at = z.Pointer(material))
                    starts.push_back(*at);
            std::sort(starts.begin(), starts.end());
            for (size_t i = 0; i < materials.size() && i < names.size(); i++)
            {
                std::optional<uint64_t> start = z.Pointer(materials[i]);
                std::optional<uint64_t> name = v7 ? std::nullopt : z.Pointer(names[i]);
                std::string key = v7 ? (names[i] < strings.size() ? strings[names[i]] : std::string())
                                     : (name ? z.String(*name) : std::string());
                if (!start || key.empty())
                    continue;
                auto next = std::upper_bound(starts.begin(), starts.end(), *start);
                const uint64_t end = next == starts.end() ? UINT64_MAX : *next;
                for (auto object = std::lower_bound(objects.begin(), objects.end(), *start);
                    object != objects.end() && *object < end; ++object)
                    if (std::string found = texture(*object); !found.empty())
                    {
                        out[Lower(key)] = found;
                        break;
                    }
            }
            return out;
        }

        // [Alchemy] The upgrades' pictures upgrades.json names (Swap Force and later: "<file>.<material>"), each written
        // as <icon>.png in lower case, and the creation crystals' ("crystal_classes", "crystal_elements"). The material
        // file is an entry of the archive named after it ("archives/zook_abilityupgrades.pak"), else of the one named after
        // the longest start of its name cut at a '_' ("CYOS_PrimaryPowersUpgrade_Pistol_PrimaryMarksmanUpgrade" in
        // "archives/cyos_primarypowersupgrade.pak"); its texture another entry of the same archive. Giants and Trap Team
        // (no "reader"): "<archive>.<texture>", the texture an entry of character/<archive>.arc. Spyro's Adventure
        // ("picture_stream"): "<stream>.<texture>", a texture of that Lux stream. Read once by each UpgradesVersion: a
        // "read" file marks the folder done, the pictures the disc does not have included.
        int UpgradeIconsOf(std::string_view game, const collection::Json& manifest, const Disc& disc,
            const std::filesystem::path& folder)
        {
            const std::filesystem::path done = folder / "read";
            if (ReadVersion(done) == UpgradesVersion)
                return CountPngs(folder);
            const collection::Json upgrades = ReadJson(collection::UpgradeFile(game));
            if (!upgrades.IsObject())
                return CountPngs(folder);
            std::map<std::string, std::set<std::string>> byFile; // file -> materials, lower case
            auto want = [&](const collection::Json& ref) {
                if (std::string icon = Lower(ref.AsString());
                    icon.find('.') != std::string::npos && !Exists(folder / (icon + ".png")))
                    byFile[icon.substr(0, icon.find('.'))].insert(icon.substr(icon.find('.') + 1));
            };
            for (const auto& [type, toy] : upgrades["toys"].Members())
            {
                for (const collection::Json& upgrade : toy["upgrades"].Items())
                    want(upgrade["icon"]);
                for (const collection::Json& mod : toy["mods"].Items())
                    want(mod["icon"]);
            }
            for (const char* crystals : { "crystal_classes", "crystal_elements" })
                for (const auto& [key, icons] : upgrades[crystals].Members())
                    for (const collection::Json& icon : icons.Items())
                        want(icon);
            std::map<std::string, std::optional<alchemy::IgaArchive>> archives;
            const std::string stream = manifest["picture_stream"].AsString();
            for (const auto& [file, materials] : byFile)
            {
                if (!stream.empty())
                {
                    std::string path = stream;
                    if (size_t at = path.find("{name}"); at != std::string::npos)
                        path.replace(at, 6, file);
                    std::vector<uint8_t> unpacked;
                    // A character stream nests its records: found by their package, as a level's.
                    if (lux::UnpackStream(ReadAll(disc, path), unpacked))
                        lux::ForEachPackage(
                            unpacked, [&, &file = file, &materials = materials](const lux::Package& package) {
                                Image image;
                                if (materials.contains(Lower(package.name)) &&
                                    DecodeTexture(package.data, package.size, package.texture, image))
                                    SavePng(image, folder / (file + "." + Lower(package.name) + ".png"));
                            });
                    continue;
                }
                if (!manifest["reader"].IsString())
                {
                    std::optional<alchemy::IgaArchive> arc = OpenArchive(disc, "character/" + file + ".arc");
                    for (const std::string& texture : materials)
                    {
                        std::optional<alchemy::IgzFile> scene =
                            arc ? OpenScene(*arc, "/" + texture + ".") : std::nullopt;
                        std::vector<alchemy::IgzFile::Picture> pictures =
                            scene ? scene->Pictures() : std::vector<alchemy::IgzFile::Picture>{};
                        Image image;
                        if (!pictures.empty() && alchemy::DecodePicture(*scene, pictures[0], image))
                            SavePng(image, folder / (file + "." + texture + ".png"));
                    }
                    continue;
                }
                // Its own archive, else a shared one named after the start of its name (the longest that is one).
                std::optional<alchemy::IgaArchive>* archive = nullptr;
                for (size_t cut = file.size(); archive == nullptr && cut != std::string::npos && cut > 0;
                    cut = file.rfind('_', cut - 1))
                {
                    const std::string path = "archives/" + file.substr(0, cut) + ".pak";
                    auto found = archives.find(path);
                    if (found == archives.end())
                        found = archives.emplace(path, OpenArchive(disc, path)).first;
                    if (found->second)
                        archive = &found->second;
                }
                std::optional<alchemy::IgzFile> material =
                    archive ? OpenScene(**archive, "/" + file + ".igz") : std::nullopt;
                if (!material)
                    continue;
                for (const auto& [name, texture] : MaterialTextures(*material))
                {
                    if (!materials.contains(name))
                        continue;
                    std::optional<alchemy::IgzFile> scene = OpenScene(**archive, "textures/" + texture);
                    std::vector<alchemy::IgzFile::Picture> pictures =
                        scene ? scene->Pictures() : std::vector<alchemy::IgzFile::Picture>{};
                    Image image;
                    if (!pictures.empty() && alchemy::DecodePicture(*scene, pictures[0], image))
                        SavePng(image, folder / (file + "." + name + ".png"));
                }
            }
            std::ofstream(done, std::ios::trunc) << "version=" << UpgradesVersion << "\n";
            return CountPngs(folder);
        }

        // [Wii] The pictures the catalogue's "portraits" names, textures of the manifest's package, named as on the disc
        // ("ICON_Portrait_Zook_S1_Large_DA.png").
        int WiiPortraits(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            const collection::Game* game = collection::Catalogue::Get().FindGame(m.game);
            std::set<std::string, std::less<>> wanted;
            for (const auto& [key, name] : game != nullptr ? game->portraits : std::map<uint32_t, std::string>{})
                if (!Exists(folder / (name + ".png")))
                    wanted.insert(name);
            if (!wanted.empty())
                PkzPictures(
                    ReadAll(disc, m.portraits.pkz), [&](std::string_view name) { return wanted.contains(name); },
                    [&](const std::string& name, const Image& image) { SavePng(image, folder / (name + ".png")); });
            return CountPngs(folder);
        }

        // A toy's name as a key: lower case, letters and digits only ("Chop Chop" and "chopchop" meet).
        std::string NameKey(std::string_view name)
        {
            std::string key;
            for (char c : name)
                if (std::isalnum(static_cast<unsigned char>(c)))
                    key += char(std::tolower(static_cast<unsigned char>(c)));
            return key;
        }

        // [3DS] Each plain toy's portrait as <type>.png, the collection's last resort (icons.cpp), whatever the disc
        // names it: a texture of `pkz` named as the catalogue names a toy (a display name, a game's internal name or
        // plain portrait); the shortest picture under `folder` in each toy's own archive (`archives`: "<prefix><type>_
        // <name>.bld", the shortest such name of a type, its plain toy's); or the pictures under `folder` of one entry,
        // the toy's name between `folder` and `ending`. Square textures only (a swapper's halves are not), cut to what
        // they show. A swapper's half is a strip twice as wide as high: it is put where it sits in the whole square
        // (the top's at the top), not cut, so that the two halves join (JoinHalves); a whole swapper's picture is no half.
        // A bottom's strip starts with an empty margin (16 to 29 rows of 128) that the top covers: it is put 40 rows
        // higher, which leaves no gap at any of the 16 swappers' waists.
        int TypedPortraits(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            if (int present = CountPngs(folder); present > 0)
                return present;
            const collection::Catalogue& catalogue = collection::Catalogue::Get();
            std::map<std::string, uint16_t, std::less<>> types; // the first toy of each key
            for (const collection::Toy& toy : catalogue.Toys())
                types.emplace(NameKey(toy.name), toy.type);
            for (const collection::Game& game : catalogue.Games())
            {
                for (const auto& [type, name] : game.names)
                    types.emplace(NameKey(name), type);
                for (const auto& [key, name] : game.portraits)
                    if ((key & 0xFFFF) == 0)
                        types.emplace(NameKey(name), uint16_t(key >> 16));
            }
            auto save = [&folder, &catalogue](uint16_t type, const Image& image) {
                const std::filesystem::path file = folder / (std::to_string(type) + ".png");
                const collection::Toy* toy = catalogue.Find(type);
                const bool top = toy != nullptr && toy->category == collection::Category::SwapTop;
                if (image.rgba.empty() || Exists(file))
                    return;
                if (top || (toy != nullptr && toy->category == collection::Category::SwapBottom))
                {
                    if (image.width != 2 * image.height)
                        return;
                    Image whole;
                    whole.width = whole.height = image.width;
                    whole.rgba.assign(size_t(image.width) * image.width, 0);
                    std::copy(image.rgba.begin(), image.rgba.end(),
                        whole.rgba.begin() + (top ? 0 : std::ptrdiff_t(image.width) * (image.height * 11 / 16)));
                    SavePng(whole, file);
                }
                else if (image.width == image.height)
                    SavePng(Visible(image), file); // SSA's card sits in a corner of its square
            };
            const std::string under = Lower(m.folder), ending = Lower(m.portraitEnding);
            if (!m.portraits.pkz.empty())
                PkzPictures(
                    ReadAll(disc, m.portraits.pkz),
                    [&](std::string_view name) { return types.contains(NameKey(name)); },
                    [&](const std::string& name, const Image& image) {
                        save(types.find(NameKey(name))->second, image);
                    });
            else if (!m.portraitArchives.empty() && disc.files)
            {
                std::map<uint16_t, std::string> archives;
                for (const std::string& prefix : { Lower(m.portraitArchives), Lower(m.halfArchives) })
                    for (const std::string& path : prefix.empty() ? std::vector<std::string>{} : disc.files())
                    {
                        const std::string lower = Lower(path);
                        size_t digits = prefix.size();
                        while (digits < lower.size() && std::isdigit(static_cast<unsigned char>(lower[digits])))
                            digits++;
                        if (!lower.starts_with(prefix) || digits == prefix.size() || digits - prefix.size() > 5 ||
                            lower[digits] != '_' || !lower.ends_with(".bld"))
                            continue;
                        const unsigned long type = std::stoul(lower.substr(prefix.size(), digits - prefix.size()));
                        if (type > 0xFFFF)
                            continue;
                        std::string& kept = archives[uint16_t(type)];
                        if (kept.empty() || path.size() < kept.size())
                            kept = path;
                    }
                for (const auto& [type, path] : archives)
                {
                    auto archive = OpenArchive(disc, path);
                    std::optional<alchemy::IgzFile> scene =
                        archive ? OpenScene(*archive, m.portraits.entry) : std::nullopt;
                    const std::vector<alchemy::IgzFile::Picture> pictures =
                        scene ? scene->Pictures() : std::vector<alchemy::IgzFile::Picture>{};
                    const alchemy::IgzFile::Picture* shortest = nullptr;
                    for (const alchemy::IgzFile::Picture& picture : pictures)
                        if (Lower(picture.name).find(under) != std::string::npos &&
                            (shortest == nullptr || picture.name.size() < shortest->name.size()))
                            shortest = &picture;
                    if (Image image; shortest != nullptr && alchemy::DecodePicture(*scene, *shortest, image))
                        save(type, image);
                }
            }
            else if (auto archive = OpenArchive(disc, m.portraits.archive))
                if (std::optional<alchemy::IgzFile> scene = OpenScene(*archive, m.portraits.entry))
                    for (const alchemy::IgzFile::Picture& picture : scene->Pictures())
                    {
                        const std::string name = Lower(picture.name);
                        const size_t at = name.find(under);
                        if (at == std::string::npos || !name.ends_with(ending))
                            continue;
                        const size_t from = at + under.size();
                        auto type = from + ending.size() <= name.size()
                                        ? types.find(NameKey(name.substr(from, name.size() - ending.size() - from)))
                                        : types.end();
                        if (Image image; type != types.end() && alchemy::DecodePicture(*scene, picture, image))
                            save(type->second, image);
                    }
            return CountPngs(folder);
        }

        int ReadPortraits(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            if (m.typedPortraits)
                return TypedPortraits(m, disc, folder);
            if (!m.portraits.pkz.empty())
                return WiiPortraits(m, disc, folder);
            if (!m.portraits.stream.empty())
                return LuxPortraits(m, disc, folder);
            if (!m.portraits.archive.empty() || !m.portraitMaterials.empty() || !m.portraitStreams.empty())
                return AlchemyPortraits(m, disc, folder);
            return CountPngs(folder);
        }

        // The manifest's "tint" (Source::tint): "white", the shape in white (Giants' grey pet mask); "glyph", the light
        // glyph of a dark badge alone, in white (Imaginators' class icons: about 70 % of the badge is near black, the
        // glyph near white); "element", a grey mask in the element's colour (Giants' element icons); "black", the shape in
        // black (Swap Force's movement symbols, drawn on their hexagon).
        void Tint(Image& image, const std::string& tint, const std::string& key)
        {
            if (tint == "glyph")
            {
                // The badge's lit rim is as light as the glyph: only what its dark ring encloses is kept (the glyph
                // reaches 0.6 of the picture's half-size, the rim starts at 0.65). Inside the ring, the frame's grey
                // highlights (top left, bottom right, from 0.49 out) are told from the glyph by their colour: a chroma
                // under 96, where the glyph's is mostly higher.
                const float centreX = float(image.width) / 2, centreY = float(image.height) / 2,
                            inside = 0.63f * std::min(centreX, centreY), frame = 0.45f * std::min(centreX, centreY);
                for (size_t i = 0; i < image.rgba.size(); i++)
                {
                    uint32_t& pixel = image.rgba[i];
                    uint32_t r = pixel & 0xFF, g = pixel >> 8 & 0xFF, b = pixel >> 16 & 0xFF,
                             luma = (r * 3 + g * 6 + b) / 10;
                    uint32_t keep = luma <= 64 ? 0 : luma >= 192 ? 255 : (luma - 64) * 2;
                    const size_t row = i / image.width, column = i % image.width;
                    const float dx = float(column) + 0.5f - centreX, dy = float(row) + 0.5f - centreY;
                    const float distance = dx * dx + dy * dy;
                    const uint32_t chroma = std::max({ r, g, b }) - std::min({ r, g, b });
                    if (distance > inside * inside || (distance > frame * frame && chroma < 96))
                        keep = 0;
                    pixel = ((pixel >> 24) * keep / 255) << 24 | 0xFFFFFF;
                }
                return;
            }
            if (tint == "black")
            {
                for (uint32_t& pixel : image.rgba)
                    pixel &= 0xFF000000u;
                return;
            }
            uint32_t rgb = 0xFFFFFF;
            if (tint == "element")
                rgb = collection::ElementRgb(collection::ParseElement(key.substr(key.find('_') + 1)));
            else if (tint != "white")
                return;
            for (uint32_t& pixel : image.rgba)
            {
                // The mask's brightness, 128 its middle grey, scales the colour (white: the glyph's shape only).
                uint32_t r = pixel & 0xFF, g = pixel >> 8 & 0xFF, b = pixel >> 16 & 0xFF,
                         luma = (r * 3 + g * 6 + b) / 10;
                uint32_t scale = tint == "white" ? 255 : std::min<uint32_t>(luma * 2, 255);
                uint32_t out = 0;
                for (int c = 0; c < 3; c++)
                    out |= ((rgb >> (16 - 8 * c) & 0xFF) * scale / 255) << (8 * c);
                pixel = (pixel & 0xFF000000u) | out;
            }
        }

        // `image` drawn over `plate`, scaled to the plate's size: Swap Force's HUD puts its movement symbols on a hexagon.
        Image Under(const Image& image, const Image& plate)
        {
            Image out = plate;
            for (uint32_t y = 0; y < out.height; y++)
                for (uint32_t x = 0; x < out.width; x++)
                {
                    const uint32_t top =
                        image.rgba[size_t(y * image.height / out.height) * image.width + x * image.width / out.width];
                    uint32_t& bottom = out.rgba[size_t(y) * out.width + x];
                    const uint32_t a = top >> 24, keep = 255 - a;
                    uint32_t mixed = std::max(a, bottom >> 24) << 24;
                    for (int shift = 0; shift < 24; shift += 8)
                        mixed |= ((top >> shift & 0xFF) * a + (bottom >> shift & 0xFF) * keep) / 255 << shift;
                    bottom = mixed;
                }
            return out;
        }

        // The manifest's icons missing from `folder`, each written as <key>.png; the number of icons there afterwards.
        int ReadIcons(const Manifest& m, const Disc& disc, const std::filesystem::path& folder)
        {
            std::map<std::string, std::set<std::string>> streams; // [Lux] decoded together
            for (const auto& [key, source] : m.icons)
                if (!source.stream.empty() && !Exists(folder / (key + ".png")))
                    streams[source.stream].insert(source.picture);
            // The hashed ones are ExtractHashedIcons'.
            std::map<std::string, std::map<std::string, Image>> decoded;
            for (const auto& [stream, names] : streams)
                decoded[stream] = LuxPictures(disc, stream, names);
            int present = 0;
            for (const auto& [key, source] : m.icons)
            {
                std::filesystem::path path = folder / (key + ".png");
                if (source.hash != 0)
                {
                    present += Exists(path);
                    continue;
                }
                if (!Exists(path))
                {
                    Image image;
                    if (!source.stream.empty())
                    {
                        auto found = decoded[source.stream].find(source.picture);
                        if (found != decoded[source.stream].end())
                            image = found->second;
                    }
                    else
                        AlchemyPicture(disc, source, source.picture, image);
                    Tint(image, source.tint, key);
                    if (!source.underArchive.empty() && !image.rgba.empty())
                    {
                        Source under;
                        under.archive = source.underArchive;
                        under.entry = source.underEntry;
                        Image plate;
                        if (AlchemyPicture(disc, under, {}, plate) && !plate.rgba.empty())
                            image = Under(image, plate);
                    }
                    if (image.rgba.empty() || !SavePng(image, path))
                        continue;
                }
                present++;
            }
            return present;
        }

    }

    const char* RoleFile(Role role)
    {
        switch (role)
        {
        case Role::Logo: return "logo.png";
        case Role::Background: return "background.png";
        case Role::TitleIcon: return "title_icon.png";
        case Role::Count: break;
        }
        return "";
    }

    std::filesystem::path CacheFolder(std::string_view game)
    {
        std::filesystem::path data = datadir::Game(game);
        return data.empty() ? std::filesystem::path() : data / "launcher-cache";
    }

    std::filesystem::path PortraitFolder(std::string_view game)
    {
        if (const char* folder = arkeyanenv::Get("ARKEYAN_PORTRAITS"))
            return datadir::FromText(folder);
        std::filesystem::path data = datadir::Game(game);
        return data.empty() ? std::filesystem::path() : data / "portraits";
    }

    std::filesystem::path ArtworkFolder(std::string_view game)
    {
        std::filesystem::path portraits = PortraitFolder(game);
        return portraits.empty() ? portraits : portraits / "artworks";
    }

    int ExtractHashedIcons(std::string_view game, const Disc& disc, const PictureHash& hashOf)
    try
    {
        const Manifest* where = FindManifest(game);
        std::filesystem::path folder = IconFolder(game);
        if (where == nullptr || folder.empty())
            return 0;
        int written = 0;
        std::error_code error;
        for (const auto& [key, source] : where->icons)
        {
            std::filesystem::path path = folder / (key + ".png");
            if (source.hash == 0 || Exists(path))
                continue;
            auto archive = OpenArchive(disc, source.archive);
            std::optional<alchemy::IgzFile> scene = archive ? OpenScene(*archive, source.entry) : std::nullopt;
            if (!scene)
                continue;
            const alchemy::IgzFile& file = *scene;
            for (const alchemy::IgzFile::Picture& picture : file.Pictures())
            {
                Image whole;
                if (hashOf(file, picture) != source.hash || !alchemy::DecodePicture(file, picture, whole))
                    continue;
                const int x = source.crop[0], y = source.crop[1], w = source.crop[2], h = source.crop[3];
                if (w <= 0 || h <= 0 || x < 0 || y < 0 || uint32_t(x + w) > whole.width ||
                    uint32_t(y + h) > whole.height)
                    break;
                // A disc of the crop's larger side, the crop in its middle: a cut of a model's texture has no edge of
                // its own, so it is shaped like the other marks.
                const int side = std::max(w, h);
                const float radius = side / 2.0f;
                Image icon;
                icon.width = icon.height = uint32_t(side);
                icon.rgba.assign(size_t(side) * size_t(side), 0);
                for (int row = 0; row < side; row++)
                    for (int column = 0; column < side; column++)
                    {
                        int fromX = x + column - (side - w) / 2, fromY = y + row - (side - h) / 2;
                        if (fromX < x || fromY < y || fromX >= x + w || fromY >= y + h)
                            continue;
                        // The crop is measured on the texture dump, whose rows run the other way from DecodePicture's
                        // [V: Jawbreaker's, 2026-11-21].
                        fromY = int(whole.height) - 1 - fromY;
                        float dx = column + 0.5f - radius, dy = row + 0.5f - radius;
                        float cover = std::clamp(radius - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
                        uint32_t pixel = whole.rgba[size_t(fromY) * whole.width + size_t(fromX)];
                        uint32_t alpha = uint32_t((pixel >> 24) * cover);
                        icon.rgba[size_t(row) * side + column] = (pixel & 0xFFFFFF) | alpha << 24;
                    }
                std::filesystem::create_directories(folder, error);
                written += SavePng(icon, path) ? 1 : 0;
                break;
            }
        }
        return written;
    }
    catch (const std::exception& failure) // a malformed disc: no icon, the caller goes on
    {
        fprintf(stderr, "[art] %.*s: hashed icons not read (%s)\n", int(game.size()), game.data(), failure.what());
        return 0;
    }

    std::filesystem::path IconFolder(std::string_view game)
    {
        std::filesystem::path portraits = PortraitFolder(game);
        return portraits.empty() ? portraits : portraits / "icons";
    }

    std::filesystem::path HatFolder(std::string_view game)
    {
        std::filesystem::path portraits = PortraitFolder(game);
        return portraits.empty() ? portraits : portraits / "hats";
    }

    std::filesystem::path UpgradeIconFolder(std::string_view game)
    {
        std::filesystem::path portraits = PortraitFolder(game);
        return portraits.empty() ? portraits : portraits / "upgrades";
    }

    std::string CachedPath(std::string_view game, Role role)
    {
        std::filesystem::path folder = CacheFolder(game);
        if (folder.empty() || !Exists(folder / RoleFile(role)))
            return {};
        return Text(folder / RoleFile(role));
    }

    bool Known(std::string_view game) { return FindManifest(game) != nullptr; }

    std::vector<std::string> SceneNames(std::string_view game)
    {
        std::vector<std::string> names;
        if (const Manifest* where = FindManifest(game))
            for (const SceneGroup& group : where->scenes)
                for (const std::string& entry : group.names)
                    names.push_back(SceneName(entry));
        return names;
    }

    std::string CachedScene(std::string_view game, std::string_view name)
    {
        std::filesystem::path cache = CacheFolder(game);
        if (cache.empty() || name.empty())
            return {};
        std::filesystem::path file = cache / "scenes" / (std::string(name) + ".png");
        return Exists(file) ? Text(file) : std::string();
    }

    bool ScenesRead(std::string_view game)
    {
        const Manifest* where = FindManifest(game);
        std::filesystem::path cache = CacheFolder(game);
        if (where == nullptr || where->scenes.empty() || cache.empty())
            return true; // nothing to read
        std::ifstream marker(cache / "scenes" / "done");
        int version = 0;
        return marker >> version && version == CacheVersion;
    }

    int ExtractScenes(std::string_view game, const Disc& disc, const std::atomic<bool>* stop)
    try
    {
        const Manifest* where = FindManifest(game);
        std::filesystem::path cache = CacheFolder(game);
        if (where == nullptr || where->scenes.empty() || cache.empty())
            return 0;
        std::filesystem::path folder = cache / "scenes";
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        if (!ScenesRead(game) && ReadScenes(*where, disc, folder, stop))
            std::ofstream(folder / "done", std::ios::trunc)
                << CacheVersion << "\n"; // asked no more until the reader changes
        int present = 0;
        for (const auto& entry : ListDirectory(folder, error))
            present += entry.path().extension() == ".png";
        return present;
    }
    catch (const std::exception& failure) // a malformed disc: no art, the caller goes on
    {
        fprintf(stderr, "[art] %.*s: scenes not read (%s)\n", int(game.size()), game.data(), failure.what());
        return 0;
    }

    std::vector<std::string> WriteScenes(std::string_view game, const Disc& disc, const std::filesystem::path& folder)
    try
    {
        const Manifest* where = FindManifest(game);
        std::error_code error;
        std::vector<std::string> written;
        std::filesystem::create_directories(folder, error);
        if (where == nullptr || error)
            return written;
        ReadScenes(*where, disc, folder, nullptr);
        for (const std::string& name : SceneNames(game))
            if (Exists(folder / (name + ".png")))
                written.push_back(name);
        return written;
    }
    catch (const std::exception& failure) // a malformed disc: no art, the caller goes on
    {
        fprintf(stderr, "[art] %.*s: scenes not read (%s)\n", int(game.size()), game.data(), failure.what());
        return {};
    }

    std::string PickScene(const std::vector<std::string>& names, std::string_view last, uint32_t random)
    {
        std::vector<const std::string*> choices;
        for (const std::string& name : names)
            if (name != last || names.size() < 2)
                choices.push_back(&name);
        return choices.empty() ? std::string() : *choices[random % choices.size()];
    }

    namespace
    {
        // A mask's 4-connected pieces (`on` pixels): the label of each pixel (-1: off) and each piece's size and whether it
        // touches the picture's edge.
        struct Pieces
        {
            std::vector<int> label;
            std::vector<int> size;
            std::vector<char> edge;
        };

        Pieces Label(const std::vector<char>& on, int w, int h)
        {
            Pieces out{ std::vector<int>(on.size(), -1), {}, {} };
            std::vector<int> stack;
            for (size_t start = 0; start < on.size(); start++)
            {
                if (!on[start] || out.label[start] >= 0)
                    continue;
                const int id = int(out.size.size());
                out.size.push_back(0);
                out.edge.push_back(0);
                stack.assign(1, int(start));
                out.label[start] = id;
                while (!stack.empty())
                {
                    const int at = stack.back();
                    stack.pop_back();
                    out.size[id]++;
                    const int x = at % w, y = at / w;
                    if (x == 0 || y == 0 || x == w - 1 || y == h - 1)
                        out.edge[id] = 1;
                    for (const int next :
                        { x > 0 ? at - 1 : -1, x < w - 1 ? at + 1 : -1, y > 0 ? at - w : -1, y < h - 1 ? at + w : -1 })
                        if (next >= 0 && on[size_t(next)] && out.label[size_t(next)] < 0)
                            out.label[size_t(next)] = id, stack.push_back(next);
                }
            }
            return out;
        }

        // The mask grown by `steps` pixels (4-neighbour steps: a diamond).
        std::vector<char> Grow(const std::vector<char>& on, int w, int h, int steps)
        {
            std::vector<int> distance(on.size(), -1);
            std::vector<int> frontier;
            for (size_t i = 0; i < on.size(); i++)
                if (on[i])
                    distance[i] = 0, frontier.push_back(int(i));
            for (int step = 1; step <= steps && !frontier.empty(); step++)
            {
                std::vector<int> next;
                for (const int at : frontier)
                {
                    const int x = at % w, y = at / w;
                    for (const int n :
                        { x > 0 ? at - 1 : -1, x < w - 1 ? at + 1 : -1, y > 0 ? at - w : -1, y < h - 1 ? at + w : -1 })
                        if (n >= 0 && distance[size_t(n)] < 0)
                            distance[size_t(n)] = step, next.push_back(n);
                }
                frontier = std::move(next);
            }
            std::vector<char> out(on.size());
            for (size_t i = 0; i < on.size(); i++)
                out[i] = distance[i] >= 0;
            return out;
        }

        // The enclosed pieces of the space between walls (not touching the edge), those at least `least` times the
        // largest one's size.
        std::vector<char> Enclosed(const std::vector<char>& wall, int w, int h, float least)
        {
            std::vector<char> open(wall.size());
            for (size_t i = 0; i < wall.size(); i++)
                open[i] = !wall[i];
            const Pieces pieces = Label(open, w, h);
            int largest = 0;
            for (size_t id = 0; id < pieces.size.size(); id++)
                if (!pieces.edge[id])
                    largest = std::max(largest, pieces.size[id]);
            std::vector<char> out(wall.size(), 0);
            for (size_t i = 0; i < wall.size(); i++)
                if (const int id = pieces.label[i];
                    id >= 0 && !pieces.edge[size_t(id)] && float(pieces.size[size_t(id)]) >= least * float(largest))
                    out[i] = 1;
            return out;
        }

        // A separable box blur of radius r.
        std::vector<float> Blur(std::vector<float> in, int w, int h, int r)
        {
            std::vector<float> line;
            for (int pass = 0; pass < 2; pass++)
            {
                const int count = pass == 0 ? h : w, length = pass == 0 ? w : h;
                const size_t step = pass == 0 ? 1 : size_t(w);
                line.resize(size_t(length));
                for (int k = 0; k < count; k++)
                {
                    const size_t base = pass == 0 ? size_t(k) * w : size_t(k);
                    for (int i = 0; i < length; i++)
                        line[size_t(i)] = in[base + size_t(i) * step];
                    float sum = 0;
                    for (int i = -r; i <= r; i++)
                        sum += line[size_t(std::clamp(i, 0, length - 1))];
                    for (int i = 0; i < length; i++)
                    {
                        in[base + size_t(i) * step] = sum / float(2 * r + 1);
                        sum += line[size_t(std::min(i + r + 1, length - 1))] - line[size_t(std::max(i - r, 0))];
                    }
                }
            }
            return in;
        }

        // The mask grown by a box of rx by ry pixels each way, or by the disc inside it.
        std::vector<char> GrowShape(const std::vector<char>& on, int w, int h, int rx, int ry, bool disc = false)
        {
            std::vector<char> out = on;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    const size_t at = size_t(y) * w + x;
                    // Only the mask's border reaches anything new.
                    if (!on[at] || (x > 0 && x < w - 1 && y > 0 && y < h - 1 && on[at - 1] && on[at + 1] &&
                                       on[at - size_t(w)] && on[at + size_t(w)]))
                        continue;
                    for (int dy = std::max(-ry, -y); dy <= std::min(ry, h - 1 - y); dy++)
                    {
                        const int reach = disc ? int(std::sqrt(float(rx * rx - dy * dy))) : rx;
                        const auto row = out.begin() + ptrdiff_t(y + dy) * w;
                        std::fill(row + std::max(x - reach, 0), row + std::min(x + reach, w - 1) + 1, char(1));
                    }
                }
            return out;
        }

        std::vector<char> Inverted(std::vector<char> on)
        {
            for (char& v : on)
                v = !v;
            return on;
        }

        // The plate with 6 pixels around it, its border one soft line that does not follow each letter. Dips up to Dip
        // pixels deep are filled along a wide disc; a deeper hollow (beside the title's upper word) only gets round.
        std::vector<char> Outline(const std::vector<char>& plate, int w, int h)
        {
            constexpr int Wide = 120, Round = 30, Dip = 3, Margin = 6, Corner = 16;
            constexpr int Room = Wide + 2; // the discs need it past the picture's edges
            const int wide = w + 2 * Room, high = h + 2 * Room;
            std::vector<char> on(size_t(wide) * high, 0);
            for (int y = 0; y < h; y++)
                std::copy_n(plate.begin() + ptrdiff_t(y) * w, w, on.begin() + ptrdiff_t(y + Room) * wide + Room);
            auto grow = [&](const std::vector<char>& shape, int r) { return GrowShape(shape, wide, high, r, r, true); };
            auto shrink = [&](std::vector<char> shape, int r) { return Inverted(grow(Inverted(std::move(shape)), r)); };
            const std::vector<char> flat = shrink(grow(on, Wide), Wide);
            on = shrink(grow(on, Round), Round);
            const std::vector<char> near = grow(on, Dip);
            for (size_t i = 0; i < on.size(); i++)
                on[i] = on[i] || (flat[i] && near[i]);
            on = shrink(grow(on, Round), Round);
            on = grow(shrink(grow(on, Margin), Corner), Corner);
            std::vector<char> out(plate.size());
            for (int y = 0; y < h; y++)
                std::copy_n(on.begin() + ptrdiff_t(y + Room) * wide + Room, w, out.begin() + ptrdiff_t(y) * w);
            return out;
        }
    }

    Image TitleCut(const Image& picture)
    {
        const int w = int(picture.width), h = int(picture.height);
        if (picture.rgba.empty())
            return {};
        // The bright cloud around the letters, without the burst's thin rays and bolts (opened by 4 pixels), its gaps closed
        // (24 pixels) so the dark letters inside are enclosed, then filled: what is outside it is no letter.
        std::vector<char> bright(picture.rgba.size());
        for (size_t i = 0; i < bright.size(); i++)
        {
            const uint32_t t = picture.rgba[i];
            bright[i] = 0.299f * float(t & 0xFF) + 0.587f * float(t >> 8 & 0xFF) + 0.114f * float(t >> 16 & 0xFF) > 140;
        }
        auto shrink = [w, h](const std::vector<char>& on, int steps) {
            std::vector<char> off(on.size());
            for (size_t i = 0; i < on.size(); i++)
                off[i] = !on[i];
            off = Grow(off, w, h, steps);
            for (char& v : off)
                v = !v;
            return off;
        };
        std::vector<char> cloud = Grow(shrink(bright, 4), w, h, 4);
        {
            const Pieces pieces = Label(cloud, w, h);
            const auto largest = std::max_element(pieces.size.begin(), pieces.size.end());
            if (largest == pieces.size.end())
                return {};
            const int id = int(largest - pieces.size.begin());
            for (size_t i = 0; i < cloud.size(); i++)
                cloud[i] = pieces.label[i] == id;
        }
        cloud = shrink(Grow(cloud, w, h, 24), 24);
        {
            const std::vector<char> holes = Enclosed(cloud, w, h, 0.0f);
            for (size_t i = 0; i < cloud.size(); i++)
                cloud[i] = cloud[i] || holes[i];
        }
        // The letters: the dark pieces the cloud's light encloses.
        std::vector<char> lit(cloud.size());
        for (size_t i = 0; i < cloud.size(); i++)
            lit[i] = cloud[i] && bright[i];
        std::vector<char> letters(cloud.size());
        {
            const Pieces dark = Label(Inverted(lit), w, h);
            for (size_t i = 0; i < letters.size(); i++)
                if (const int id = dark.label[i]; id >= 0)
                    letters[i] = !dark.edge[size_t(id)] && dark.size[size_t(id)] >= 12;
        }
        // Their 3D sides are as bright as the light, but blue, beside a letter (16 pixels) and tall (15 pixels): the
        // cloud's own tints are above and under the title. They fade to a pale lilac at the bottom, where the light is cyan
        // or white.
        const std::vector<char> beside = GrowShape(letters, w, h, 16, 0);
        std::vector<char> sides = shrink(cloud, 4);
        for (size_t i = 0; i < sides.size(); i++)
        {
            const int r = int(picture.rgba[i] & 0xFF), g = int(picture.rgba[i] >> 8 & 0xFF),
                      b = int(picture.rgba[i] >> 16 & 0xFF);
            const auto [low, high] = std::minmax({ r, g, b });
            const bool lilac = b - g > g - r && b - r > 8 && b <= 247;
            sides[i] = sides[i] && beside[i] && (high - low > 60 || lilac);
        }
        sides = GrowShape(Inverted(GrowShape(Inverted(sides), w, h, 1, 7)), w, h, 1, 7);
        for (size_t i = 0; i < letters.size(); i++)
            letters[i] = letters[i] || sides[i];
        // One plate: the gaps between the letters closed (20 pixels) and filled, then a white outline.
        std::vector<char> plate =
            Inverted(GrowShape(Inverted(GrowShape(letters, w, h, 20, 20, true)), w, h, 20, 20, true));
        {
            const std::vector<char> holes = Enclosed(plate, w, h, 0.0f);
            for (size_t i = 0; i < plate.size(); i++)
                plate[i] = plate[i] || holes[i];
        }
        const std::vector<char> outlined = Outline(plate, w, h);
        const std::vector<float> inside = Blur(std::vector<float>(plate.begin(), plate.end()), w, h, 1);
        std::vector<float> alpha(outlined.begin(), outlined.end());
        alpha = Blur(Blur(Blur(std::move(alpha), w, h, 6), w, h, 6), w, h, 6);
        for (float& v : alpha) // one even line instead of each letter's bumps, then its edge made sharp again
            v = std::clamp((v - 0.5f) * 12.0f + 0.5f, 0.0f, 1.0f);
        int left = w, right = -1, top = h, bottom = -1;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (alpha[size_t(y) * w + x] > 0.03f)
                    left = std::min(left, x), right = std::max(right, x), top = std::min(top, y),
                    bottom = std::max(bottom, y);
        if (right < left || bottom < top)
            return {};
        Image cut{ uint32_t(right - left + 1), uint32_t(bottom - top + 1), {} };
        cut.rgba.reserve(size_t(cut.width) * cut.height);
        for (int y = top; y <= bottom; y++)
            for (int x = left; x <= right; x++)
            {
                const size_t i = size_t(y) * w + x;
                uint32_t texel = uint32_t(alpha[i] * 255 + 0.5f) << 24;
                for (const int shift : { 0, 8, 16 })
                    texel |= uint32_t(std::lerp(255.0f, float(picture.rgba[i] >> shift & 0xFF), inside[i]) + 0.5f)
                             << shift;
                cut.rgba.push_back(texel);
            }
        return cut;
    }

    Image Resized(const Image& picture, uint32_t width, uint32_t height)
    {
        Image out;
        if (picture.rgba.empty())
            return out;
        SDL_Surface* from = SDL_CreateSurfaceFrom(int(picture.width), int(picture.height), SDL_PIXELFORMAT_RGBA32,
            const_cast<uint32_t*>(picture.rgba.data()), int(picture.width * 4));
        SDL_Surface* to =
            from != nullptr ? SDL_ScaleSurface(from, int(width), int(height), SDL_SCALEMODE_LINEAR) : nullptr;
        if (to != nullptr)
        {
            out = { width, height, std::vector<uint32_t>(size_t(width) * height) };
            for (uint32_t y = 0; y < height; y++)
                memcpy(&out.rgba[size_t(y) * width], static_cast<const uint8_t*>(to->pixels) + size_t(y) * to->pitch,
                    size_t(width) * 4);
        }
        SDL_DestroySurface(to);
        SDL_DestroySurface(from);
        return out;
    }

    Image Feather(const Image& picture)
    {
        // Opaque inside an ellipse of 0.6 of the half sizes, transparent past 1, smoothly between.
        constexpr float Inner = 0.6f, Outer = 1.0f;
        Image soft = picture;
        const float cx = float(picture.width) / 2, cy = float(picture.height) / 2;
        for (uint32_t y = 0; y < picture.height; y++)
            for (uint32_t x = 0; x < picture.width; x++)
            {
                const float dx = (float(x) + 0.5f - cx) / cx, dy = (float(y) + 0.5f - cy) / cy;
                const float t = std::clamp((std::sqrt(dx * dx + dy * dy) - Inner) / (Outer - Inner), 0.0f, 1.0f);
                const float keep = 1 - t * t * (3 - 2 * t);
                uint32_t& texel = soft.rgba[size_t(y) * picture.width + x];
                const uint32_t alpha = uint32_t(std::lround(float(texel >> 24) * keep));
                texel = (texel & 0x00FFFFFF) | alpha << 24;
            }
        return soft;
    }

    Image LightOnBlack(const Image& picture)
    {
        // The burst's faint haze (up to Haze) goes with the black, so the title is cut closer and shows larger; the
        // faint edge left (below Visible) is cut away.
        constexpr uint32_t Haze = 48, Visible = 16;
        Image light = picture;
        uint32_t left = picture.width, right = 0, top = picture.height, bottom = 0;
        for (uint32_t y = 0; y < picture.height; y++)
            for (uint32_t x = 0; x < picture.width; x++)
            {
                uint32_t& texel = light.rgba[size_t(y) * picture.width + x];
                const uint32_t r = texel & 0xFF, g = texel >> 8 & 0xFF, b = texel >> 16 & 0xFF;
                const uint32_t a = std::max({ r, g, b });
                if (a == 0)
                {
                    texel = 0;
                    continue;
                }
                auto straight = [a](uint32_t c) { return (c * 255 + a / 2) / a; };
                const uint32_t alpha = a <= Haze ? 0 : (a - Haze) * 255 / (255 - Haze);
                texel = alpha << 24 | straight(b) << 16 | straight(g) << 8 | straight(r);
                if (alpha >= Visible)
                    left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y),
                    bottom = std::max(bottom, y + 1);
            }
        if (left >= right || top >= bottom)
            return {};
        Image cut;
        cut.width = right - left;
        cut.height = bottom - top;
        cut.rgba.resize(size_t(cut.width) * cut.height);
        for (uint32_t y = 0; y < cut.height; y++)
            std::copy_n(light.rgba.begin() + ptrdiff_t(size_t(top + y) * picture.width + left), cut.width,
                cut.rgba.begin() + ptrdiff_t(size_t(y) * cut.width));
        return cut;
    }

    Image WithoutGlow(const Image& picture)
    {
        uint32_t left = picture.width, right = 0, top = picture.height, bottom = 0;
        for (uint32_t y = 0; y < picture.height; y++)
            for (uint32_t x = 0; x < picture.width; x++)
                if (picture.rgba[size_t(y) * picture.width + x] >> 24 == 255)
                    left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y),
                    bottom = std::max(bottom, y + 1);
        if (left >= right || top >= bottom)
            return {};
        Image cut{ right - left, bottom - top, {} };
        cut.rgba.reserve(size_t(cut.width) * cut.height);
        for (uint32_t y = top; y < bottom; y++)
            for (uint32_t x = left; x < right; x++)
            {
                const uint32_t texel = picture.rgba[size_t(y) * picture.width + x];
                cut.rgba.push_back(texel >> 24 == 255 ? texel : 0);
            }
        return cut;
    }

    Image WithoutBackdrop(const Image& picture)
    {
        const uint32_t width = picture.width, height = picture.height;
        if (width == 0 || height == 0 || picture.rgba.size() < size_t(width) * height)
            return {};
        const uint32_t backdropColour = picture.rgba[0];
        auto distance = [&](size_t i) {
            uint32_t most = 0;
            for (int shift = 0; shift < 24; shift += 8)
                most = std::max<uint32_t>(
                    most, uint32_t(std::abs(int(picture.rgba[i] >> shift & 255) - int(backdropColour >> shift & 255))));
            return most;
        };
        std::vector<uint8_t> backdrop(size_t(width) * height);
        std::vector<size_t> todo;
        auto reach = [&](uint32_t x, uint32_t y) {
            const size_t i = size_t(y) * width + x;
            if (!backdrop[i] && distance(i) < 32)
                backdrop[i] = 1, todo.push_back(i);
        };
        for (uint32_t x = 0; x < width; x++)
            reach(x, 0), reach(x, height - 1);
        for (uint32_t y = 0; y < height; y++)
            reach(0, y), reach(width - 1, y);
        while (!todo.empty())
        {
            const size_t i = todo.back();
            todo.pop_back();
            const uint32_t x = uint32_t(i % width), y = uint32_t(i / width);
            if (x > 0)
                reach(x - 1, y);
            if (x + 1 < width)
                reach(x + 1, y);
            if (y > 0)
                reach(x, y - 1);
            if (y + 1 < height)
                reach(x, y + 1);
        }
        Image out = picture;
        for (uint32_t y = 0; y < height; y++)
            for (uint32_t x = 0; x < width; x++)
            {
                const size_t i = size_t(y) * width + x;
                const bool rim = (x > 0 && backdrop[i - 1]) || (x + 1 < width && backdrop[i + 1]) ||
                                 (y > 0 && backdrop[i - width]) || (y + 1 < height && backdrop[i + width]);
                if (backdrop[i])
                    out.rgba[i] = 0;
                else if (rim) // the letters' smoothed edge, blended with the backdrop: as opaque as it differs from it
                    out.rgba[i] = (out.rgba[i] & 0xFFFFFF) | std::min(255u, distance(i) * 2) << 24;
            }
        return Visible(out);
    }

    bool ReadLogo(std::string_view game, const Disc& disc, Image& logo)
    try
    {
        const Manifest* where = FindManifest(game);
        if (where == nullptr)
            return false;
        Manifest logoOnly = *where;
        logoOnly.background = {}; // not read
        Image background;
        ReadPictures(logoOnly, disc, logo, background);
        return !logo.rgba.empty();
    }
    catch (const std::exception& failure) // a malformed disc: no art, the caller goes on
    {
        fprintf(stderr, "[art] %.*s: logo not read (%s)\n", int(game.size()), game.data(), failure.what());
        return false;
    }

    collection::Json ReadLevelNames(std::string_view game, const Disc& disc)
    {
        const Manifest* where = FindManifest(game);
        return where != nullptr ? ReadLevelNamesFrom(where->levels, disc) : collection::Json::Object();
    }

    std::map<uint32_t, std::map<std::string, std::string>> ReadAwardNames(std::string_view game, const Disc& disc)
    {
        const Manifest* where = FindManifest(game);
        return where != nullptr ? ReadAwardNamesFrom(where->awards, disc)
                                : std::map<uint32_t, std::map<std::string, std::string>>();
    }

    Extraction Extract(std::string_view game, const Disc& disc, const std::vector<uint8_t>& titleIconPng, int parts)
    try
    {
        Extraction result;
        const Manifest* where = FindManifest(game); // the game's art.json
        std::filesystem::path cache = CacheFolder(game), portraits = PortraitFolder(game);
        std::error_code error;
        if ((parts & Pictures) && !cache.empty())
        {
            std::filesystem::create_directories(cache, error);
            // Before 0.4: the cache was <data>/SSA/launcher-cache/<title id>/ for every game.
            for (const auto& entry : ListDirectory(cache, error))
            {
                std::string name = entry.path().filename().string();
                if (entry.is_directory(error) && name.size() == 8 &&
                    std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isxdigit(c); }))
                    std::filesystem::remove_all(entry.path(), error);
            }
            std::filesystem::path manifest = cache / "manifest.ini";
            bool current = ReadVersion(manifest) == CacheVersion;
            if (!titleIconPng.empty())
                SaveBytes(titleIconPng, cache / RoleFile(Role::TitleIcon));
            else if (where != nullptr && !where->titleIcon.empty() && !Exists(cache / RoleFile(Role::TitleIcon)))
            {
                // The SMDH's large icon: 48x48 RGB565 at 0x24C0, in the GPU's tiles.
                std::vector<uint8_t> smdh = ReadAll(disc, where->titleIcon);
                Image icon;
                if (smdh.size() >= 0x36C0 && memcmp(smdh.data(), "SMDH", 4) == 0 &&
                    DecodeCtrTexture(smdh.data() + 0x24C0, 48 * 48 * 2, 3, 48, 48, icon))
                    SavePng(icon, cache / RoleFile(Role::TitleIcon));
            }
            if (where != nullptr &&
                (!current || !Exists(cache / RoleFile(Role::Logo)) || !Exists(cache / RoleFile(Role::Background))))
            {
                Art pictures;
                ReadPictures(*where, disc, pictures.logo, pictures.background);
                if (!pictures.logo.rgba.empty())
                    SavePng(pictures.logo, cache / RoleFile(Role::Logo));
                if (!pictures.background.rgba.empty())
                    SavePng(pictures.background, cache / RoleFile(Role::Background));
                std::ofstream out(manifest, std::ios::trunc);
                out << "# Pictures read from the player's own disc (docs/runtime/host/game_art.md). Local only; "
                       "deleting\n"
                       "# this folder is always safe: the launcher or the game reads them again.\n"
                    << "version=" << CacheVersion << "\ngame=" << game
                    << "\nlogo=" << (pictures.logo.rgba.empty() ? "missing" : "ok")
                    << "\nbackground=" << (pictures.background.rgba.empty() ? "missing" : "ok") << "\n";
            }
            result.logo = Exists(cache / RoleFile(Role::Logo));
            result.background = Exists(cache / RoleFile(Role::Background));
            result.titleIcon = Exists(cache / RoleFile(Role::TitleIcon));
        }
        if ((parts & Portraits) && where != nullptr && !portraits.empty())
        {
            std::filesystem::create_directories(portraits, error);
            result.portraits = ReadPortraits(*where, disc, portraits);
        }
        if ((parts & Artworks) && where != nullptr &&
            (!where->artworks.archive.empty() || !where->artworkMaterials.empty()) && !portraits.empty())
        {
            std::filesystem::path artworks = ArtworkFolder(game);
            std::filesystem::create_directories(artworks, error);
            result.artworks = AlchemyArtworks(*where, disc, artworks);
        }
        if ((parts & Icons) && where != nullptr && !where->icons.empty() && !portraits.empty())
        {
            std::filesystem::path icons = IconFolder(game);
            std::filesystem::create_directories(icons, error);
            result.icons = ReadIcons(*where, disc, icons);
        }
        if ((parts & Hats) && where != nullptr && !where->hatMaterials.empty() && !portraits.empty())
        {
            std::filesystem::path hats = HatFolder(game);
            std::filesystem::create_directories(hats, error);
            result.hats = AlchemyHats(*where, disc, hats);
        }
        if ((parts & Upgrades) && where != nullptr && where->upgrades.IsObject())
        {
            // Read once by each UpgradesVersion: a later Extract keeps the file (delete it to read the disc again).
            std::filesystem::path file = collection::UpgradeFile(game);
            std::error_code exists;
            if (!file.empty() && ReadJson(file)["version"].AsInt() != UpgradesVersion)
            {
                std::filesystem::create_directories(file.parent_path(), error);
                ExtractUpgrades(game, where->upgrades, disc, file);
            }
            result.upgrades = std::filesystem::is_regular_file(file, exists);
        }
        if ((parts & UpgradeIcons) && where != nullptr && where->upgrades.IsObject() && !portraits.empty())
        {
            std::filesystem::path icons = UpgradeIconFolder(game);
            std::filesystem::create_directories(icons, error);
            result.upgradeIcons = UpgradeIconsOf(game, where->upgrades, disc, icons);
        }
        if ((parts & PartNames) && where != nullptr && where->parts.IsObject())
        {
            // Read once, as the upgrades.
            std::filesystem::path file = collection::PartFile(game);
            std::error_code exists;
            if (!file.empty() && !std::filesystem::is_regular_file(file, exists))
            {
                std::filesystem::create_directories(file.parent_path(), error);
                ExtractPartNames(game, where->parts, disc, file);
            }
            result.partNames = std::filesystem::is_regular_file(file, exists);
        }
        if ((parts & LevelNames) && where != nullptr && where->levels.IsObject())
        {
            std::filesystem::path data = datadir::Game(game);
            if (!data.empty())
            {
                std::filesystem::path file = data / "levels.json";
                collection::Json cached;
                std::string text, parseError;
                {
                    std::ifstream in(file, std::ios::binary);
                    text.assign(std::istreambuf_iterator<char>(in), {});
                }
                result.levelNames = collection::Json::Parse(text, cached, parseError) &&
                                    cached["format"].AsInt() == 1 && cached["game"].AsString() == game &&
                                    cached["reader"].AsInt() == LevelNamesVersion && cached["levels"].IsObject();
                if (!result.levelNames)
                {
                    std::filesystem::create_directories(data, error);
                    result.levelNames = ExtractLevelNames(game, where->levels, disc, file);
                }
            }
        }
        return result;
    }
    catch (const std::exception& failure) // a malformed disc: no art, the caller goes on
    {
        fprintf(stderr, "[art] %.*s: art not read (%s)\n", int(game.size()), game.data(), failure.what());
        return {};
    }
}
