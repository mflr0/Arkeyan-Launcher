// The launcher window (Dear ImGui on SDL_Renderer): a sidebar of games, then the Home, Play and Settings pages and the
// launcher's widgets. The collection's pages are in collection_page.cpp; the class is declared in launcher_app.h.
// Every choice is written to launcher.ini, which the game runtime reads (docs/settings.md lists the keys).
#include "launcher/android_package.h"
#include "launcher/ui/launcher_ui.h"
#include "launcher/shortcut.h"
#include "launcher/android_app.h"
#include "launcher/console_file.h"
#include "launcher/env.h"
#include "launcher/game_names.h"
#include "launcher/online/session_launch.h"
#include "launcher/ui/collection_model.h"
#include "shared/collection/progress.h"
#include "shared/collection/save_backup.h"
#include "launcher/ui/text_fit.h"
#include "launcher/install_checklist.h"
#include "shared/art/ctr_disc.h"
#include "shared/art/game_art.h"
#include "shared/art/game_text.h"
#include "launcher/problem_report.h"
#include "launcher/single_instance.h"
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/components/cards.h"
#include "shared/collection/datadir.h"
#include "shared/disc/wiiu_title.h"
#include "shared/disc/wua.h"
#include "shared/embedded_fonts.h"
#include "assets/launcher_assets.h"
#include "launcher/ui/theme/launcher_theme.h"
#include "shared/vfs.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h> // ImGui::FocusItem
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <mutex>
#include <stb_image.h>
#include <stb_image_write.h>
#include <thread>
#include <utility>
#include <vector>

namespace launcher_ui
{

    namespace
    {
        FolderAnswer g_discsFolder; // Home's "Choose your discs"

        // The game page's controller picker: its caption, then the select.
        constexpr float PickerH = ui::type::Caption + ui::space::XS + ui::height::Normal;
        // The game page's main action, beside its gear, in a column `leftW` wide; the picker under it is as wide.
        float ActionWidth(float leftW)
        {
            return std::min(ui::height::MainWidth, leftW - ui::height::MainGear - ui::space::S);
        }

        // The window's words that changed in the polish pass (the rest are still inline, for #4).
        namespace strings
        {
            constexpr const char* ChooseDisc = N_("Choose disc");
            constexpr const char* ChooseFile = N_("Choose file");
            constexpr const char* DiscGone = N_("The disc image isn't there. Choose it again.");
            constexpr const char* LauncherLanguageHint = N_("\"System default\" follows your system.");
            constexpr const char* DataFolderHint = N_("Settings, saves, figures and builds.");
            constexpr const char* GameSettings = N_("Game settings");
            constexpr const char* NoGamepad = N_("No gamepad connected.");
            constexpr const char* OneGamepad = N_("1 gamepad connected: {}.");
            constexpr const char* Gamepads = N_("{} gamepads connected: {}.");
            constexpr const char* PortalTip = N_("Without a real portal, the game uses its virtual one (the Toy Box).");
            constexpr const char* QuitTitle = N_("The game is still installing");
            constexpr const char* QuitText = N_("The install stops and can resume later.");
            constexpr const char* KeepInstalling = N_("Keep installing");
            constexpr const char* QuitWorkTitle = N_("Something is still in progress");
            constexpr const char* QuitWorkText = N_("Quitting stops it.");
            constexpr const char* Quit = N_("Quit");
        }
    }

    // ---- Settings file ------------------------------------------------------------------------------------------

    std::string SettingGet(
        const LauncherConfig& config, std::string_view section, std::string_view key, std::string fallback)
    {
        auto s = config.find(std::string(section));
        if (s == config.end())
            return fallback;
        auto k = s->second.find(std::string(key));
        return k == s->second.end() || k->second.empty() ? fallback : k->second;
    }

    int SettingInt(const LauncherConfig& config, std::string_view section, std::string_view key, int fallback)
    {
        std::string value = SettingGet(config, section, key);
        return value.empty() ? fallback : std::atoi(value.c_str());
    }

    bool ParseBool(std::string_view value)
    {
        std::string lower(value);
        for (char& c : lower)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        return lower == "1" || lower == "true" || lower == "yes" || lower == "on";
    }

    // ---- Files and images --------------------------------------------------------------------------------------

    bool ReadWholeFile(const std::string& path, std::vector<uint8_t>& out)
    {
        std::ifstream file(
            datadir::FromText(path), std::ios::binary | std::ios::ate); // UTF-8: accents in a Windows user name
        if (!file.good())
            return false;
        std::streamoff size = file.tellg();
        if (size <= 0)
            return false;
        out.resize(size_t(size));
        file.seekg(0);
        file.read(reinterpret_cast<char*>(out.data()), size);
        return file.good();
    }

    bool PngFits(std::span<const uint8_t> png, int maxSide)
    {
        int width = 0, height = 0, channels = 0;
        return stbi_info_from_memory(png.data(), int(png.size()), &width, &height, &channels) != 0 &&
               width <= maxSide && height <= maxSide;
    }

    SDL_Texture* LoadPng(SDL_Renderer* renderer, std::span<const uint8_t> png, int maxSide)
    {
        if (maxSide > 0 && !PngFits(png, maxSide))
            return nullptr;
        int width, height, channels;
        stbi_uc* pixels = stbi_load_from_memory(png.data(), int(png.size()), &width, &height, &channels, 4);
        if (pixels == nullptr)
            return nullptr;
        SDL_Texture* texture =
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
        if (texture != nullptr)
        {
            SDL_UpdateTexture(texture, nullptr, pixels, width * 4);
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        }
        stbi_image_free(pixels);
        return texture;
    }

    SDL_Texture* LoadPngFile(SDL_Renderer* renderer, const std::string& path)
    {
        std::vector<uint8_t> png;
        return ReadWholeFile(path, png) ? LoadPng(renderer, png) : nullptr;
    }

    SDL_Texture* LoadRgba(SDL_Renderer* renderer, const std::vector<uint8_t>& rgba, int width, int height)
    {
        SDL_Texture* texture =
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
        if (texture != nullptr)
        {
            SDL_UpdateTexture(texture, nullptr, rgba.data(), width * 4);
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        }
        return texture;
    }

    // The checked game's version is said on its page: a Wii U game's, and any nobody tried.
    bool ShowsVersion(const GameSlot& slot) { return slot.game.platform == GamePlatform::WiiU || slot.check.untested; }

    ImTextureRef Ref(SDL_Texture* texture) { return ImTextureRef(ImTextureID(intptr_t(texture))); }

    // Every dialog takes any game's file: what it holds says which game's page gets it (GiveSource).
    const char* const GameFileTypes = "iso;rvz;wua;xapk;apk;wbfs;wux;wud;pkg;3ds;cci;cxi;cia";

    // A Wii U game or its update: its .wua, or its folder.
    std::string ChooseWiiUDialog(SDL_Window* window, const char* title, const std::string& previous, bool folder)
    {
        const SDL_DialogFileFilter filters[] = { { Tr("Games"), GameFileTypes } };
        const std::vector<std::string> chosen =
            ChooseFiles(window, folder ? SDL_FILEDIALOG_OPENFOLDER : SDL_FILEDIALOG_OPENFILE, title,
                folder ? std::span<const SDL_DialogFileFilter>() : filters, false,
                previous.empty() ? nullptr : previous.c_str());
        return chosen.empty() ? std::string() : chosen.front();
    }

    std::string ChooseIsoDialog(
        SDL_Window* window, const GameInfo& game, const std::string& previous, const char* prompt = nullptr)
    {
#if defined(__ANDROID__)
        // Android's picker filters by MIME type, and has none for these images: every file is offered.
        const SDL_DialogFileFilter filters[] = { { "", "*" } };
#else
        const SDL_DialogFileFilter filters[] = { { Tr("Games"), GameFileTypes } };
#endif
        struct Result
        {
            std::atomic<bool> done{ false };
            std::string path;
        };
        Result result;
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(
            properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, const_cast<SDL_DialogFileFilter*>(filters));
        SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1);
        std::string title = prompt != nullptr ? prompt
                            : (game.platform == GamePlatform::Android || game.platform == GamePlatform::N3DS)
                                ? Tf("Choose your {} file", game.name)
                                : Tf("Choose your {} disc image", game.name);
        SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, title.c_str());
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window);
        if (!previous.empty())
            SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_LOCATION_STRING, previous.c_str());
        SDL_ShowFileDialogWithProperties(
            SDL_FILEDIALOG_OPENFILE,
            [](void* userdata, const char* const* files, int) {
                auto* r = static_cast<Result*>(userdata);
                if (files != nullptr && files[0] != nullptr)
                    r->path = files[0];
                r->done = true;
            },
            &result, properties);
        SDL_DestroyProperties(properties);
        while (!result.done)
        {
            SDL_PumpEvents();
            SDL_Delay(10);
        }
#if defined(__ANDROID__)
        // The picker answers with a document URI; Arkeyan-Builder needs the file's path.
        if (!result.path.empty())
        {
            const std::string path = androidapp::PathFromDocumentUri(result.path);
            if (path.empty())
            {
                SDL_Log("launcher: no path for the picked %s", result.path.c_str());
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, game.name,
                    Tr("Can't open this file from here. Choose it in your device's storage, not in Recent."), window);
            }
            return path;
        }
#endif
        return result.path;
    }

    // The GitHub mark (Primer Octicons "mark-github", MIT), flattened to an outline on a 16x16 grid.
    const ImVec2 GitHubMark[] = { { 8.00f, 0.00f }, { 4.89f, 0.63f }, { 2.34f, 2.34f }, { 0.63f, 4.89f },
        { 0.00f, 8.00f }, { 0.41f, 10.53f }, { 1.54f, 12.73f }, { 3.27f, 14.45f }, { 5.47f, 15.59f }, { 5.72f, 15.59f },
        { 5.89f, 15.51f }, { 5.99f, 15.37f }, { 6.02f, 15.21f }, { 6.02f, 14.99f }, { 6.01f, 14.64f },
        { 6.01f, 14.21f }, { 6.01f, 13.72f }, { 4.76f, 13.79f }, { 3.97f, 13.56f }, { 3.53f, 13.17f },
        { 3.32f, 12.78f }, { 3.20f, 12.53f }, { 3.00f, 12.20f }, { 2.76f, 11.87f }, { 2.50f, 11.65f },
        { 2.29f, 11.51f }, { 2.14f, 11.33f }, { 2.17f, 11.19f }, { 2.49f, 11.12f }, { 2.93f, 11.21f },
        { 3.29f, 11.44f }, { 3.55f, 11.71f }, { 3.72f, 11.94f }, { 4.32f, 12.58f }, { 4.98f, 12.80f },
        { 5.59f, 12.76f }, { 6.05f, 12.60f }, { 6.13f, 12.24f }, { 6.25f, 11.95f }, { 6.39f, 11.71f },
        { 6.56f, 11.53f }, { 5.24f, 11.26f }, { 4.07f, 10.63f }, { 3.24f, 9.46f }, { 2.92f, 7.58f }, { 2.98f, 6.96f },
        { 3.14f, 6.39f }, { 3.40f, 5.88f }, { 3.74f, 5.43f }, { 3.66f, 5.17f }, { 3.58f, 4.71f }, { 3.61f, 4.08f },
        { 3.82f, 3.31f }, { 3.95f, 3.29f }, { 4.35f, 3.33f }, { 5.03f, 3.57f }, { 6.02f, 4.13f }, { 6.51f, 4.01f },
        { 7.01f, 3.93f }, { 7.51f, 3.88f }, { 8.02f, 3.86f }, { 8.53f, 3.88f }, { 9.03f, 3.93f }, { 9.53f, 4.01f },
        { 10.02f, 4.13f }, { 11.01f, 3.56f }, { 11.69f, 3.33f }, { 12.09f, 3.29f }, { 12.22f, 3.31f },
        { 12.43f, 4.08f }, { 12.46f, 4.71f }, { 12.38f, 5.17f }, { 12.30f, 5.43f }, { 12.64f, 5.88f },
        { 12.90f, 6.38f }, { 13.06f, 6.95f }, { 13.12f, 7.58f }, { 12.80f, 9.46f }, { 11.96f, 10.63f },
        { 10.79f, 11.26f }, { 9.47f, 11.53f }, { 9.68f, 11.76f }, { 9.85f, 12.08f }, { 9.97f, 12.50f },
        { 10.01f, 13.01f }, { 10.01f, 13.77f }, { 10.00f, 14.41f }, { 10.00f, 14.90f }, { 10.00f, 15.21f },
        { 10.03f, 15.37f }, { 10.12f, 15.51f }, { 10.30f, 15.59f }, { 10.55f, 15.59f }, { 11.32f, 15.28f },
        { 12.06f, 14.89f }, { 12.75f, 14.44f }, { 13.39f, 13.91f }, { 13.98f, 13.32f }, { 14.50f, 12.67f },
        { 14.94f, 11.97f }, { 15.32f, 11.23f }, { 15.37f, 4.89f }, { 13.66f, 2.34f }, { 11.11f, 0.63f } };

    // The Discord mark, drawn on the same 16x16 grid: the body, then the two eyes as holes (even-odd).
    std::vector<std::vector<ImVec2>> DiscordMark()
    {
        std::vector<std::vector<ImVec2>> contours{ { { 5.3f, 2.0f }, { 6.0f, 3.0f }, { 8.0f, 2.75f }, { 10.0f, 3.0f },
            { 10.7f, 2.0f }, { 12.6f, 2.8f }, { 13.6f, 3.6f }, { 14.6f, 5.6f }, { 15.5f, 8.5f }, { 15.8f, 11.6f },
            { 15.7f, 12.4f }, { 14.4f, 13.4f }, { 12.9f, 14.0f }, { 11.9f, 14.2f }, { 11.2f, 13.1f }, { 10.8f, 12.5f },
            { 9.5f, 12.9f }, { 8.0f, 13.05f }, { 6.5f, 12.9f }, { 5.2f, 12.5f }, { 4.8f, 13.1f }, { 4.1f, 14.2f },
            { 3.1f, 14.0f }, { 1.6f, 13.4f }, { 0.3f, 12.4f }, { 0.2f, 11.6f }, { 0.5f, 8.5f }, { 1.4f, 5.6f },
            { 2.4f, 3.6f }, { 3.4f, 2.8f } } };
        for (float cx : { 5.35f, 10.65f })
        {
            std::vector<ImVec2> eye;
            for (int i = 0; i < 24; i++)
                eye.push_back(
                    { cx + 1.25f * std::cos(i * 6.2831853f / 24), 9.0f + 1.4f * std::sin(i * 6.2831853f / 24) });
            contours.push_back(eye);
        }
        return contours;
    }

    // A mark as a white texture whose alpha is its coverage, rasterised once (even-odd over every contour, 4x4 samples
    // per pixel): ImGui's concave fill can't triangulate these outlines.
    SDL_Texture* CreateMarkTexture(SDL_Renderer* renderer, int size, const std::vector<std::vector<ImVec2>>& contours)
    {
        constexpr int Samples = 4;
        std::vector<uint8_t> rgba(size_t(size) * size * 4, 255);
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                int covered = 0;
                for (int sy = 0; sy < Samples; sy++)
                    for (int sx = 0; sx < Samples; sx++)
                    {
                        float px = (x + (sx + 0.5f) / Samples) * 16 / size,
                              py = (y + (sy + 0.5f) / Samples) * 16 / size;
                        bool inside = false;
                        for (const std::vector<ImVec2>& contour : contours)
                            for (size_t i = 0, j = contour.size() - 1; i < contour.size(); j = i++)
                            {
                                const ImVec2 &a = contour[i], &b = contour[j];
                                if ((a.y > py) != (b.y > py) && px < (b.x - a.x) * (py - a.y) / (b.y - a.y) + a.x)
                                    inside = !inside;
                            }
                        covered += inside;
                    }
                rgba[(size_t(y) * size + x) * 4 + 3] = uint8_t(covered * 255 / (Samples * Samples));
            }
        return LoadRgba(renderer, rgba, size, size);
    }

    SDL_Texture* CreateGitHubMarkTexture(SDL_Renderer* renderer, int size)
    {
        return CreateMarkTexture(renderer, size, { std::vector<ImVec2>(std::begin(GitHubMark), std::end(GitHubMark)) });
    }

    // ---- Disc verification on a worker thread --------------------------------------------------------------------

    void VerifyJob::Start(const std::string& image, const GameInfo& game, const std::filesystem::path& builder,
        const std::string& kitVersion, const std::string& update)
    {
        Join();
        done = false;
        progress = 0;
        {
            std::lock_guard lock(mutex);
            stage = SourceText(game, N_("Opening the disc image"), N_("Checking the file"));
            check = {};
            meta = {};
            assets = {};
        }
        thread = std::thread([this, image, &game, builder, kitVersion, update] {
            auto report = [this](float fraction, std::string_view text) {
                progress = fraction;
                std::lock_guard lock(mutex);
                stage.assign(text);
            };
            GameSourceCheck result = CheckGameSource(image, game, report, update);
            TitleMetadata metadata;
            LauncherAssets::Provider art;
            if (result.status == GameSourceStatus::Ok && game.platform == GamePlatform::Xbox360)
            {
                report(0.96f, Tr("Reading the title and icon"));
                DiscFileSystem disc;
                if (disc.Open(image.c_str()))
                {
                    if (std::vector<uint8_t> xex = disc.ReadAll("default.xex"); !xex.empty())
                    {
                        metadata = ReadTitleMetadata(xex);
                        // The achievements: the list, its texts and pictures, cached once for this default.xex (game_progress.h).
                        if (std::filesystem::path folder = AchievementCacheFolder(game.id);
                            !folder.empty() && !achievements::CacheIsCurrent(folder, result.xexSha256))
                            achievements::WriteCache(folder, result.xexSha256, xex);
                    }
                    // The game's own art and its toys' portraits, decoded from the player's disc into the game's data
                    // folder (never shipped); a second time, only what is missing.
                    report(0.98f, Tr("Reading the game's pictures"));
                    art.Init(game.id);
                    art.ExtractFromDisc(disc, metadata);
                    // Its menu theme, decoded by the kit's Arkeyan-Builder (the launcher has no XMA decoder): once, next to the pictures.
                    gamemusic::Extract(game.id, image, builder, kitVersion);
                }
            }
            if (result.status == GameSourceStatus::Ok &&
                (game.platform == GamePlatform::Wii || game.platform == GamePlatform::WiiU))
            {
                // Its logo, read from its files as an Xbox disc's: before any kit is there.
                report(0.98f, Tr("Reading the game's pictures"));
                DiscFileSystem disc;
                art.Init(game.id);
                if (disc.Open(image.c_str()))
                {
                    art.ExtractFromDisc(disc, metadata);
                    // The achievements its Xbox 360 edition has: their names (game_progress.h).
                    if (const std::filesystem::path folder = AchievementCacheFolder(game.id);
                        game.platform == GamePlatform::WiiU && !folder.empty() &&
                        !achievements::CacheIsCurrent(folder, result.xexSha256))
                    {
                        const art::Disc files = art::ReadFrom(disc);
                        achievements::WriteCache(folder, result.xexSha256,
                            AwardLists(
                                game.id, art::ReadAwardNames(game.id, files), art::ReadLevelNames(game.id, files)));
                    }
                }
                if (game.platform == GamePlatform::WiiU)
                    gamemusic::Extract(game.id, image, builder, kitVersion);
            }
            if (result.status == GameSourceStatus::Ok && game.platform == GamePlatform::N3DS)
            {
                // Its icon, logo and background, read from the dump's own files; the icon is the card's.
                report(0.98f, Tr("Reading the game's pictures"));
                art.Init(game.id);
                disc::CtrTitle title;
                if (std::string error; title.Open(image.c_str(), error))
                {
                    art.ExtractFrom(art::ReadFrom(title));
                    std::ifstream icon(
                        datadir::FromText(art::CachedPath(game.id, art::Role::TitleIcon)), std::ios::binary);
                    metadata.iconPng.assign(std::istreambuf_iterator<char>(icon), std::istreambuf_iterator<char>());
                }
            }
            if (result.status == GameSourceStatus::Ok && game.platform == GamePlatform::Android)
            {
                report(0.98f, Tr("Reading the game's pictures"));
                art.Init(game.id);
                art.ExtractFrom(androidpackage::ReadData(image));
                gamemusic::Extract(game.id, image, builder, kitVersion);
            }
            {
                std::lock_guard lock(mutex);
                check = std::move(result);
                meta = std::move(metadata);
                assets = std::move(art);
            }
            progress = 1;
            done = true;
        });
    }

    void VerifyJob::StartScenes(const std::string& image, const std::string& game)
    {
        StopScenes();
        if (art::ScenesRead(game))
            return;
        stopScenes = false;
        scenes = std::thread([this, image, game] {
            if (IsCtrGame(game))
            {
                disc::CtrTitle title;
                if (std::string error; title.Open(image.c_str(), error))
                    art::ExtractScenes(game, art::ReadFrom(title), &stopScenes);
                return;
            }
            DiscFileSystem disc;
            if (disc.Open(image.c_str()))
                art::ExtractScenes(game, art::ReadFrom(disc), &stopScenes);
        });
    }

    // ---- Setup ---------------------------------------------------------------------------------------------------

    bool App::LoadFonts()
    {
        std::vector<std::string> directories;
        if (const char* directory = LauncherEnv("ARKEYAN_LAUNCHER_FONT_DIR"))
            directories.emplace_back(directory);
        if (const char* base = SDL_GetBasePath())
        {
            directories.emplace_back(std::string(base) + "fonts");
            directories.emplace_back(std::string(base) + "../Resources/fonts");
        }
        bool found = false;
        for (const std::string& directory : directories)
            if (ReadWholeFile(directory + "/Outfit-Regular.ttf", m_fontData[0]) &&
                ReadWholeFile(directory + "/Bungee-Regular.ttf", m_fontData[1]) &&
                ReadWholeFile(directory + "/Outfit-SemiBold.ttf", m_fontData[2]))
            {
                found = true;
                break;
            }
        if (!found)
        {
            m_fontData[0].assign(g_embeddedOutfit, g_embeddedOutfit + g_embeddedOutfitSize);
            m_fontData[1].assign(g_embeddedBungee, g_embeddedBungee + g_embeddedBungeeSize);
            m_fontData[2].assign(g_embeddedOutfitBold, g_embeddedOutfitBold + g_embeddedOutfitBoldSize);
        }

        ImGuiIO& io = ImGui::GetIO();
        ImFontConfig config;
        config.FontDataOwnedByAtlas = false; // the vectors outlive the atlas
        // Glyphs are rasterized at the screen's density (DisplayFramebufferScale), so no extra oversampling: crisper stems.
        config.OversampleH = config.OversampleV = 1;
        config.PixelSnapH = true;
        m_textFont = io.Fonts->AddFontFromMemoryTTF(m_fontData[0].data(), int(m_fontData[0].size()), TextSize, &config);
        m_boldFont = io.Fonts->AddFontFromMemoryTTF(m_fontData[2].data(), int(m_fontData[2].size()), TextSize, &config);
        m_titleFont =
            io.Fonts->AddFontFromMemoryTTF(m_fontData[1].data(), int(m_fontData[1].size()), TitleSize, &config);
        m_monoFont = io.Fonts->AddFontDefaultVector(); // logs: Dear ImGui's own monospace font
        // The icons (Lucide, ui::DrawIcon): always the built-in subset.
        ImFont* icons = io.Fonts->AddFontFromMemoryTTF(
            const_cast<unsigned char*>(g_embeddedLucide), int(g_embeddedLucideSize), TextSize, &config);
        ui::Ctx().fonts = { m_textFont, m_boldFont, m_titleFont, m_monoFont, icons }; // the components' text styles
        return m_textFont != nullptr && m_boldFont != nullptr && m_titleFont != nullptr && m_monoFont != nullptr &&
               icons != nullptr;
    }

    bool App::Init()
    {
        // The Xbox portals look like Xbox pads: SDL's gamepad code would claim them through libusb (the portal test then
        // says "cannot claim interface", and the game cannot reach the portal) and list them as a gamepad (#82).
        for (const char* hint : { SDL_HINT_HIDAPI_IGNORE_DEVICES, SDL_HINT_JOYSTICK_BLACKLIST_DEVICES })
            SDL_SetHint(hint, "0x1430/0x1f17,0x1430/0x09aa,0x1430/0x09ab,0x24c6/0xfa00");
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            return false;
        // The offscreen driver (screenshot test) has no GPU: no graphics context for the window, software drawing.
        const char* driver = SDL_GetCurrentVideoDriver();
        bool offscreen =
            driver != nullptr && (std::string_view(driver) == "offscreen" || std::string_view(driver) == "dummy");
        // A test window's pad is its script's: a real pad's state, polled every frame, would undo the script's presses.
        if (!offscreen && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            return false;
        SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
        if (ParseBool(SettingGet(m_config, "launcher", "fullscreen")))
            flags |= SDL_WINDOW_FULLSCREEN;
#ifdef __ANDROID__ // always: a window there keeps the system bars over the launcher
        flags |= SDL_WINDOW_FULLSCREEN;
#endif
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, LauncherWindowTitle().c_str());
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, int(WindowW));
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, int(WindowH));
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, Sint64(flags));
        if (offscreen)
            SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, true);
        m_window = SDL_CreateWindowWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (m_window == nullptr)
            return false;
        // The window's icon (taskbar, Alt-Tab, the Dock).
        {
            int iw, ih, channels;
            if (stbi_uc* pixels =
                    stbi_load_from_memory(g_embeddedIcon, int(g_embeddedIconSize), &iw, &ih, &channels, 4))
            {
                if (SDL_Surface* icon = SDL_CreateSurfaceFrom(iw, ih, SDL_PIXELFORMAT_RGBA32, pixels, iw * 4))
                {
                    SDL_SetWindowIcon(m_window, icon);
                    SDL_DestroySurface(icon);
                }
                stbi_image_free(pixels);
            }
        }
        // Sized once the window knows its display's scale, then shown.
        UpdateUiScale(true);
        if (ToyboxWindow())
            PlaceToyboxWindow();
        SDL_ShowWindow(m_window);
        m_renderer = SDL_CreateRenderer(m_window, offscreen ? SDL_SOFTWARE_RENDERER : nullptr);
        if (m_renderer == nullptr)
            m_renderer = SDL_CreateRenderer(m_window, SDL_SOFTWARE_RENDERER);
        if (m_renderer == nullptr)
            return false;
        SDL_SetRenderVSync(m_renderer, 1);

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigDebugHighlightIdConflicts = false;
#ifdef NDEBUG
        io.ConfigErrorRecoveryEnableTooltip = false; // a player never sees Dear ImGui's own panel
#endif
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        Apply(ImGui::GetStyle());
        if (!LoadFonts())
            return false;
        ImGui_ImplSDL3_InitForSDLRenderer(m_window, m_renderer);
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0); // Frame feeds every pad's keys
        ImGui_ImplSDLRenderer3_Init(m_renderer);

        SDL_srand(7);
        for (int i = 0; i < 140; i++)
            m_stars.push_back(ImVec4(SDL_randf(), SDL_randf(), 0.6f + 1.4f * SDL_randf(), 6.28f * SDL_randf()));

        if (const char* shots = LauncherEnv("ARKEYAN_LAUNCHER_SHOTS"))
        {
            m_shots = shots;
            std::error_code error;
            std::filesystem::create_directories(m_shots, error);
            if (const char* drop = LauncherEnv("ARKEYAN_LAUNCHER_TEST_DROP"))
                m_testDrop = drop;
            m_testInstall = LauncherEnv("ARKEYAN_LAUNCHER_TEST_INSTALL") != nullptr;
            m_testReal = m_testInstall && std::string_view(LauncherEnv("ARKEYAN_LAUNCHER_TEST_INSTALL")) == "real";
            m_testUpdate = LauncherEnv("ARKEYAN_LAUNCHER_TEST_UPDATE") != nullptr;
            m_testCollection = LauncherEnv("ARKEYAN_LAUNCHER_TEST_COLLECTION") != nullptr;
            m_testNav = LauncherEnv("ARKEYAN_LAUNCHER_TEST_NAV") != nullptr;
            m_testPhone = LauncherEnv("ARKEYAN_LAUNCHER_TEST_PHONE") != nullptr;
            m_testSwitch = LauncherEnv("ARKEYAN_LAUNCHER_TEST_SWITCH") != nullptr;
            if (const char* hide = LauncherEnv("ARKEYAN_LAUNCHER_TEST_HIDE"))
                m_testHide = hide;
            if (const char* game = LauncherEnv("ARKEYAN_LAUNCHER_TEST_EXPERIMENTAL"))
                m_testExperimentalGame = std::string_view(game) == "1" ? "superchargers" : game;
            else if (LauncherEnv("ARKEYAN_LAUNCHER_TEST_TRAPTEAM") != nullptr)
                m_testExperimentalGame = "trapteam";
            m_testExperimental = !m_testExperimentalGame.empty();
            m_testProfiles = LauncherEnv("ARKEYAN_LAUNCHER_TEST_PROFILES") != nullptr;
            m_testSidebar = LauncherEnv("ARKEYAN_LAUNCHER_TEST_SIDEBAR") != nullptr;
            if (const char* kit = LauncherEnv("ARKEYAN_LAUNCHER_TEST_KIT"))
                m_testKit = kit;
            m_testCopy = LauncherEnv("ARKEYAN_LAUNCHER_TEST_COPY") != nullptr;
            m_testSeatX = LauncherEnv("ARKEYAN_LAUNCHER_TEST_SEATX") != nullptr;
            m_testButtons = LauncherEnv("ARKEYAN_LAUNCHER_TEST_BUTTONS") != nullptr;
            m_testUninstall = LauncherEnv("ARKEYAN_LAUNCHER_TEST_UNINSTALL") != nullptr;
            m_testLogo = LauncherEnv("ARKEYAN_LAUNCHER_TEST_LOGO") != nullptr;
            m_testHdTex = LauncherEnv("ARKEYAN_LAUNCHER_TEST_HDTEX") != nullptr;
            m_testLanguages = LauncherEnv("ARKEYAN_LAUNCHER_TEST_LANGUAGES") != nullptr;
            m_testKeys = LauncherEnv("ARKEYAN_LAUNCHER_TEST_KEYS") != nullptr;
            if (const char* game = LauncherEnv("ARKEYAN_LAUNCHER_TEST_GAMETABS"))
                m_testGameTabs = game;
            if (const char* screens = LauncherEnv("ARKEYAN_LAUNCHER_TEST_SCREENS"))
                m_testScreens = std::string_view(screens) == "portal"   ? 4
                                : std::string_view(screens) == "issues" ? 3
                                : std::string_view(screens) == "pad"    ? 2
                                                                        : 1;
            const char* input = LauncherEnv("ARKEYAN_LAUNCHER_TEST_INPUT");
            m_testPadInput = m_testScreens == 2 || (input != nullptr && std::string_view(input) == "pad");
            m_testGallery = LauncherEnv("ARKEYAN_LAUNCHER_TEST_GALLERY") != nullptr;
            m_testPad = LauncherEnv("ARKEYAN_LAUNCHER_TEST_PAD") != nullptr;
            m_testAchievements = LauncherEnv("ARKEYAN_LAUNCHER_TEST_ACHIEVEMENTS") != nullptr;
            m_testChests = LauncherEnv("ARKEYAN_LAUNCHER_TEST_CHESTS") != nullptr;
            m_testRunning = LauncherEnv("ARKEYAN_LAUNCHER_TEST_RUNNING") != nullptr;
            m_testHero = LauncherEnv("ARKEYAN_LAUNCHER_TEST_HERO") != nullptr;
            m_testPadWalk = LauncherEnv("ARKEYAN_LAUNCHER_TEST_PADWALK") != nullptr;
            if (m_testPadWalk)
            {
                m_testPadInput = true;
                m_testFocusView = 0; // the first view is the launcher as it opens: the focus in the sidebar
            }
        }
        RefreshGamepads("at start");
        m_github = CreateGitHubMarkTexture(m_renderer, 128);
        m_discord = CreateMarkTexture(m_renderer, 128, DiscordMark());
        if (!ToyboxWindow()) // the window shows what the game reads, from the game itself
        {
            m_portal.Start();
            if (m_shots
                    .empty()) // what older launchers and games started without this one left (not in screenshot runs)
                CleanGameLogsInBackground(datadir::FromText(m_configPath));
        }
        return true;
    }

    namespace
    {
        std::vector<std::string> GameIds()
        {
            std::vector<std::string> ids;
            for (const GameInfo& each : g_games)
                ids.emplace_back(each.id);
            return ids;
        }
    }

    App::App(
        const GameInfo& game, const std::string& configPath, LauncherConfig& config, const LauncherOptions& options)
        : m_configPath(configPath), m_config(config), m_session(GameIds(), [](const std::string& id) {
              if (savebackup::GameRunning(FoldersOf(id).saves))
                  return true;
              std::ifstream destination(LauncherDataFolder() / "online" / "destination.txt");
              std::string path, game;
              std::getline(destination, path);
              std::getline(destination, game);
              return game == id && savebackup::GameRunning(LauncherDataFolder() / "online" / "session" / "saves");
          })
    {
        LoadProfiles(); // before anything reads the settings: the active profile's keys and languages
        m_s = &SlotFor(FindEnabledGame(game.id, config) != nullptr ? game : *DefaultGame(config));
        RememberEdition(m_s->game);
        SetActiveGame(m_s->game.id);
        m_autoPlay = options.play;
        m_quitAfterPlay = options.play && ManagedByRecompLauncher();
        m_startGames = options.startGames;
        m_requests = options.requests;
        m_toybox = options.toybox;
        if (!m_toybox.empty())
            m_page = Page::Collection; // the Toy Box window: that page alone (toybox_window.cpp)
        if (options.openGame)
            m_page = Page::Play; // a shortcut opens on the game, not on the launcher's menu
        for (const GameInfo& each : g_games)
        {
            if (FindEnabledGame(each.id, m_config) == nullptr)
                continue;
            SeedGameVideo(m_config, each.id); // each game starts from the video settings the player already had
        }
        UpdateLanguage();
        RecoverOnline();
        MigrateInput(m_config); // and the keys of an older launcher become the global layout
    }

    // The slot of `game`, made the first time it is asked for.
    GameSlot& App::SlotFor(const GameInfo& game)
    {
        for (auto& slot : m_slots)
            if (&slot->game == &game)
                return *slot;
        m_slots.push_back(std::make_unique<GameSlot>(game, *this));
        m_slots.back()->collection->SelectGame(game.id);
        // Before its turn in the start-up checks the game reads as it will: a remembered disc is still to check, none is "Needs your disc".
        GameSourcePick pick = PickGameSource(game, SettingGet(m_config, game.id, "iso"));
        m_slots.back()->copy = pick.copy;
        m_slots.back()->discQueued = !pick.path.empty();
        return *m_slots.back();
    }

    // The sidebar's switch. Nothing closes: the pages now draw this game's state. Its disc check starts on the first
    // visit and runs in the background; a game seen before is shown as it was left.
    void App::SelectGame(const GameInfo& game)
    {
        m_launchPending = false;
        if (FindEnabledGame(game.id, m_config) == nullptr)
            return;
        CancelCaptures(); // a key waited for belongs to the game shown
        m_s = &SlotFor(game);
        SeedGameVideo(m_config, game.id);
        SetActiveGame(game.id);
        RememberEdition(game);
        Set("launcher", "game", game.id);
        if (!m_s->started)
        {
            m_s->started = true;
            StartGameDisc();
        }
        m_s->saveBackupsLoaded = false;
        m_busyFrames = 2;
    }

    // The game's one entry opens that edition from now on.
    void App::RememberEdition(const GameInfo& game)
    {
        if (const auto editions = Editions(game, m_config); editions.size() > 1)
            m_config[editions.front()->id]["edition"] = game.id;
    }

    bool App::AnyInstalling() const
    {
        for (const auto& slot : m_slots)
            if (Installing(*slot))
                return true;
        return false;
    }

    // Every tools download works in the same folder (DownloadKit): one at a time.
    bool App::KitDownloadBusy(const GameSlot& self) const
    {
        if (m_kitRepair.Running())
            return true;
        for (const auto& slot : m_slots)
            if (slot.get() != &self && slot->kitDownload.Running())
                return true;
        return false;
    }

    bool App::KitInUseFirst()
    {
        if (AnyInstalling())
            Toast(Tr("Wait for the installation to finish"), ui::ToastKind::Error);
        else if (AnyHdTextures())
            Toast(Tr("Wait for the HD textures to finish"), ui::ToastKind::Error);
        else if (AnyLanguagesJob())
            Toast(Tr("Wait for the languages to finish"), ui::ToastKind::Error);
        else
            return false;
        return true;
    }

    bool App::KitChangingFirst()
    {
        const UpdateManager::State update = m_updates.Snapshot(); // a downgrade removes the newer kits
        if (m_kitRepair.Running())
            Toast(Tr("Wait for the game tools to be repaired"), ui::ToastKind::Error);
        else if (m_updates.Busy() && update.downgrade && update.phase != UpdateManager::Phase::Checking)
            Toast(Tr("Wait for Arkeyan Launcher's update to finish"), ui::ToastKind::Error);
        else
            return false;
        return true;
    }

    bool App::AnyVerifying() const
    {
        for (const auto& slot : m_slots)
            if (slot->disc == DiscState::Verifying)
                return true;
        return false;
    }

    // Every opened game's jobs go on while another is shown: each is polled with its own slot (and its game's folders)
    // in place, then the shown one comes back.
    void App::CheckQueuedDiscs()
    {
        // One check at a time: the next starts when no disc is being read (the shown game's first).
        if (m_discQueue.empty() || AnyVerifying())
            return;
        const GameInfo* game = FindGame(m_discQueue.front());
        m_discQueue.erase(m_discQueue.begin());
        if (game == nullptr || FindEnabledGame(game->id, m_config) == nullptr)
            return;
        GameSlot& slot = SlotFor(*game);
        if (slot.started)
            return;
        GameSlot* shown = m_s;
        m_s = &slot;
        SetActiveGame(game->id);
        slot.started = true;
        StartGameDisc();
        m_s = shown;
        SetActiveGame(m_s->game.id);
    }

    void App::PollSlots()
    {
        GameSlot* shown = m_s;
        bool checked = false;
        for (auto& slot : m_slots)
        {
            m_s = slot.get();
            SetActiveGame(m_s->game.id);
            if (m_s->disc == DiscState::Verifying && m_s->verify.done)
            {
                FinishVerify();
                checked = checked || m_s == shown;
            }
            if (m_s->copyJob.Done())
                FinishCopy();
            if (m_s->discCheck.Done())
                FinishDiscCheck();
            if (m_s->portableJob.Done())
                FinishPortableExport();
            FinishHdTextures();
            FinishLanguages();
            FinishEditionFile();
            PollInstall();
        }
        m_s = shown;
        SetActiveGame(m_s->game.id);
        RunDiscChecks();
        // Another game's file, or another edition's: the window goes to the one it holds without asking.
        if (checked && m_s->disc == DiscState::Failed && m_s->check.status == GameSourceStatus::WrongGame)
            UseDiscForOtherGame();
        // A disc given on Home names no game: the one it holds is taken without asking.
        if (!m_homeDisc.empty())
        {
            if (m_s->discPath != m_homeDisc)
                m_homeDisc.clear(); // the player went on to something else
            else if (m_s->disc != DiscState::Verifying)
            {
                const std::string given = m_homeDisc;
                m_homeDisc.clear();
                if (m_s->disc == DiscState::Failed && m_s->check.status == GameSourceStatus::WrongGame &&
                    FindEnabledGame(m_s->check.otherGame, m_config) != nullptr)
                    UseDiscForOtherGame();
                else if (m_s->disc == DiscState::Failed)
                {
                    // The player never chose this game for that file: it goes back to the disc it had. With none, its page
                    // stays on an edition it can't use: why, and how to ask for it.
                    const bool edition = m_s->check.status == GameSourceStatus::WrongVersion;
                    const std::string iso = SettingGet(m_config, m_s->game.id, "iso");
                    if (!edition || !PickGameSource(m_s->game, iso).path.empty())
                    {
                        Toast(edition ? m_s->check.message : Tr("That file is not a disc the launcher can use"),
                            ui::ToastKind::Error);
                        if (iso != given)
                            StartGameDisc();
                    }
                }
            }
        }
    }

    void App::Shutdown()
    {
        m_online.router.Close();
        for (auto*& picture : m_online.pictures)
        {
            if (picture)
                SDL_DestroyTexture(picture);
            picture = nullptr;
        }
        m_portal.Stop();
        for (auto& slot : m_slots)
        {
            slot->verify.Join();
            slot->verify.StopScenes();
        }
        if (ImGui::GetCurrentContext() != nullptr)
        {
            ImGui_ImplSDLRenderer3_Shutdown();
            ImGui_ImplSDL3_Shutdown();
            ImGui::DestroyContext();
        }
        for (SDL_Gamepad* pad : m_openPads)
            SDL_CloseGamepad(pad);
        m_openPads.clear();
        for (auto& slot : m_slots)
        {
            slot->collection->ClearIcons();
            if (slot->icon != nullptr)
                SDL_DestroyTexture(slot->icon);
            slot->icon = nullptr;
            slot->logo.Destroy();
        }
        for (auto& [key, art] : m_cachedArt)
            art.Destroy();
        m_cachedArt.clear();
        if (m_github != nullptr)
            SDL_DestroyTexture(m_github);
        m_github = nullptr;
        if (m_discord != nullptr)
            SDL_DestroyTexture(m_discord);
        m_discord = nullptr;
        if (m_renderer != nullptr)
            SDL_DestroyRenderer(m_renderer);
        if (m_window != nullptr)
            SDL_DestroyWindow(m_window);
        m_renderer = nullptr;
        m_window = nullptr;
    }

    std::string App::Run()
    {
        if (ToyboxWindow() && OnlineSessionRunning())
            return {};
        if (!Init())
        {
            fprintf(stderr, "launcher: cannot open the window: %s\n", SDL_GetError());
            return {};
        }
        if (ToyboxWindow())
        {
            StartToyboxLink();
            while (m_running)
            {
                SDL_Event event;
                if (int wait = IdleWait(); wait > 0 && SDL_WaitEventTimeout(&event, std::min(wait, 100)))
                    HandleEvent(event);
                while (SDL_PollEvent(&event))
                    HandleEvent(event);
                PollToyboxLink();
                RunToyboxScript();
                Frame();
                TestScript();
            }
            SaveToyboxPlace();
            return {};
        }
        if (m_shots.empty())
        {
            m_s->started = true;
            StartGameDisc();
            for (const GameInfo& each : g_games)
                if (FindEnabledGame(each.id, m_config) != nullptr && &each != &m_s->game)
                    m_discQueue.push_back(each.id);
        }
        if (m_shots.empty() && LauncherEnv("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK") == nullptr)
        {
            CleanupOldUpdate(LauncherSelf()); // the .old a previous update left
            // At every start (the launcher's release and the games' versions), if the player left it on; offline it is silent.
            if (ParseBool(SettingGet(m_config, "update", "auto_check", "1")))
                StartUpdateCheck(false);
        }
        StartIntegrityCheck(); // the kit and the installed games, on a thread: the window is not kept waiting
        while (m_running)
        {
            SDL_Event event;
            // Nothing moves on screen: sleep until an input comes, or the wait ends (jobs, the portal and the collection
            // are polled then). The launcher doesn't redraw at the display's rate for nothing.
            if (int wait = IdleWait(); wait > 0 && SDL_WaitEventTimeout(&event, wait))
                HandleEvent(event);
            while (SDL_PollEvent(&event))
                HandleEvent(event);
            PollSlots();
            PollGame();
            PollOnline();
            PollToyboxWindow();
            CheckQueuedDiscs();
            if (const std::string folder = g_discsFolder.Take(); !folder.empty())
                m_discScan.Start(folder);
            if (std::optional<std::vector<FoundDisc>> found = m_discScan.Take())
                ApplyDiscScan(*found);
            PollUpdateAll();
            PollUpdates();
            PollIntegrity();
            PollGamesMove();
            PollRequests();
            AutoPlay();
            Frame();
            TestScript();
        }
        return m_s->chosen;
    }

    // ---- Events and actions --------------------------------------------------------------------------------------

    int App::VisibilityWait(int requested, SDL_WindowFlags flags)
    {
        // Jobs still get polled, but unseen motion must not keep the render loop awake.
        if (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN))
            return std::max(requested, 500);
        if (!(flags & SDL_WINDOW_INPUT_FOCUS))
            return std::max(requested, 250);
        return requested;
    }

    int App::IdleWait()
    {
        if (!m_shots.empty()) // the screenshot test runs flat out
            return 0;
        const int wait = VisibilityWait(ContentWait(), SDL_GetWindowFlags(m_window));
        // A room times its pings by the polls of both windows: an idle window's sleep would count as network delay
        // and raise the input delay, so the loop stays awake while a room is open, focused or not.
        const auto state = m_online.lobby.Get().state;
        const bool room =
            !m_online.launched && (state == online::State::Connecting || state == online::State::Greeting ||
                                      state == online::State::Waiting || state == online::State::InRoom);
        return room ? std::min(wait, RoomWaitMs) : wait;
    }

    int App::ContentWait()
    {
        if (m_busyFrames > 0)
        {
            m_busyFrames--;
            return 0;
        }
        // Something moves: a check, an install's spinner, an update's bar, a held button, a text cursor, a drag, a component's
        // own motion (a spinner, a sliding toggle).
        if (AnyVerifying() || AnyInstalling() || AnyHdTextures() || AnyLanguagesJob() || m_updates.Busy() ||
            m_gamesMove.Running() || ImGui::IsAnyItemActive() || ui::Ctx().animating)
            return 0;
        // ImGui takes one move or button change of its input queue a frame (taps stay clicks): draw until it is empty.
        if (!ImGui::GetCurrentContext()->InputEventsQueue.empty())
            return 0;
        // A pad button or stick held sends no more events: ImGui repeats its move (a list scrolling) only while frames come.
        for (int key = ImGuiKey_GamepadStart; key <= ImGuiKey_GamepadRStickDown; key++)
            if (ImGui::IsKeyDown(ImGuiKey(key)))
                return 0;
        if (m_page == Page::Play && m_logoDropAt != 0 &&
            SDL_GetTicks() < m_logoDropAt + uint64_t(LogoDropMs) + 20) // the logo is falling
            return 0;
        constexpr int Idle = 500;
        int wait = Idle;
        uint64_t now = SDL_GetTicks();
        if (int toast = m_toasts.NextWakeMs(now); toast >= 0) // wake to take it down
            wait = std::min(wait, toast);
        // The night sky's stars twinkle, at 30 fps, while the window is seen.
        bool seen = !(SDL_GetWindowFlags(m_window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN));
        if (seen && m_page == Page::Play &&
            CachedArt(m_s->game.id, LauncherAssets::Role::HeroBackground, BackdropArtW) == nullptr)
            wait = std::min(wait, 33);
        return wait;
    }

    void App::HandleEvent(const SDL_Event& event)
    {
        if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && event.key.key == SDLK_AC_BACK)
        {
            // Android's Back (the button or the gesture) is Escape: one step back, or a dialog closed.
            SDL_Event escape = event;
            escape.key.key = SDLK_ESCAPE;
            escape.key.scancode = SDL_SCANCODE_ESCAPE;
            HandleEvent(escape);
            return;
        }
        m_busyFrames = 3;
        if (CaptureToyboxPad(event))
            return;
        // A Toy Box key, then a mouse binding, being captured: the next key press, or the next click or wheel tick (after the
        // click that started the wait is released; Escape cancels).
        if (m_toyboxCapturing != nullptr && event.type == SDL_EVENT_KEY_DOWN)
        {
            if (event.key.key != SDLK_ESCAPE)
                Set("input", m_toyboxCapturing->line, CapturedKeyName(event.key.scancode));
            m_toyboxCapturing = nullptr;
            return;
        }
        if (m_mouseCapturing != nullptr)
        {
            std::string name;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            {
                m_mouseCapturing = nullptr;
                return;
            }
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && !m_mouseArmed)
                m_mouseArmed = true;
            else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && m_mouseArmed)
                name = CapturedMouseName(event.button.button);
            else if (event.type == SDL_EVENT_MOUSE_WHEEL && m_mouseArmed)
                name = CapturedWheelName(event.wheel.y);
            if (!name.empty())
            {
                SetGameMouseButton(m_config, m_mouseCaptureGame, *m_mouseCapturing, name);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                m_mouseCapturing = nullptr;
                return;
            }
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
                event.type == SDL_EVENT_MOUSE_WHEEL)
                return; // the waiting row keeps the mouse for itself
        }
        // A key binding being captured takes the next key press for itself.
        if (m_capturing != nullptr && event.type == SDL_EVENT_KEY_DOWN)
        {
            if (event.key.key != SDLK_ESCAPE)
            {
                const std::string name =
                    CapturedKeyName(event.key.scancode); // the key's place: the game reads a scancode
                if (m_captureGame.empty())
                    SetGlobalKey(m_config, *m_capturing, name);
                else
                    SetGameKey(m_config, m_captureGame, *m_capturing, name);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
            m_capturing = nullptr;
            return;
        }
        if (event.type == SDL_EVENT_KEY_DOWN && (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0 &&
            (event.key.key == SDLK_EQUALS || event.key.key == SDLK_PLUS || event.key.key == SDLK_KP_PLUS ||
                event.key.key == SDLK_MINUS || event.key.key == SDLK_KP_MINUS || event.key.key == SDLK_0 ||
                event.key.key == SDLK_KP_0))
        {
            // Ctrl (Cmd) + and - zoom the launcher, 0 goes back to the display's scale; remembered as [launcher] ui_scale.
            bool reset = event.key.key == SDLK_0 || event.key.key == SDLK_KP_0;
            bool bigger = event.key.key == SDLK_EQUALS || event.key.key == SDLK_PLUS || event.key.key == SDLK_KP_PLUS;
            float scale =
                std::clamp(std::round((m_uiScale + (bigger ? 0.25f : -0.25f)) * 4) / 4, MinUiScale, MaxUiScale);
            Set("launcher", "ui_scale", reset ? "auto" : fmt::format("{:g}", scale));
            UpdateUiScale(false);
            Toast(reset ? Tr("Zoom: automatic") : Tf("Zoom: {:g}%", m_uiScale * 100));
            return;
        }
        // A finger dragged up or down on a touch screen scrolls the page under it, as on a phone. SDL turns a tap into a
        // click; past a few points of drag, the press is let go away from the item (no click when the finger lifts) and
        // the drag becomes wheel steps. Only direct touch screens: a Mac's trackpad sends finger events too.
        if (event.type == SDL_EVENT_FINGER_DOWN &&
            SDL_GetTouchDeviceType(event.tfinger.touchID) == SDL_TOUCH_DEVICE_DIRECT && m_touchFinger == 0)
        {
            m_touchFinger = event.tfinger.fingerID;
            m_touchDrag = 0;
            m_touchScrolling = false;
        }
        else if ((event.type == SDL_EVENT_FINGER_UP || event.type == SDL_EVENT_FINGER_CANCELED) &&
                 event.tfinger.fingerID == m_touchFinger)
            m_touchFinger = 0;
        else if (event.type == SDL_EVENT_FINGER_MOTION && event.tfinger.fingerID == m_touchFinger && m_touchFinger != 0)
        {
            int w = 0, h = 0;
            SDL_GetWindowSize(m_window, &w, &h);
            ImGuiIO& io = ImGui::GetIO();
            float dy = event.tfinger.dy * float(h) / m_uiScale;
            if (!m_touchScrolling && std::abs(m_touchDrag += dy) > 2 * io.MouseDragThreshold)
            {
                m_touchScrolling = true;
                dy = m_touchDrag;
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                io.AddMousePosEvent(event.tfinger.x * float(w) / m_uiScale, event.tfinger.y * float(h) / m_uiScale);
            }
            if (m_touchScrolling)
            {
                // A wheel step scrolls 5 lines of the window's text (ImGui::UpdateMouseWheel): the page follows the finger.
                const ImGuiWindow* under = ImGui::GetCurrentContext()->HoveredWindow;
                io.AddMouseWheelEvent(
                    0, dy / (5 * (under != nullptr ? under->FontRefSize : ImGui::GetStyle().FontSizeBase)));
            }
        }
        else if (m_touchScrolling && event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.which == SDL_TOUCH_MOUSEID)
            return; // let go already
        else if (m_touchScrolling && m_touchFinger != 0 && event.type == SDL_EVENT_MOUSE_MOTION &&
                 event.motion.which == SDL_TOUCH_MOUSEID)
            return; // the page stays under where the drag began: ImGui sums the wheel steps of a frame only without moves
        // ImGui works in the launcher's points: the window's coordinates divided by the UI scale.
        SDL_Event scaled = event;
        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            scaled.motion.x /= m_uiScale;
            scaled.motion.y /= m_uiScale;
        }
        ImGui_ImplSDL3_ProcessEvent(&scaled);
        // The focus ring is the keyboard's and the pad's: the pointer moving, pressing or scrolling hides it (ImGui shows it
        // again on the next key or button that moves the focus).
        if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
            event.type == SDL_EVENT_MOUSE_WHEEL)
            ImGui::SetNavCursorVisible(false);
        switch (event.type)
        {
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: UpdateUiScale(false); break;
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            // Cmd+Q, Alt+F4, the window's close: during an install, ask first (it would stop the build).
            RequestQuit();
            break;
        case SDL_EVENT_DROP_BEGIN:
        case SDL_EVENT_DROP_POSITION: m_dragOver = true; break;
        case SDL_EVENT_DROP_COMPLETE: m_dragOver = false; break;
        case SDL_EVENT_DROP_FILE:
            m_dragOver = false;
            // Figure dumps (or, on the collection page, folders of them) join the collection.
            if (event.drop.data != nullptr &&
                (collection::IsDumpName(datadir::Text(datadir::FromText(event.drop.data).filename())) ||
                    (m_page == Page::Collection &&
                        std::filesystem::is_directory(datadir::FromText(event.drop.data)))) &&
                m_s->collection->Drop(event.drop.data))
                GoTo(Page::Collection);
            else if (event.drop.data != nullptr && Installing())
                Toast(Tr("Wait for the installation to finish"));
            else if (event.drop.data != nullptr && !RefuseConsoleFile(event.drop.data))
            {
                const bool home = m_page == Page::Home;
                CloseOnlineForDisc();
                CancelCaptures();
                m_page = Page::Play;
                GiveSource(event.drop.data);
                m_homeDisc = home ? m_s->discPath : "";
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            m_lastPadType = SDL_GetGamepadTypeForID(event.gdevice.which);
            RefreshGamepads("one added");
            break;
        case SDL_EVENT_GAMEPAD_REMOVED: RefreshGamepads("one removed"); break;
        }
    }

    // The UI scale: [launcher] ui_scale when it is a number, else the display's scale beyond its pixel density (Windows'
    // 150 %, 200 %...; 1 on a Mac, whose window units are already points). `resize` sizes the window for it, within the
    // display's usable area.
    void App::UpdateUiScale(bool resize)
    {
        float scale = std::strtof(SettingGet(m_config, "launcher", "ui_scale", "auto").c_str(), nullptr);
        if (!std::isfinite(scale) || scale <= 0) // "auto", or nonsense such as nan
        {
            float density = SDL_GetWindowPixelDensity(m_window), display = SDL_GetWindowDisplayScale(m_window);
            scale = density > 0 && display > 0 ? display / density : 1.0f;
        }
        // Never so large that the launcher's smallest layout leaves the display's usable area (40: the title bar).
        SDL_Rect usable{};
        bool bounded =
            SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(m_window), &usable) && usable.w > 0 && usable.h > 40;
#if defined(__ANDROID__)
        const float fitW = CompactMinW, fitH = CompactMinH; // a phone takes the compact layout, not tiny text
#else
        const float fitW = WindowMinW, fitH = WindowMinH;
#endif
        if (bounded)
            scale = std::min({ scale, usable.w / fitW, (usable.h - 40) / fitH });
        if (m_testUiScale > 0) // the button test's 150 % and 200 % (the offscreen display is small)
            scale = m_testUiScale;
        float previous = m_uiScale;
        m_uiScale = std::clamp(scale, MinUiScale, MaxUiScale);
        if (m_uiScale != previous || !m_uiScaleLogged) // once, then only when it changes
        {
            m_uiScaleLogged = true;
            fprintf(stderr, "launcher: ui scale %.2f (display scale %.2f, pixel density %.2f, usable %dx%d)\n",
                m_uiScale, SDL_GetWindowDisplayScale(m_window), SDL_GetWindowPixelDensity(m_window), usable.w,
                usable.h);
        }

        const bool toybox = ToyboxWindow(); // its own minimum (toybox_window.cpp): it sits beside the game
        if (!m_testPhone) // the phone test's window is under the desktop's minimum
            SDL_SetWindowMinimumSize(
                m_window, int((toybox ? 640 : WindowMinW) * m_uiScale), int((toybox ? 480 : WindowMinH) * m_uiScale));
        if (resize && !(SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN))
        {
            int w = int(WindowW * m_uiScale), h = int(WindowH * m_uiScale);
            if (bounded)
            {
                w = std::min(w, usable.w);
                h = std::min(h, usable.h - 40);
            }
            if (const char* size =
                    LauncherEnv("ARKEYAN_LAUNCHER_TEST_SIZE")) // screenshot test: "1024x680", the smallest window
                std::sscanf(size, "%dx%d", &w, &h);
            SDL_SetWindowSize(m_window, w, h);
            SDL_DisplayID display = SDL_GetDisplayForWindow(m_window);
            SDL_SetWindowPosition(
                m_window, SDL_WINDOWPOS_CENTERED_DISPLAY(display), SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        }
    }

    void App::Set(const char* section, const char* key, const std::string& value)
    {
        m_config[section][key] = value;
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
    }

    void App::StartVerify(const std::string& path)
    {
        m_s->disc = DiscState::Verifying;
        m_s->discPath = path;
        m_s->discChecked.reset(); // the new disc gets its own check once verified
        m_s->discCheckWanted = false;
        m_s->editionJob.Cancel();
        m_s->editionFile.clear();
        if (m_s->discCheck.Running() && m_s->discCheck.Path() != path)
            m_s->discCheck.Cancel();
        m_s->discSize = 0;
        m_s->fromCopy =
            m_s->copy.state == gamedata::State::Complete && path == datadir::Text(GameFileOf(m_s->game.id, "gamedata"));
        SDL_PathInfo info;
        if (m_s->fromCopy)
            m_s->discSize = m_s->copy.total;
        else if (SDL_GetPathInfo(path.c_str(), &info))
            m_s->discSize = info.size;
        if (m_s->icon != nullptr)
            SDL_DestroyTexture(m_s->icon);
        m_s->icon = nullptr;
        m_s->logo.Destroy();
        const std::optional<InstallKit> kit = FindInstallKit(m_config, m_s->game.id);
        m_s->verify.Start(path, m_s->game, kit ? kit->builder : std::filesystem::path(),
            kit ? kit->version : std::string(), UpdateFolder());
    }

    void App::FinishVerify()
    {
        m_s->verify.Join();
        m_s->check = m_s->verify.check;
        if (m_s->check.status != GameSourceStatus::Ok && m_s->fromCopy)
        {
            // The copy is not this game's disc, or can't be read: the disc image takes over, if the player has one.
            m_s->copy.state = gamedata::State::Damaged;
            m_s->copy.problem = m_s->check.message;
            m_s->fromCopy = false;
            if (std::string iso = SettingGet(m_config, m_s->game.id, "iso"); !iso.empty())
            {
                StartVerify(iso);
                return;
            }
            m_s->disc = DiscState::Failed;
            return;
        }
        if (m_s->check.status != GameSourceStatus::Ok)
        {
            m_s->disc = DiscState::Failed;
            return;
        }
        m_s->meta = m_s->verify.meta;
        if (!m_s->meta.iconPng.empty())
            m_s->icon = LoadPng(m_renderer, m_s->meta.iconPng);
        m_s->assets = m_s->verify.assets; // the worker cached the disc's art
        m_s->collection->ClearIcons(); // the collection's pictures now come from the disc
        ForgetCachedArt(m_s->game.id); // the sidebar's and Home's copies too
        if (LauncherAssets::Asset logo = m_s->assets.Get(LauncherAssets::Role::Logo); logo.valid)
            m_s->logo = LoadArt(m_renderer, logo.path, true);
        if (!m_s->fromCopy)
            Set(m_s->game.id, "iso", m_s->discPath); // remembered even if the player quits without playing
        StoreDiscLanguages(m_config, m_s->game.id, m_s->check.languages);
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        m_s->verify.StartScenes(m_s->discPath, m_s->game.id);
        m_s->disc = DiscState::Ready;
        WantDiscCheck();
        RefreshInstall();
    }

    // Each game found gets its image as a remembered disc, checked one after the other (CheckQueuedDiscs). A game that
    // already has a disc or a build keeps it.
    void App::ApplyDiscScan(const std::vector<FoundDisc>& found)
    {
        int given = 0;
        for (const FoundDisc& disc : found)
        {
            const GameInfo* game = FindEnabledGame(disc.game, m_config);
            if (game == nullptr)
                continue;
            GameSlot& slot = SlotFor(*game);
            if ((slot.disc != DiscState::None && slot.disc != DiscState::Failed) || !slot.installed.runtime.empty() ||
                slot.installer.Running() || slot.kitDownload.Running() || slot.copyJob.Running())
                continue;
            m_config[game->id]["iso"] = disc.path;
            slot.started = false;
            slot.discQueued = true;
            if (std::find(m_discQueue.begin(), m_discQueue.end(), disc.game) == m_discQueue.end())
                m_discQueue.push_back(disc.game);
            given++;
        }
        if (given != 0 && !SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        if (found.empty())
            Toast(Tr("No game disc in that folder"), ui::ToastKind::Error);
        else if (given != 0)
            Toast(Tf("Discs found: {}", given), ui::ToastKind::Success);
    }

    // PLAY and INSTALL check the image first: it may have been moved, or its drive unplugged, since it was verified.
    bool App::DiscStillThere()
    {
        if (m_s->fromCopy)
        {
            // The copy is looked at again (sizes only): it may have been damaged since. The disc image takes over then.
            m_s->copy = gamedata::Inspect(GameFileOf(m_s->game.id, "gamedata"));
            if (m_s->copy.state == gamedata::State::Complete)
                return true;
            m_s->fromCopy = false;
            m_s->installView = m_s->kitUsed = false;
            CloseOnlineForDisc();
            GoTo(Page::Play);
            if (std::string iso = SettingGet(m_config, m_s->game.id, "iso"); !iso.empty())
            {
                Toast(Tr("Game data damaged: using the disc image"), ui::ToastKind::Error);
                StartVerify(iso);
            }
            else
            {
                m_s->disc = DiscState::Failed;
                m_s->check.status = GameSourceStatus::Damaged;
                m_s->check.message = Tf("Game data damaged: {}", m_s->copy.problem);
            }
            return false;
        }
        SDL_PathInfo info;
        if (m_s->game.platform == GamePlatform::WiiU)
        {
            disc::WiiUTitle title;
            if (title.Open(datadir::FromText(m_s->discPath), datadir::FromText(UpdateFolder())) ==
                disc::WiiUProblem::None)
                return true;
        }
        else if (SDL_GetPathInfo(m_s->discPath.c_str(), &info) && info.type == SDL_PATHTYPE_FILE)
            return true;
        m_s->disc = DiscState::Failed;
        m_s->check.status = GameSourceStatus::NotFound;
        m_s->check.message = UpdateFolder().empty() ? SourceText(m_s->game, strings::DiscGone,
                                                          N_("The file isn't there. Choose it again."))
                                                    : Tr("The game or its update isn't there. Choose it again.");
        m_s->installView = m_s->kitUsed = false;
        CloseOnlineForDisc();
        GoTo(Page::Play);
        return false;
    }

    void App::PlayNow()
    {
        const std::string game = m_s->game.id;
        if (ConfirmRoomLeave([this, game] {
                if (const auto* selected = FindGame(game))
                    SelectGame(*selected);
                PlayNow();
            }))
        {
            m_launchPending = false;
            return;
        }
        if (GamesFolderMissingFirst([this] { PlayNow(); }))
        {
            m_launchPending = false;
            return;
        }
        if (const char* blocked = PlayBlocked())
        {
            m_launchPending = false;
            Toast(blocked, ui::ToastKind::Error);
            return;
        }
        if (!DiscStillThere())
        {
            m_launchPending = false;
            return;
        }
        if (!m_music.FadeComplete())
        {
            m_launchPending = true;
            m_music.Update({}, !GameMusicOn(), GameMusicVolume(m_config));
            return;
        }
        m_launchPending = false;
        if (m_startGames)
        {
            // The game starts beside the window, which stays: one game at a time (GameSession refuses a second one).
            if (!m_s->fromCopy)
                Set(m_s->game.id, "iso", m_s->discPath);
            GameLaunch launch = PrepareGameLaunch(m_s->game, m_config, GameSettingsPath(), m_s->installed.runtime);
            if (GameSettingsPath() != m_configPath) // a profile's own settings file (profiles_page.cpp)
            {
                launch.variables.emplace_back("ARKEYAN_SETTINGS", GameSettingsPath());
                m_gameSettingsGiven = m_config;
            }
            RememberProfileGame(m_s->game.id);
            std::string error;
            if (launch.runtime.empty())
                Toast(launch.error.empty() ? Tr("Couldn't start the game: the file is missing") : launch.error,
                    ui::ToastKind::Error);
            else if (m_portalToys.Stop("game started"); !m_session.Start(m_s->game.id, launch, m_s->discPath, error))
                Toast(error, ui::ToastKind::Error);
            else
            {
                m_sessionIso = m_s->discPath;
                m_sessionStart = SDL_GetTicks();
                StopDiscChecks(); // the game reads the disc: the check carries on once it has quit
            }
            return;
        }
        m_s->chosen = m_s->discPath;
        m_s->chosenRuntime = m_s->installed.runtime;
        if (!m_s->fromCopy)
            Set(m_s->game.id, "iso", m_s->chosen);
        m_running = false;
    }

    void App::PollGame()
    {
        if (m_launchPending && m_music.FadeComplete())
            PlayNow();
        const uint64_t now = SDL_GetTicks();
        const std::string previous = m_session.Running();
        const std::optional<GameSession::Ended> ended = m_session.Poll(now);
        if (!m_session.Running().empty() && m_session.Running() != previous)
            m_sessionStart = now;
        if (!previous.empty() && m_session.Running().empty())
        {
            // The portal the game just freed can need a moment before a new session gets its reports.
            m_portalToysAfterMs = now + 1000;
            m_portalToysRestarts = 0;
            m_portalToysGaveUp = false;
        }
        WatchPortal(now);
        UpdatePortalToys(now);
        UpdatePresence(now);
        if (!ended)
            return;
        if (!ended->error.empty())
            Toast(ended->error, ui::ToastKind::Error);
        if (m_shots.empty()) // before a crash's dialog offers them
        {
            WaitGameLogs();
            CleanGameLogs(datadir::FromText(m_configPath));
        }
        // The game writes its own section of its settings file (the F3 menu): read it again, or the next save here would put
        // back the values from before the game (a profile's own file is handed back to launcher.ini and the profile's).
        if (GameSettingsPath() == m_configPath)
            m_config = LoadLauncherConfig(m_configPath);
        else
            TakeBackGameSettings();
        MigrateInput(m_config); // an older game's F3 menu seeds its section again
        // A crash dialog can wait for acknowledgement; the visible page's theme resumes while it is open too.
        m_music.Update(gamemusic::Playback{ .game = m_s->game.id,
            .gamePage = m_page == Page::Play,
            .running = !m_session.Running().empty(),
            .installing = AnyInstalling(),
            .launching = m_launchPending,
            .muted = !GameMusicOn(),
            .volume = GameMusicVolume(m_config) });
        m_progressAt = 0; // its play time and unlocks are read again
        if (ended->restarted) // gpu_backend=vulkan is in the settings read above
        {
            m_sessionStart = now;
            Toast(Tr("Direct3D 12 showed nothing: the game starts again with Vulkan"), ui::ToastKind::Info);
            return;
        }
        const bool fromRoom = m_online.launched || m_online.recovering;
        if (fromRoom)
        {
            CloseOnline();
            RecoverOnline();
            if (m_online.recovering && !m_online.error.empty())
                Toast(m_online.error, ui::ToastKind::Error);
        }
        const GameInfo* game = FindGame(ended->game);
        // The game's "Play online" (its F3 menu) quit to set online play up: this game's Online tab.
        if (game != nullptr && !fromRoom && online::TakeOpenOnline(FoldersOf(game->id).saves) == game->id)
        {
            if (m_s->game.id != game->id)
                SelectGame(*game);
            OpenOnlineTab();
            return;
        }
        if (m_quitAfterPlay && !fromRoom && (ended->exitCode == 0 || ended->stopped)) // a crash keeps its dialog
        {
            m_running = false;
            return;
        }
        if (game != nullptr) // a hang the player ended exits 0 or is stopped here: the movie lines are what tells
            OfferDiscCheck(*game);
        if (!ended->ours || ended->stopped || ended->exitCode == 0 || game == nullptr)
            return;
        if (!m_shots.empty()) // a screenshot script: no dialog that waits for a click
            m_drawn["stopped"] = fmt::format("{} {}", ended->game, ended->exitCode);
        else
            m_gameStopped = GameStopped{ ended->game, m_sessionIso, ended->exitCode };
    }

    // Discord Rich Presence (discord_presence.h), unless [discord] presence=0 (Settings > Launcher > Discord). A game that
    // runs, started here or not: its name, icon, version, the session's time and its achievements (achievements.txt, read
    // again every AchievementsMs), and in the corner the player's figure on the portal (portal.txt, which the game rewrites
    // at every change, read every PortalMs), else player 1's real figure from presence.txt: its picture by toy type, its
    // name in the running game and its level when known. No game: the launcher, and the time since it opened or the last
    // game ended.
    void App::UpdatePresence(uint64_t nowMs)
    {
        constexpr uint64_t AchievementsMs = 30000, PortalMs = 3000;
        if (!PresenceOn())
        {
            m_presenceGame.clear();
            m_presenceSince = 0;
            m_presence.Set({});
            return;
        }
        const std::string& running = m_session.Running();
        if (running != m_presenceGame || m_presenceSince == 0)
        {
            m_presenceGame = running;
            m_presenceSince = int64_t(std::time(nullptr));
            m_presenceAt = m_presencePortalAt = 0;
        }
        const std::string launcher = "Arkeyan Launcher " + LauncherVersion();
        discordpresence::Activity activity;
        activity.shown = true;
        activity.start = m_presenceSince;
        if (running.empty())
        {
            activity.details = Tr("In the launcher");
            activity.largeImage = discordpresence::LauncherIconUrl;
            activity.largeText = launcher;
            m_presence.Set(activity); // nothing is sent when it is the same
            return;
        }
        if (nowMs < m_presenceAt && nowMs < m_presencePortalAt)
            return;

        // A game's editions show as the one game they are: its name, its logo, no console.
        const char* name = GameName(FirstEdition(running));
        activity.details = name != nullptr ? name : running;
        activity.namedByDetails = true;
        std::string version;
        for (const std::unique_ptr<GameSlot>& slot : m_slots)
            if (running == slot->game.id)
                version = slot->game.editionOf != nullptr ? slot->installed.gameVersion
                                                          : VersionLabel(slot->game, slot->installed.gameVersion);
        if (nowMs >= m_presenceAt)
        {
            m_presenceAt = nowMs + AchievementsMs;
            // The achievements as the game page counts them: the disc's list (cached by the disc check) and the game's unlocks.
            const GameProgress progress = ReadGameProgress(running, i18n::Current());
            m_presenceAchievements = progress.hasList && !progress.rows.empty()
                                         ? Tf("{}/{} achievements", progress.unlocked, progress.rows.size())
                                         : std::string();
            m_presencePlayTime =
                progress.play.totalSeconds > 0 ? Tf("{} played", FormatPlayTime(progress.play.totalSeconds)) : "";
        }
        if (nowMs >= m_presencePortalAt)
        {
            m_presencePortalAt = nowMs + PortalMs;
            // Player 1's figure as the game plays it (presence.txt, a real toy too). The seats of portal.txt only for a game
            // that names none (before 0.9.7), and never once a real portal showed they are stale: the first seat
            // holding a toy that levels up (player 1's character before an item or a trap).
            m_presenceFigureType = -1;
            m_presenceFigureText.clear();
            // Where the player is: the runtime's presence.txt, the level's name from levels.json (the disc's own names).
            m_presenceLevel.clear();
            m_presencePlayers = 0;
            const discordpresence::GameStatus& status = m_gameStatus;
            if (status.known)
            {
                std::string levelName =
                    discordpresence::LevelName(AddedNames(running).Dump(), status.level, i18n::Current());
                if (levelName.empty())
                    levelName = discordpresence::LevelName(
                        savebackup::ReadFile(datadir::Game(running) / "levels.json"), status.level, i18n::Current());
                m_presenceLevel = !levelName.empty()     ? levelName
                                  : status.menu          ? Tr("In the menus")
                                  : status.level.empty() ? std::string()
                                                         : Tr("In a level");
                m_presencePlayers = status.players;
            }
            if (const std::optional<discordpresence::Toy>& toy = m_portalWatch.PlayerOne())
            {
                const collection::Catalogue& catalogue = collection::Catalogue::Get();
                collection::Figure figure;
                figure.type = toy->type;
                figure.variant = toy->variant;
                figure.toy = catalogue.Find(figure.type);
                figure.variantInfo = catalogue.Describe(figure.toy, figure.variant);
                m_presenceFigureType = figure.type;
                m_presenceFigureText = collection::NameIn(figure, running);
                if (toy->level)
                    m_presenceFigureText += " \xC2\xB7 " + Tf("Level {}", *toy->level);
            }
            else if (m_portalWatch.UseSeats())
            {
                if (const collection::Game* game = collection::Catalogue::Get().FindGame(running))
                    for (const std::string& path : ReadSeats(*game, SessionFile(*game)))
                    {
                        collection::Figure figure;
                        if (path.empty() || !collection::Read(path, figure) || figure.toy == nullptr ||
                            !collection::HasProgress(figure))
                            continue;
                        m_presenceFigureType = figure.type;
                        m_presenceFigureText =
                            collection::NameIn(figure, running) + " \xC2\xB7 " + Tf("Level {}", figure.level);
                        break;
                    }
            }
        }
        // Line 2: where the player is. The logo's hover: the achievements, the time played and the version.
        activity.state = m_presenceLevel;
        activity.largeImage = discordpresence::GameLogoUrl(running);
        if (activity.largeImage.empty())
            activity.largeImage = discordpresence::LauncherIconUrl;
        for (const std::string& part : { m_presenceAchievements, m_presencePlayTime, version })
            if (!part.empty())
                activity.largeText += (activity.largeText.empty() ? "" : " \xC2\xB7 ") + part;
        if (activity.largeText.empty())
            activity.largeText = activity.details;
        if (m_presencePlayers == 2)
        {
            activity.partySize = 2;
            activity.partyMax = 2;
        }
        const std::string figureImage =
            m_presenceFigureType >= 0 ? discordpresence::FigureImageUrl(uint16_t(m_presenceFigureType)) : std::string();
        if (!figureImage.empty())
        {
            activity.smallImage = figureImage;
            activity.smallText = m_presenceFigureText;
        }
        else
        {
            activity.smallImage = discordpresence::LauncherIconUrl;
            activity.smallText = launcher;
        }
        m_presence.Set(activity);
    }

    void App::UpdatePortalToys(uint64_t nowMs)
    {
        // The launcher itself, run with --portal-toys (src/main.cpp): no game needs to be installed.
        static const std::string runtime = datadir::Text(SelfExecutable());
        // The tests' fake real portal stands for a plugged one; a real one stays untouched by the screenshot and test
        // scripts (ARKEYAN_LAUNCHER_SHOTS), whatever is plugged into the machine.
        const char* mode = SDL_getenv("ARKEYAN_PORTAL");
        const bool fake = mode != nullptr && std::string(mode) == "fake-real";
        const bool plugged = fake || (m_portal.Current().connected && m_shots.empty());
        // An active portal keeps streaming (a wireless one's battery): only for the Collection page, or a save to end.
        const bool used = m_page == Page::Collection || m_s->collection->WritingToys();
        const bool wanted = plugged && used && !runtime.empty() && m_session.Running().empty() && !m_online.launched &&
                            !OnlineSessionRunning() && m_probe.done && nowMs >= m_portalToysAfterMs;
        const portaltoys::State state = m_portalToys.Current();
        if (m_portalToys.Running() && state.statusSeen && !m_portalToysAnswered)
        {
            SDL_Log("portal toys: first status after %llu ms", (unsigned long long)(nowMs - m_portalToysStartMs));
            m_portalToysAnswered = true;
        }
        if (m_portalToys.Running() && wanted && !m_portalToysGaveUp)
        {
            const portaltoys::Watch watch =
                portaltoys::CheckStatus(m_portalToysStartMs, nowMs, state.statusSeen, m_portalToysRestarts);
            if (watch == portaltoys::Watch::Restart)
            {
                m_portalToysRestarts++;
                SDL_Log("portal toys: no status after %llu s, restarting (%d/%d)",
                    (unsigned long long)(portaltoys::StatusWaitMs / 1000), m_portalToysRestarts,
                    portaltoys::MaxRestarts);
                m_portalToys.Stop("no status");
            }
            else if (watch == portaltoys::Watch::GiveUp)
            {
                SDL_Log("portal toys: still no status after %d restarts; not restarted again", portaltoys::MaxRestarts);
                m_portalToysGaveUp = true;
            }
        }
        if (m_portalToys.Running() && state.failed)
        {
            SDL_Log("portal toys: %s ended; not started again", m_portalToys.Runtime().c_str());
            m_portalToysRefused = m_portalToys.Runtime();
            m_portalToys.Stop();
        }
        if (m_portalToys.Running() && (!wanted || m_portalToys.Runtime() != runtime))
            m_portalToys.Stop(!plugged ? "portal unplugged"
                              : !used  ? "not on the Collection page"
                                       : "portal needed elsewhere");
        if (wanted && !m_portalToys.Running() && runtime != m_portalToysRefused)
        {
            m_portalToysStartMs = nowMs;
            m_portalToysAnswered = false;
            if (!m_portalToys.Start(runtime))
                m_portalToysRefused = runtime;
        }
    }

    void App::WatchPortal(uint64_t nowMs)
    {
        constexpr uint64_t PortalMs = 3000;
        const std::string& running = m_session.Running();
        if (running != m_portalGame)
        {
            m_portalGame = running;
            m_portalAt = 0;
            m_gameStatus = {};
            m_portalWatch.Reset();
        }
        if (running.empty() || nowMs < m_portalAt)
            return;
        m_portalAt = nowMs + PortalMs;
        const std::filesystem::path folder = progress::Folder(running);
        m_gameStatus = folder.empty() ? discordpresence::GameStatus{}
                                      : discordpresence::ParseGameStatus(savebackup::ReadFile(folder / "presence.txt"));
        std::optional<discordpresence::Toy> seatOne;
        if (const collection::Game* game = collection::Catalogue::Get().FindGame(running))
        {
            const std::vector<std::string> seats = ReadSeats(*game, SessionFile(*game));
            for (size_t i = 0; i < game->seats.size() && i < seats.size(); i++)
            {
                if (game->seats[i].id != "p1")
                    continue;
                collection::Figure figure;
                if (!seats[i].empty() && collection::Read(seats[i], figure))
                    seatOne = discordpresence::Toy{ figure.type, figure.variant, {} };
                break;
            }
        }
        m_portalWatch.Update(m_gameStatus, seatOne);
    }

    // Off in the screenshot and test scripts (ARKEYAN_LAUNCHER_SHOTS): they must not show on the developer's Discord.
    bool App::PresenceOn() const { return m_shots.empty() && SettingGet(m_config, "discord", "presence", "1") != "0"; }

    // --play (a desktop shortcut): PLAY as soon as the shown game's disc is checked and the game is built. If it can't
    // be played (no disc, a disc that fails, nothing built), the window stays as it is and says why on its page.
    void App::AutoPlay()
    {
        if (!m_autoPlay || m_s->disc == DiscState::Verifying)
            return;
        m_autoPlay = false;
        // A shortcut started while the launcher runs (PollRequests) comes here too: one game at a time, and not while
        // the game's folder is being built, copied or exported.
        std::string why;
        if (const std::string& running = m_session.Running(); !running.empty())
            why = Tf("{} is running", GameName(running, GameNameForm::Short));
        else if (Installing())
            why = Tr("Wait for the installation to finish");
        else if (m_s->hdJob.Running())
            why = Tr("Wait for the HD textures to finish");
        else if (m_s->languagesJob.Running())
            why = Tr("Wait for the languages to finish");
        else if (m_s->copyJob.Running())
            why = Tr("Wait for the copy to finish");
        else if (m_s->portableJob.Running())
            why = Tr("Wait for the export to finish");
        else if (m_s->disc != DiscState::Ready)
            why = SourceText(m_s->game, N_("Choose the disc image first"), N_("Choose the game's file first"));
        else if (NeedsInstall())
            why = Tr("Press INSTALL first");
        if (why.empty())
        {
            PlayNow();
            fprintf(stderr, "launcher: --play: %s\n",
                !m_session.Running().empty() || m_launchPending ? "the game starts" : "the game did not start");
            return;
        }
        fprintf(stderr, "launcher: --play: %s\n", why.c_str());
        Toast(why);
    }

    void App::PollRequests()
    {
        const uint64_t now = SDL_GetTicks();
        if (m_raiseUntil != 0 && !(SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED))
        {
            SDL_RaiseWindow(m_window);
            m_raiseUntil = 0;
        }
        else if (m_raiseUntil != 0 && now > m_raiseUntil)
            m_raiseUntil = 0;
        if (!m_requests || m_uninstalled || now < m_requestAt + 200)
            return;
        m_requestAt = now;
        const single_instance::Request request = single_instance::TakeRequest(datadir::Root());
        if (request.kind == single_instance::Request::Kind::None)
            return;
        BringToFront();
        if (request.kind == single_instance::Request::Kind::Focus)
        {
            fprintf(stderr, "launcher: a second start brought the window to the front\n");
            return;
        }
        fprintf(stderr, "launcher: a second start asks to play %s\n", request.game.c_str());
        const GameInfo* game = FindEnabledGame(request.game, m_config);
        if (game == nullptr)
            return;
        if (&m_s->game != game)
            SelectGame(*game);
        GoTo(Page::Play);
        m_autoPlay = true; // as --play: PLAY once its disc is checked, or why it can't
    }

    // Restored if minimized, raised and focused. SDL_RaiseWindow also activates the app on macOS; on Windows the second
    // start allowed this process to take the foreground (single_instance::HandOver).
    void App::BringToFront()
    {
        const SDL_WindowFlags flags = SDL_GetWindowFlags(m_window);
        if (flags & SDL_WINDOW_HIDDEN)
            SDL_ShowWindow(m_window);
        if (flags & SDL_WINDOW_MINIMIZED)
        {
            SDL_RestoreWindow(m_window);
            m_raiseUntil = SDL_GetTicks() + 2000;
        }
        SDL_RaiseWindow(m_window);
    }

    void App::Browse()
    {
        // One dialog takes files or folders, never both: asked first only when a folder can be the answer.
        if ((AnyEditionTaken() && EditionOn(GamePlatform::WiiU)) || m_s->game.platform == GamePlatform::WiiU)
            m_sourceAsk = SourceAsk::Game;
        else
            BrowseFor(m_s->game, false);
    }

    bool App::AnyEditionTaken() const
    {
        const std::vector<const GameInfo*> editions = Editions(m_s->game, m_config);
        return editions.size() > 1 && std::ranges::all_of(editions, [&](const GameInfo* each) {
            return SettingGet(m_config, each->id, "iso").empty();
        });
    }

    bool App::EditionOn(GamePlatform platform) const
    {
        return std::ranges::any_of(
            Editions(m_s->game, m_config), [&](const GameInfo* each) { return each->platform == platform; });
    }

    void App::BrowseFor(const GameInfo& edition, bool folder)
    {
        const bool shown = &edition == &m_s->game;
        const std::string previous =
            shown && !m_s->discPath.empty() ? m_s->discPath : SettingGet(m_config, edition.id, "iso");
        const std::string path =
            edition.platform == GamePlatform::WiiU
                ? ChooseWiiUDialog(m_window,
                      (folder ? Tf("Choose your {} folder", edition.name) : Tf("Choose your {} file", edition.name))
                          .c_str(),
                      previous, folder)
                : ChooseIsoDialog(m_window, edition, previous);
        if (path.empty() || RefuseConsoleFile(path))
            return;
        if (!shown)
            SelectGame(edition);
        GiveSource(path);
    }

    void App::DrawSourceAsk()
    {
        if (m_sourceAsk == SourceAsk::None)
            return;
        const bool update = m_sourceAsk == SourceAsk::Update;
        const std::vector<const GameInfo*> editions =
            !update && AnyEditionTaken() ? Editions(m_s->game, m_config) : std::vector<const GameInfo*>{ &m_s->game };
        const GameInfo* chosen = nullptr;
        bool open = true, folder = false;
        if (ui::BeginModal(
                "##sourceask", update ? Tr("Choose the update") : Tr("Choose your copy"), &open, ui::ModalSize::Small))
        {
            auto offer = [&](const GameInfo* edition, const char* label, ui::Icon icon, bool asFolder) {
                if (ui::Button(label, { .icon = icon, .width = -1 }))
                {
                    chosen = edition;
                    folder = asFolder;
                }
            };
            for (const GameInfo* each : editions)
                if (each->platform == GamePlatform::WiiU)
                {
                    offer(each, Tr("Wii U archive (.wua)"), ui::Icon::Disc, false);
                    offer(each, Tr("Wii U decrypted folder"), ui::Icon::Folder, true);
                }
                else if (each->platform == GamePlatform::N3DS)
                    offer(each, Tr("Decrypted 3DS file (.3ds, .cci, .cia, .cxi)"), ui::Icon::Disc, false);
                else
                    offer(each, Tr("Xbox 360 disc image (.iso)"), ui::Icon::Disc, false);
            ImGui::Dummy(ImVec2(0, ui::space::S));
            ui::ModalActions(&open, nullptr, Tr("Cancel"));
            ui::EndModal();
        }
        if (!open || chosen != nullptr)
            m_sourceAsk = SourceAsk::None;
        if (chosen != nullptr && !update)
            BrowseFor(*chosen, folder);
        else if (chosen != nullptr)
        {
            const std::string path = ChooseWiiUDialog(
                m_window, Tr("Choose the update"), UpdateFolder().empty() ? m_s->discPath : UpdateFolder(), folder);
            if (!path.empty())
                SetUpdateFolder(path);
        }
    }

    // A game for a console the launcher cannot play yet is named, and nothing changes.
    bool App::RefuseConsoleFile(const std::string& path)
    {
        const std::string why = NotPlayableText(path);
        if (!why.empty())
            Toast(why, ui::ToastKind::Error);
        return !why.empty();
    }

    void App::GiveSource(const std::string& path)
    {
        bool update = false;
        const GameInfo* game = WiiUGameOfFolder(path, &update);
        if (game != nullptr && update && m_s->game.id == std::string_view(game->id) &&
            !SettingGet(m_config, m_s->game.id, "iso").empty())
        {
            SetUpdateFolder(path);
            return;
        }
        // The disc that adds its languages to the shown game, once that game has its own file: never taken for that file.
        if (JapaneseOnly(m_s->game) &&
            (m_s->disc == DiscState::Verifying || !SettingGet(m_config, m_s->game.id, "iso").empty()) &&
            CheckLanguagesDisc(path) == LanguagesDisc::Right)
        {
            if (Installing() || m_s->languagesJob.Running())
                Toast(Installing() ? Tr("Wait for the installation to finish") : Tr("Wait for the languages to finish"),
                    ui::ToastKind::Error);
            else
                SetLanguagesDisc(path);
            return;
        }
        // The Xbox 360 edition reads no .wua and no folder but its copied data: what is wrong with another one is the Wii U
        // edition's to say.
        if (std::error_code error;
            AnyEditionTaken() && EditionOn(GamePlatform::WiiU) &&
            (disc::WuaArchive::IsWua(datadir::FromText(path)) ||
                (std::filesystem::is_directory(datadir::FromText(path), error) &&
                    !std::filesystem::exists(datadir::FromText(path) / gamedata::ManifestName, error))))
        {
            const std::vector<const GameInfo*> editions = Editions(m_s->game, m_config);
            SelectGame(**std::ranges::find(editions, GamePlatform::WiiU, &GameInfo::platform));
            if (Installing()) // from the file it has
            {
                Toast(Tr("Wait for the installation to finish"));
                return;
            }
        }
        // A 3DS game's file goes to its game's 3DS edition, and any other file from a 3DS edition to its game's first one.
        const GameInfo* edition = CtrGameOfFile(path);
        if (edition != nullptr)
            edition = FindEnabledGame(edition->id, m_config);
        else if (const std::optional<ConsoleFile> file = ReadConsoleFile(path);
            m_s->game.platform == GamePlatform::N3DS && !(file && file->platform == GamePlatform::N3DS))
            edition = FindGame(FirstEdition(m_s->game));
        if (edition != nullptr && edition != &m_s->game)
        {
            if (FirstEdition(*edition) != FirstEdition(m_s->game))
                Toast(Tf("Recognised: {}", GameName(FirstEdition(*edition).data(), GameNameForm::Short)),
                    ui::ToastKind::Success);
            SelectGame(*edition);
            if (Installing())
            {
                Toast(Tr("Wait for the installation to finish"));
                return;
            }
        }
        // The game's .wua, or its own folder whichever of its files or folders was given.
        const std::filesystem::path folder = disc::WiiUTitleFolder(datadir::FromText(path));
        const std::string source = folder.empty() ? path : datadir::Text(folder);
        StartVerify(source);
    }

    // ---- A Wii U game's update ------------------------------------------------------------------------------------

    std::string App::UpdateFolder() const
    {
        return m_s->game.platform == GamePlatform::WiiU ? SettingGet(m_config, m_s->game.id, "update") : std::string();
    }

    bool App::UpdateInside() const
    {
        return m_s->game.platform == GamePlatform::WiiU && UpdateFolder().empty() && !m_s->check.version.empty() &&
               m_s->check.version != m_s->game.wiiu.front().version;
    }

    // The build and the saves are not touched: the game asks to be installed again for the version it now has.
    void App::SetUpdateFolder(const std::string& path)
    {
        const std::string base =
            m_s->disc == DiscState::Ready ? m_s->discPath : SettingGet(m_config, m_s->game.id, "iso", m_s->discPath);
        std::string folder;
        if (!path.empty())
        {
            disc::WiiUTitle title;
            folder = datadir::Text(disc::WiiUTitleFolder(datadir::FromText(path)));
            const disc::WiiUProblem problem = folder.empty()
                                                  ? disc::WiiUProblem::NotAFolder
                                                  : title.Open(datadir::FromText(base), datadir::FromText(folder));
            if (problem != disc::WiiUProblem::None)
            {
                Toast(problem == disc::WiiUProblem::NotAFolder || problem == disc::WiiUProblem::Damaged
                          ? Tr("Choose the update's .wua or its decrypted folder, with code, content and meta inside.")
                          : Tr("This update is for another game or another region."),
                    ui::ToastKind::Error);
                return;
            }
        }
        if (folder == UpdateFolder())
            return;
        if (folder.empty())
            m_config[m_s->game.id].erase("update");
        else
            m_config[m_s->game.id]["update"] = folder;
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        else
            Toast(folder.empty() ? Tr("Update removed") : Tr("Update added"), ui::ToastKind::Success);
        if (!base.empty())
            StartVerify(base);
    }

    void App::BrowseUpdate() { m_sourceAsk = SourceAsk::Update; }

    // `why` (at start, a pad added or removed) logs one line per pad: a report then says which pads the launcher saw.
    void App::RefreshGamepads(const char* why)
    {
        m_gamepads.clear();
        const std::vector<padkey::Pad> pads = padkey::Connected(&m_gamepads);
        std::vector<SDL_Gamepad*> open;
        for (SDL_JoystickID id : m_gamepads)
            if (SDL_Gamepad* pad = SDL_OpenGamepad(id))
                open.push_back(pad);
        for (SDL_Gamepad* pad : m_openPads) // after: a pad still there stays open
            SDL_CloseGamepad(pad);
        m_openPads = std::move(open);
        if (why == nullptr)
            return;
        SDL_Log("launcher: gamepads (%s): %zu", why, pads.size());
        const std::vector<std::string> keys = padkey::Keys(pads);
        for (size_t i = 0; i < pads.size(); i++)
            SDL_Log("launcher: gamepad %zu: %s", i + 1, padkey::Describe(m_gamepads[i], pads[i], keys[i]).c_str());
    }

    std::vector<padkey::Pad> App::GamepadList() const
    {
        std::vector<padkey::Pad> pads;
        for (SDL_JoystickID id : m_gamepads)
            pads.push_back(padkey::Read(id));
        return pads;
    }

    // The pad whose button names the Keyboard tab shows: a fixed glyph style, else the last one connected, else the
    // first one there, else an Xbox 360 pad (the games' own names).
    PadFamily App::PadFamilyNow() const
    {
        SDL_GamepadType type = m_lastPadType;
        if (type == SDL_GAMEPAD_TYPE_UNKNOWN && !m_gamepads.empty())
            type = SDL_GetGamepadTypeForID(m_gamepads.front());
        return PadFamilyFor(SettingGet(m_config, "input", "glyphs", "auto"), PadFamilyOf(type));
    }

    std::string DeviceChoice(const std::string& device, const std::string& keyboardPlayer)
    {
        const bool twoPlayers = device == "auto" && (keyboardPlayer == "player1" || keyboardPlayer == "player2");
        return device == "separated" || twoPlayers ? "separated" : "auto";
    }

    std::vector<std::pair<std::string, std::string>> DeviceChoiceSettings(const std::string& value)
    {
        return { { "device", value }, { "keyboard_player", "shared" } };
    }

    std::string App::CurrentDevice() const
    {
        return DeviceChoice(SettingGet(m_config, "input", "device", "auto"),
            SettingGet(m_config, "input", "keyboard_player", "shared"));
    }

    std::string App::DeviceLabel() const
    {
        const std::string current = CurrentDevice();
        for (const Choice& choice : DeviceChoices)
            if (current == choice.value)
                return Tr(choice.label);
        return Tr(DeviceChoices[0].label);
    }

    // Two pads of one name read "(2)" on the second (shared/pad_key.h).
    std::string App::GamepadsLine() const
    {
        const std::vector<std::string> names = padkey::Labels(GamepadList(), Tr("Gamepad"));
        std::string list;
        for (const std::string& name : names)
            list += (list.empty() ? "" : ", ") + name;
        return names.empty()       ? Tr(strings::NoGamepad)
               : names.size() == 1 ? Tf(strings::OneGamepad, list)
                                   : Tf(strings::Gamepads, names.size(), list);
    }

    void App::SetDevice(const std::string& value)
    {
        for (const auto& [key, setting] : DeviceChoiceSettings(value))
            Set("input", key.c_str(), setting);
    }

    // ---- Widgets -------------------------------------------------------------------------------------------------

    void App::BeginPageColumn(const char* id, float width, bool alwaysScrollbar, bool legend)
    {
        // The column has room round its content (ui::BeginRoomyChild): a ring, or a button raised onto a title's capitals, at
        // its edge is not cut. Its foot reaches over the page's bottom padding (to the window's edge).
        constexpr float Bleed = ui::space::M;
        const float below = ImGui::GetStyle().WindowPadding.y;
        m_columnLegend = legend && ui::Ctx().glyphs != ui::Glyphs::Keyboard;
        m_columnAt = ImGui::GetCursorScreenPos();
        m_columnWidth = width;
        const float legendH = m_columnLegend ? ui::height::Normal + ImGui::GetStyle().ItemSpacing.y : 0;
        // alwaysScrollbar keeps the bar's room (the card is as wide on every tab), but nothing to scroll shows no bar.
        const bool hideBar = alwaysScrollbar && !m_columnScrolls;
        if (hideBar)
            for (ImGuiCol part : { ImGuiCol_ScrollbarBg, ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered,
                     ImGuiCol_ScrollbarGrabActive })
                ImGui::PushStyleColor(part, IM_COL32(0, 0, 0, 0));
        ui::BeginRoomyChild(id, ImVec2(width, ImGui::GetContentRegionAvail().y + below - Bleed - legendH),
            ImGuiChildFlags_NavFlattened,
            ImGuiWindowFlags_NoBackground | (alwaysScrollbar ? ImGuiWindowFlags_AlwaysVerticalScrollbar : 0), Bleed);
        if (hideBar)
            ImGui::PopStyleColor(4);
        ImGui::SetScrollX(0.0f);
        m_columnBelow = below;
    }

    void App::EndPageColumn()
    {
        ImGui::Dummy(ImVec2(0, m_columnBelow));
        m_columnScrolls = ImGui::GetScrollMaxY() > 0.5f;
        ui::EndRoomyChild();
        if (m_columnLegend)
            DrawFootLegend();
    }

    void App::DrawFootLegend()
    {
        // At the window's foot, edge to edge over the page's padding, as on Home and a game's page. It adds nothing to
        // the page's content: the page never scrolls for it.
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImVec2 cursor = window->DC.CursorPos, content = window->DC.CursorMaxPos;
        const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        ImGui::PushClipRect(at, ImVec2(at.x + size.x, at.y + size.y), false);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + size.y - ui::height::Normal));
        ui::PageLegend(Tr("Back"), size.x, true);
        ImGui::PopClipRect();
        window->DC.CursorPos = cursor;
        window->DC.CursorMaxPos = content;
    }

    void App::BeginCard(const char* id, ImVec2 size, ImGuiChildFlags flags)
    {
        ui::CardOptions options;
        options.panel = true; // the settings pages' big cards
        options.flags = flags;
        ui::BeginCard(id, size, options);
    }

    void App::EndCard() { ui::EndCard(); }

    // ---- Screens -------------------------------------------------------------------------------------------------

    void App::DrawBackdrop()
    {
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        ImVec2 size = ImGui::GetIO().DisplaySize;
        // The game's art belongs to the game's page; the launcher's own pages get a plain colour.
        if (m_page != Page::Play)
        {
            draw->AddRectFilled(ImVec2(0, 0), size, Rgb(PageFill));
            return;
        }
        draw->AddRectFilledMultiColor(ImVec2(0, 0), size, Rgb(SkyTop), Rgb(SkyTop), Rgb(SkyBottom), Rgb(SkyBottom));
        // The game's own painting (its menus' backdrop, from the player's disc: this session's or an earlier one's),
        // cropped to fill the page, instead of the drawn stars.
        const ArtTexture* art =
            m_testHeroNoArt ? nullptr : CachedArt(m_s->game.id, LauncherAssets::Role::HeroBackground, BackdropArtW);
        SDL_Texture* background = art != nullptr ? art->texture : nullptr;
        if (background != nullptr)
        {
            float w, h;
            SDL_GetTextureSize(background, &w, &h);
            ImVec2 page(PageLeft(), 0), pageSize(size.x - PageLeft(), size.y);
            float scale = std::max(pageSize.x / w, pageSize.y / h), u = pageSize.x / (w * scale),
                  v = pageSize.y / (h * scale);
            // The software renderer overflows its fixed-point texture coordinates on a page-sized triangle.
            // Small quads keep the same crop and work at every window size and display density.
            const float fade = FadeIn(art->readyAt); // over the night sky, as it arrives
            const ImVec2 density = ImGui::GetIO().DisplayFramebufferScale;
            const float tileW = 128 / std::max(1.0f, density.x), tileH = 128 / std::max(1.0f, density.y);
            auto uv = [&](float x, float y) {
                return ImVec2((1 - u) / 2 + u * (x - page.x) / pageSize.x, (1 - v) / 2 + v * y / pageSize.y);
            };
            for (float y = 0; y < size.y; y += tileH)
                for (float x = page.x; x < size.x; x += tileW)
                {
                    const float right = std::min(x + tileW, size.x), bottom = std::min(y + tileH, size.y);
                    draw->AddImage(Ref(background), ImVec2(x, y), ImVec2(right, bottom), uv(x, y), uv(right, bottom),
                        ui::Col(0xFFFFFF, fade));
                }
            // One light dim over the whole painting, the same for every game, so the logo and the text read on pale art.
            draw->AddRectFilled(page, size, ui::Col(ui::color::Scrim, ArtDim * fade));
            // Continuous shades across the painting: the title's left and the controls' lower edge.
            draw->AddRectFilledMultiColor(page, size, ui::Col(ui::color::Scrim, 0.9f * fade),
                ui::Col(ui::color::Scrim, 0.12f * fade), ui::Col(ui::color::Scrim, 0.12f * fade),
                ui::Col(ui::color::Scrim, 0.9f * fade));
            draw->AddRectFilledMultiColor(page, size, ui::Col(ui::color::Scrim, 0), ui::Col(ui::color::Scrim, 0),
                ui::Col(ui::color::Scrim, 0.9f * fade), ui::Col(ui::color::Scrim, 0.9f * fade));
            return;
        }
        // The portal's glow, low on the right, and twinkling stars.
        ImVec2 portal(size.x * 0.78f, size.y * 1.02f);
        for (int ring = 6; ring > 0; ring--)
            draw->AddCircleFilled(portal, size.y * 0.09f * ring, Rgb(PortalGlow, 10), 64);
        float time = float(SDL_GetTicks()) / 1000.0f;
        for (const ImVec4& star : m_stars)
        {
            float twinkle = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(time * 1.3f + star.w));
            draw->AddCircleFilled(ImVec2(star.x * size.x, star.y * size.y * 0.85f), star.z,
                IM_COL32(255, 255, 255, int(150 * twinkle)), 8);
        }
        const ImVec2 page(PageLeft(), 0);
        draw->AddRectFilledMultiColor(page, size, ui::Col(ui::color::Scrim, 0.5f), ui::Col(ui::color::Scrim, 0),
            ui::Col(ui::color::Scrim, 0), ui::Col(ui::color::Scrim, 0.5f));
        draw->AddRectFilledMultiColor(page, size, ui::Col(ui::color::Scrim, 0), ui::Col(ui::color::Scrim, 0),
            ui::Col(ui::color::Scrim, 0.8f), ui::Col(ui::color::Scrim, 0.8f));
    }

    // A game's state in a few words, for the sidebar and Home, and the label of the game page's main button: the one place
    // that decides, read from the game's own slot. The page's other lines (the disc's
    // status, the install card) say more about the same state. The table is in docs/launcher_ui.md.
    App::SlotLine App::SlotStatus(GameSlot* slot)
    {
        using S = SlotState;
        auto line = [](S state, const char* text, unsigned dot, const char* button, bool enabled = true,
                        float progress = -1) { return SlotLine{ text, dot, progress, state, button, enabled }; };
        if (m_testHero && slot == m_s && m_testHeroState >= 0)
        {
            switch (m_testHeroState)
            {
            case 0: return line(S::Ready, Tr("Ready to play"), Ready, Tr("PLAY"), true);
            case 1: return line(S::NoDisc, Tr("Needs your disc"), Accent, Tr(strings::ChooseDisc), true);
            case 2: return line(S::Installing, Tr("Installing"), Accent, Tr("INSTALLING..."), false);
            case 3: return line(S::Running, Tr("Running"), Ready, Tr("Running"), false);
            }
        }
        // One game at a time: the one running says so; the others' buttons wait for it (Running, after the rest).
        const std::string& running = m_session.Running();
        if (running == slot->game.id)
            return line(S::Running, Tr("Running"), Ready, Tr("Running"), false);
        SlotLine result = SlotLineOf(slot);
        if (!running.empty() && result.buttonEnabled)
        {
            result.button = Tf("{} is running", GameName(running, GameNameForm::Short));
            result.buttonEnabled = false;
        }
        else if (PlayBlocked() != nullptr && slot->disc == DiscState::Ready && !NeedsInstall(*slot) &&
                 !UpdateAvailable(*slot)) // INSTALL and UPDATE take their turn
        {
            result.buttonEnabled = false;
            if (result.state == SlotState::Ready)
                result.text = Tr("Installed"); // not "Ready to play"
        }
        return result;
    }

    GameSlot* App::WorkingEdition(const GameInfo& shown)
    {
        for (const auto& slot : m_slots)
            if (&slot->game != &shown && FirstEdition(slot->game) == FirstEdition(shown) &&
                SlotLineOf(slot.get()).progress >= 0)
                return slot.get();
        return nullptr;
    }

    std::vector<GameSlot*> App::WorkingSlots()
    {
        std::vector<GameSlot*> working;
        for (const auto& slot : m_slots)
            if (SlotLineOf(slot.get()).progress >= 0)
                working.push_back(slot.get());
        std::stable_partition(working.begin(), working.end(),
            [&](GameSlot* slot) { return SlotLineOf(slot).state != SlotState::Waiting; });
        return working;
    }

    float App::TasksHeight(size_t tasks) const
    {
        if (tasks == 0)
            return 0;
        const float caption = ui::type::Caption + ui::space::XS;
        const float rows = float(std::min(tasks, TasksShown));
        return 2 * ui::space::S + caption + rows * (SidebarGameRowMinH + ui::space::XXS) - ui::space::XXS +
               (PlayBlocked() != nullptr ? caption : 0);
    }

    void App::DrawTasks(const std::vector<GameSlot*>& tasks)
    {
        // Its rows are as wide as the sidebar's others, words on the same edge: the card goes round them.
        const ImVec2 min = ImGui::GetCursorScreenPos(),
                     max(min.x + SidebarW - 2 * ui::space::S, min.y + TasksHeight(tasks.size())),
                     cardMin(min.x - ui::space::XXS, min.y), cardMax(max.x + ui::space::XXS, max.y);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float radius = ui::radius::Control + ui::space::XXS;
        draw->AddRectFilled(cardMin, cardMax, ui::Col(ui::color::Raised), radius);
        draw->AddRect(cardMin, cardMax, ui::Col(ui::color::Hairline), radius, 0, ui::stroke::Hairline);
        auto caption = [&](float y, const std::string& text) {
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(draw, ImVec2(min.x + ui::space::S, y), ui::Col(ui::color::InkSoft), text.c_str());
            ui::PopText();
        };
        std::string heading = Tr("In progress");
        if (tasks.size() > TasksShown)
            heading += " · " + std::to_string(tasks.size());
        caption(min.y + ui::space::S, heading);
        float y = min.y + ui::space::S + ui::type::Caption + ui::space::XS;
        for (GameSlot* slot : std::span(tasks).first(std::min(tasks.size(), TasksShown)))
        {
            ImGui::SetCursorScreenPos(ImVec2(min.x, y));
            y += SidebarGameRowMinH + ui::space::XXS;
            const SlotLine line = SlotLineOf(slot);
            std::string text = line.text;
            if (Editions(slot->game, m_config).size() > 1)
            {
                // Its console, unless the percentage would be cut ("Téléchargement des outils 42 %").
                const std::string named = std::string(ConsoleName(slot->game.platform)) + " · " + text;
                if (ui::TextSize(ui::TextStyle::Caption, named.c_str()).x <=
                    max.x - min.x - 2 * ui::space::S - ui::icon::Small - ui::space::XXS)
                    text = named;
            }
            const ui::Status status = StatusOf(line.state);
            ui::ListRowOptions options;
            options.subtitle = text.c_str();
            options.status = &status;
            options.statusIcon = IconOf(line.state);
            options.progress = line.progress;
            options.progressColor = StyleOf(slot->game.id).fill; // as its row in the list
            options.width = max.x - min.x;
            options.exactHeight = SidebarGameRowMinH;
            if (m_testLanguages)
                m_drawn[std::string("task:") + slot->game.id] = text;
            const std::string title =
                fmt::format("{}##task{}", GameName(FirstEdition(slot->game), GameNameForm::Short), slot->game.id);
            if (ui::ListRow(title.c_str(), options) && !m_uninstalled)
                OpenTask(*slot);
        }
        if (PlayBlocked() != nullptr)
            caption(max.y - ui::space::S - ui::type::Caption, Tr("You can play when it ends"));
    }

    void App::OpenTask(GameSlot& slot)
    {
        if (&slot != m_s)
            SelectGame(slot.game);
        if (Installing(slot))
        {
            GoTo(Page::Play);
            return;
        }
        GoTo(Page::GameSettings);
        if (slot.languagesJob.Running())
            ShowGameTab(GameTab::Sound);
        else if (slot.hdJob.Running())
            ShowGameTab(GameTab::Picture);
        else
            ShowGameTab(GameTab::Manage, GameSection::Disc);
    }

    App::SlotLine App::GameLine(GameSlot& slot)
    {
        SlotLine result = SlotStatus(&slot);
        if (result.progress >= 0 || result.state == SlotState::Running)
            return result;
        if (GameSlot* other = WorkingEdition(slot.game))
        {
            const SlotLine work = SlotLineOf(other);
            result.text = std::string(ConsoleName(other->game.platform)) + " · " +
                          (work.state == SlotState::Waiting ? work.text : ui::FormatPercent(work.progress));
            result.state = work.state;
            result.dot = work.dot;
            result.progress = work.progress;
        }
        return result;
    }

    // A game's state as if none were running (SlotStatus).
    App::SlotLine App::SlotLineOf(GameSlot* slot)
    {
        using S = SlotState;
        auto line = [](S state, const char* text, unsigned dot, const char* button, bool enabled = true,
                        float progress = -1) { return SlotLine{ text, dot, progress, state, button, enabled }; };
        auto say = [slot](const char* disc, const char* file) { return SourceText(slot->game, disc, file); };
        const char* const choose = say(strings::ChooseDisc, strings::ChooseFile);
        const bool built = !slot->installed.runtime.empty();
        if (slot->buildWaiting)
            return line(S::Waiting, Tr("Waiting"), Accent, built ? Tr("UPDATING...") : Tr("INSTALLING..."), false, 0);
        if (slot->installer.Running() || slot->kitDownload.Running() || slot->installAfterCheck || slot->kitWaiting)
        {
            InstallProgress snapshot = InstallSnapshot(*slot);
            InstallChecklist list = MakeInstallChecklist(snapshot, SDL_GetTicks(), slot->game.id);
            bool kit = slot->kitDownload.Running();
            bool finishing = list.current >= 0 && list.rows[size_t(list.current)].id == "finish";
            S state = kit ? S::DownloadingTools : finishing ? S::Finishing : built ? S::Updating : S::Installing;
            const char* verb = Tr(kit         ? N_("Downloading tools")
                                  : finishing ? N_("Finishing")
                                  : built     ? N_("Updating")
                                              : N_("Installing"));
            SlotLine result =
                line(state, "", Accent, built ? Tr("UPDATING...") : Tr("INSTALLING..."), false, list.overall);
            result.text = std::string(verb) + " " + ui::FormatPercent(std::clamp(list.overall, 0.0f, 1.0f));
            return result;
        }
        if (slot->disc == DiscState::Verifying || (!slot->started && slot->discQueued))
            return line(S::Checking, say(N_("Checking your disc"), N_("Checking your file")), Accent, Tr("CHECKING..."),
                false, -1);
        if (slot->disc == DiscState::None)
        {
            if (slot->copy.state == gamedata::State::Damaged)
                return line(S::DataDamaged, Tr("Game data damaged"), Danger, choose);
            return line(S::NoDisc, say(N_("Needs your disc"), N_("Needs your file")), Accent, choose);
        }
        if (slot->disc == DiscState::Failed)
        {
            if (slot->copy.state == gamedata::State::Damaged &&
                slot->discPath == datadir::Text(GameFileOf(slot->game.id, "gamedata")))
                return line(S::DataDamaged, Tr("Game data damaged"), Danger, choose);
            switch (slot->check.status)
            {
            case GameSourceStatus::NotFound:
                return line(S::DiscGone, say(N_("Disc not found"), N_("File not found")), Danger, choose);
            case GameSourceStatus::Unreadable:
                return line(
                    S::DiscUnreadable, say(N_("Can't read the disc"), N_("Can't read the file")), Danger, choose);
            case GameSourceStatus::WrongGame:
                return line(S::DiscWrong, say(N_("Wrong disc"), N_("Wrong file")), Danger, choose);
            case GameSourceStatus::WrongVersion: return line(S::DiscUnknown, Tr("Not supported yet"), Danger, choose);
            default: return line(S::DiscNotGame, say(N_("Not a game disc"), N_("Not a game file")), Danger, choose);
            }
        }
        // A verified disc. The page's button is INSTALL until the game is built, PLAY after.
        const char* button = NeedsInstall(*slot) ? Tr("INSTALL") : UpdateAvailable(*slot) ? Tr("UPDATE") : Tr("PLAY");
        // The work on a game already there: it can still be pressed, the button says why it waits.
        for (const auto& [job, text] :
            { std::pair{ &slot->languagesJob, N_("Languages {}") }, std::pair{ &slot->hdJob, N_("HD textures {}") } })
            if (job->Running())
            {
                const InstallProgress progress = job->Snapshot();
                const float done =
                    progress.total == 0 ? 0 : std::min(float(double(progress.done) / double(progress.total)), 1.0f);
                return line(S::Updating, Tf(text, ui::FormatPercent(done)).c_str(), Accent, button, true, done);
            }
        if (slot->copyJob.Running())
            return line(S::Updating, Tr("Copying..."), Accent, button, true, std::max(slot->copyJob.Fraction(), 0.0f));
        if (slot->installView)
        {
            InstallProgress::State state = InstallSnapshot(*slot).state;
            if (state == InstallProgress::State::Failed)
                return line(S::Failed, built ? Tr("Update failed") : Tr("Install failed"), Danger, button);
            if (state == InstallProgress::State::Interrupted)
                return line(S::Interrupted, Tr("Interrupted"), Accent, button);
        }
        // The image check: a damaged image is never installed; a built game still plays, with the warning.
        if (DiscDamaged(*slot))
            return line(S::DiscDamaged, say(N_("Disc image damaged"), N_("File damaged")), Danger, button,
                !NeedsInstall(*slot));
        if (NeedsInstall(*slot))
            return line(S::ReadyToInstall,
                DiscChecking(*slot) ? say(N_("Checking the disc"), N_("Checking the file")) : Tr("Ready to install"),
                Accent, button);
        if (UpdateAvailable(*slot))
            return line(S::UpdateAvailable, Tr("Update available"), Accent, button);
#if defined(__ANDROID__)
        // Its app removed in Android's settings, the build kept: PLAY installs it again (Android asks first). Looked for
        // every 2 s, since the line is drawn each frame.
        if (const uint64_t now = SDL_GetTicks(); slot->appCheckedMs == 0 || now - slot->appCheckedMs >= 2000)
        {
            slot->appCheckedMs = now;
            slot->appMissing = androidapp::InstalledVersion(std::string("org.arkeyan.game.") + slot->game.id) < 0;
        }
        if (slot->appMissing)
            return line(S::ReadyToInstall, Tr("Ready to install"), Accent, Tr("INSTALL"));
#endif
        return line(S::Ready, Tr("Ready to play"), Ready, button);
    }

    ui::Status StatusOf(SlotState state)
    {
        using S = SlotState;
        switch (state)
        {
        case S::Checking:
        case S::DownloadingTools:
        case S::Installing:
        case S::Updating:
        case S::Finishing: return ui::Status::Busy;
        case S::NoDisc:
        case S::Waiting:
        case S::Interrupted:
        case S::ReadyToInstall:
        case S::UpdateAvailable: return ui::Status::Info;
        case S::Ready:
        case S::Running: return ui::Status::Success;
        default: return ui::Status::Error; // the disc's problems, a damaged copy, a failed build
        }
    }

    ui::Icon IconOf(SlotState state)
    {
        using S = SlotState;
        switch (state)
        {
        case S::NoDisc: return ui::Icon::Disc;
        case S::ReadyToInstall: return ui::Icon::Download;
        case S::UpdateAvailable: return ui::Icon::Update;
        case S::Waiting:
        case S::Interrupted: return ui::Icon::Pause;
        case S::Running: return ui::Icon::Play;
        default: return ui::IconOf(StatusOf(state));
        }
    }

    // The game's logo (with "Skylanders" on it) once its disc has been read, else its tile: its initials on its colour, on
    // the ink line (at most GameTile across); a game not out yet: faded, no ink. Centred in the box.
    void App::DrawGameMark(ImDrawList* draw, const LauncherGameEntry& entry, ImVec2 at, ImVec2 size)
    {
        const ArtTexture* logo =
            entry.enabled ? CachedArt(entry.id, LauncherAssets::Role::Logo, int(size.x * 2.5f)) : nullptr;
        if (logo != nullptr)
        {
            const float h = std::min(size.y, size.x * GameLogoH / GameLogoW);
            DrawLogo(draw, *logo, ImVec2(at.x, at.y + (size.y - h) / 2), ImVec2(size.x, h), 1, false);
            return;
        }
        const float side = std::min({ size.x, size.y, GameTile });
        const ImVec2 min(std::round(at.x + (size.x - side) / 2), std::round(at.y + (size.y - side) / 2)),
            max(min.x + side, min.y + side), centre((min.x + max.x) / 2, (min.y + max.y) / 2);
        if (entry.enabled)
            ui::InkUnder(draw, min, max, ui::radius::Control, ui::ink::SmallOffset);
        draw->AddRectFilled(min, max, ui::Col(entry.accent, entry.enabled ? 1.0f : 0.35f), ui::radius::Control);
        if (entry.enabled)
            ui::InkEdge(draw, min, max, ui::radius::Control);
        const float letterSize = std::round(side / 3);
        ImGui::PushFont(ui::Ctx().fonts.title, letterSize);
        // The first letters of its words, two at most (SA, G, SF, SR, SW); one word: its capitals (SC).
        char letters[3] = {};
        for (const char* c = entry.name; *c != 0 && letters[1] == 0; c++)
            if (*c != '(' && (c == entry.name || c[-1] == ' ' || c[-1] == '('))
                letters[letters[0] == 0 ? 0 : 1] = *c;
        if (letters[1] == 0 && std::strchr(entry.name, ' ') == nullptr)
            for (const char* c = entry.name + 1; *c != 0 && letters[1] == 0; c++)
                if (*c >= 'A' && *c <= 'Z')
                    letters[1] = *c;
        const float width = ImGui::CalcTextSize(letters).x;
        const unsigned ink = entry.enabled ? ui::InkOn(entry.accent, BadgeInk) : BadgeInk;
        draw->AddText(ImVec2(std::round(centre.x - width / 2),
                          std::round(centre.y - ui::CapMiddle(ui::TextStyle::Display, false, letterSize))),
            Rgb(ink), letters);
        ImGui::PopFont();
    }

    void App::DrawSidebar()
    {
        // A fixed column (SidebarW wide, never resized or scrolled): the games, then the collection and the settings at the bottom.
        ImVec2 size = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(SidebarW, size.y));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Rgb(Sidebar));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::space::S, ui::space::L));
        ImGui::Begin("##sidebar", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // the rows draw their own ring (FocusRing), not ImGui's as well
        ImDrawList* draw = ImGui::GetWindowDrawList();

        // The name, ARKEYAN, and under it "Launcher" and its version: a link to Home for the pointer, not a stop for the
        // keyboard or the pad (no ring: Home is the start page, the games are the rows below); on the rows' left edge.
        const float left = ImGui::GetCursorScreenPos().x + ui::space::S;
        {
            const ImVec2 titleAt(left, ImGui::GetCursorScreenPos().y);
            const std::string line = "Launcher \xC2\xB7 v" + LauncherVersion();
            const bool beta = IsBetaVersion(LauncherVersion());
            ImGui::PushFont(ui::Ctx().fonts.title, ui::type::Title);
            const ImVec2 titleExtent = ImGui::CalcTextSize("ARKEYAN");
            ImGui::PopFont();
            const ImVec2 lineExtent = ui::TextSize(ui::TextStyle::Caption, line.c_str());
            const ImVec2 lineAt(left, titleAt.y + titleExtent.y);
            ImGui::SetCursorScreenPos(titleAt);
            // no ImGuiButtonFlags_EnableNav: the pointer's only
            if (ImGui::InvisibleButton(
                    "##home", ImVec2(std::max(titleExtent.x, lineExtent.x), titleExtent.y + lineExtent.y)))
                GoTo(Page::Home);
            const bool hovered = ImGui::IsItemHovered();
            if (hovered)
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::PushFont(ui::Ctx().fonts.title, ui::type::Title);
            draw->AddText(titleAt, ui::Col(hovered ? 0xFFFFFF : SidebarInk), "ARKEYAN");
            ImGui::PopFont();
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(draw, lineAt, ui::Col(ui::color::Dim), line.c_str());
            ui::PopText();
            if (beta) // a test build says so, beside its version
                ui::DrawBadge(draw,
                    ImVec2(lineAt.x + lineExtent.x + ui::space::XS,
                        std::round(lineAt.y + (lineExtent.y - ui::BadgeSize(Tr("Beta")).y) / 2)),
                    Tr("Beta"), ui::color::Warning);
            // Who plays (profiles_page.cpp), then the list's title and the rows.
            ImGui::SetCursorScreenPos(ImVec2(left - ui::space::S, lineAt.y + lineExtent.y + ui::space::M));
            DrawProfileButton();
            const float y = ImGui::GetCursorScreenPos().y + ui::space::S;
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(draw, ImVec2(left, y), ui::Col(ui::color::Dim), Tr("Your games"));
            ui::PopText();
            ImGui::SetCursorScreenPos(ImVec2(left - ui::space::S, y + ui::type::Caption + ui::space::XS));
        }

        // The games scroll in their own list between the header and the footer (Collection, Settings), which never move.
        const float footer = 2 * ui::height::Normal + ui::space::XXS;
        const std::vector<GameSlot*> tasks = WorkingSlots();
        const float tasksH = tasks.empty() ? 0 : TasksHeight(tasks.size()) + ui::space::S;
        float listH;
        {
            const ImVec2 listAt = ImGui::GetCursorScreenPos();
            listH = std::max(ui::height::Large, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - ui::space::L -
                                                    footer - ui::space::S - tasksH - listAt.y);
            ImGui::BeginChild("##games", ImVec2(SidebarW - 2 * ui::space::S, listH), ImGuiChildFlags_NavFlattened);
        }
        // The games: only those with a runtime can be selected. Home names the ones not out yet.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, ui::space::XXS));
        std::vector<const LauncherGameEntry*> shown;
        const std::vector<LauncherGameEntry> catalog = LauncherGameCatalog(m_config);
        for (const LauncherGameEntry& entry : catalog)
            if (entry.enabled && FindGame(entry.id) != nullptr)
                shown.push_back(&entry);
        // The rows share the list's height, but never squeeze their two lines: a small window scrolls them instead.
        // As high with the work in progress below as without: the rows stay where they are.
        const float gameRowH =
            std::clamp(std::floor((listH + tasksH) / float(std::max<size_t>(shown.size(), 1))) - ui::space::XXS,
                SidebarGameRowMinH, ui::height::Large);
        const bool listResized = std::exchange(m_sidebarTasksH, tasksH) != tasksH;
        for (const LauncherGameEntry* game : shown)
        {
            const LauncherGameEntry& entry = *game;
            ImGui::PushID(entry.id);
            // Every game has its slot: its icon and disc state show here, not just the shown one's.
            GameSlot* slot = &SlotFor(*FindGame(entry.id));
            // Selected only once the player has picked it: Play is that game's page.
            const bool selected =
                (m_page == Page::Play || GameSubPage(m_page)) && std::string_view(entry.id) == m_s->game.id;
            // "-o" while the game is set to play online (Host or Join in its Online tab), as the game shows it then.
            const std::string version = online::VersionLabel(VersionLabel(slot->game, GameVersion(*slot)),
                online::ReadGameOnline(m_config, entry.id).mode != online::Mode::Solo);
            SlotLine line = GameLine(*slot);
            const ui::Status status = StatusOf(line.state);
            // Fits the column at the smallest window too: the row cuts its lines with "..." rather than run over the edge.
            // Under the name, the state: its icon and its words on one line, on the name's left edge.
            ui::ListRowOptions options;
            // No room for both: a game ready to play shows its version, its icon says the rest.
            options.subtitle = line.state == SlotState::Ready && !version.empty() ? version.c_str() : line.text.c_str();
            options.status = &status;
            options.statusIcon = IconOf(line.state);
            options.leadWidth = GameLogoW;
            options.exactHeight = gameRowH;
            options.selected = selected;
            options.selectedColor = ReadableAccent(entry.id, 3.0f); // the game's colour, bright enough on the sidebar
            options.progress = line.progress;
            options.progressColor = StyleOf(entry.id).fill;
            options.imageWidth = GameLogoW;
            options.image = [&](ImDrawList* list, ImVec2 at, ImVec2 box) { DrawGameMark(list, entry, at, box); };
            if (ui::ListRow(entry.name, options) && !m_uninstalled)
            {
                if (std::string_view(entry.id) != m_s->game.id)
                    SelectGame(*FindGame(entry.id));
                GoTo(Page::Play);
            }
            // Opened from Home or with LB / RB, or the list just got shorter over it.
            if (selected && (std::exchange(m_sidebarGame, entry.id) != entry.id || listResized))
                ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
            if (selected && m_testPadWalk)
                m_drawn["sidebar-selected"] =
                    ImGui::GetCurrentWindow()->InnerRect.Contains(ImGui::GetCurrentContext()->LastItemData.Rect)
                        ? "whole"
                        : "cut";
            if (std::string_view(entry.id) == m_s->game.id &&
                (m_page == Page::Play || m_page == Page::Home || GameSubPage(m_page)))
                TakeFocus(FocusTo::Sidebar);
            if (m_testSidebar || m_testRunning || m_testPhone || !m_testHide.empty())
                m_drawn[std::string("sidebar:") + entry.id] = line.text;
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, ui::space::XXS));
        if (!tasks.empty())
        {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
            ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ui::space::L - footer - tasksH);
            DrawTasks(tasks);
            ImGui::PopStyleVar();
        }

        // The collection, then Settings, at the bottom of the sidebar; selected while their page is shown.
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ui::space::L - footer);
        {
            ui::ListRowOptions options;
            options.icon = ui::Icon::Chest;
            options.leadWidth = GameLogoW;
            options.selected = m_page == Page::Collection;
            if (ui::ListRow(Tr("Collection"), options))
                GoTo(options.selected ? m_backPage : Page::Collection);
            // Toys on the real portal and no game: they are edited live there.
            if (m_session.Running().empty() && m_portalToys.Running() && !m_portalToys.Current().toys.empty())
            {
                // Red when one of them waits for the player there (which progress to keep, or not read).
                const bool needs = m_s->collection->PortalNeedsYou();
                const char* word = needs ? Tr("Check") : Tr("Live");
                const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax(), badge = ui::BadgeSize(word);
                ui::DrawBadge(ImGui::GetWindowDrawList(),
                    ImVec2(max.x - ui::space::S - badge.x, std::round((min.y + max.y - badge.y) / 2)), word,
                    needs ? ui::color::Danger : ui::color::Success);
            }
            if (options.selected)
                TakeFocus(FocusTo::Sidebar);
        }
        {
            ui::ListRowOptions options;
            options.icon = ui::Icon::Gear;
            options.leadWidth = GameLogoW;
            options.selected = m_page == Page::Settings;
            if (ui::ListRow(Tr("Settings"), options))
                GoTo(options.selected ? m_backPage : Page::Settings);
            if (options.selected)
                TakeFocus(FocusTo::Sidebar);
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    // The launcher's menu: what to do next, the games as a card each (its art from the player's disc), then the games still
    // to come and the project's links.
    // "Update all" at the right of the Home title when two or more games have an update: one click updates them one after the
    // other. While it runs the game and its progress show in its place, with Cancel.
    void App::DrawUpdateAll(ImVec2 right)
    {
        // On the heading's row (height::Normal, from right.y), at the page's right edge.
        const ImVec2 back = ImGui::GetCursorScreenPos();
        const float y = right.y;
        if (UpdatingAll())
        {
            std::string text;
            float progress = -1;
            for (const auto& slot : m_slots)
                if (text.empty() && !m_updateAll.current.empty() && slot->game.id == m_updateAll.current.front())
                {
                    SlotLine line = SlotStatus(slot.get());
                    text = Tf("{}: {} ({} of {})", GameName(slot->game.id, GameNameForm::Short), line.text,
                        m_updateAll.started, m_updateAll.total);
                    progress = line.progress;
                }
            // Which game and how far (its words over a bar, centred on the button's height), then Cancel.
            const float cancelW = ui::ButtonWidth(Tr("Cancel"));
            ImGui::SetCursorScreenPos(ImVec2(right.x - cancelW, y));
            if (ui::Button(Tr("Cancel")))
                CancelUpdateAll();
            const float barH = ui::space::XS, blockH = ui::type::Caption + ui::space::XS + barH;
            const float textW = std::max(ui::TextSize(ui::TextStyle::Caption, text.c_str()).x, 160.0f);
            const ImVec2 at(
                right.x - cancelW - ui::space::M - textW, std::round(y + (ui::height::Normal - blockH) / 2));
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(ImGui::GetWindowDrawList(), at, ui::Col(ui::color::InkSoft), text.c_str());
            ui::PopText();
            ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ui::type::Caption + ui::space::XS));
            if (progress >= 0)
                ui::ProgressBar(progress, textW);
            else
                ui::IndeterminateBar(textW);
        }
        else if (GamesToUpdate() >= 2)
        {
            ui::ButtonOptions options;
            options.kind = ui::ButtonKind::Primary;
            options.icon = ui::Icon::Update; // as the main action of a game with an update
            const std::string tooltip = BuildsAllAtOnce() ? Tf("Updates {} games at once", GamesToUpdate())
                                                          : Tf("Updates {} games, two at a time", GamesToUpdate());
            options.tooltip = tooltip.c_str();
            options.disabled = !m_session.Running().empty(); // a game is running: its build can't be replaced
            ImGui::SetCursorScreenPos(ImVec2(right.x - ui::ButtonWidth(Tr("Update all"), options), y));
            if (ui::Button(Tr("Update all"), options))
                StartUpdateAll();
        }
        ImGui::SetCursorScreenPos(back);
    }

    void App::DrawHome()
    {
        constexpr const char* Project = "https://github.com/mflr0/Arkeyan-Launcher";
        constexpr const char* Discord = "https://discord.gg/ZUvxZyydnp";
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        if (CompactLayout(size))
        {
            DrawCompactHome();
            return;
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;

        std::vector<const LauncherGameEntry*> playable, later;
        const std::vector<LauncherGameEntry> catalog = LauncherGameCatalog(m_config);
        for (const LauncherGameEntry& entry : catalog)
            (entry.enabled && FindGame(entry.id) != nullptr ? playable : later).push_back(&entry);

        // The play times are files: read when Home opens, the profile changes or a game starts or stops.
        const int frame = ImGui::GetFrameCount();
        if (frame != m_homeFrame + 1 || m_homeRunning != m_session.Running() || m_homeProfile != m_profiles.active)
        {
            m_homeProfile = m_profiles.active;
            m_homeRunning = m_session.Running();
            m_homeLast = nullptr;
            m_homePlay = {};
            for (const LauncherGameEntry* entry : playable)
                if (const std::filesystem::path folder = progress::Folder(entry->id); !folder.empty())
                    if (const progress::PlayTime play = progress::ReadPlayTime(folder);
                        play.lastEnd > m_homePlay.lastEnd)
                    {
                        m_homePlay = play;
                        m_homeLast = FindGame(entry->id);
                    }
        }
        m_homeFrame = frame;

        // The top block: the game played last, else an installed one (the shown game first), else how to start.
        GameSlot* next = m_homeLast != nullptr ? &SlotFor(*m_homeLast) : nullptr;
        const bool played = next != nullptr;
        if (!played && !m_s->installed.runtime.empty())
            next = m_s;
        if (next == nullptr)
            for (const LauncherGameEntry* entry : playable)
                if (GameSlot& slot = SlotFor(*FindGame(entry->id)); !slot.installed.runtime.empty())
                {
                    next = &slot;
                    break;
                }
        // What is installed is known once the disc is read: no "Get started" in the meantime.
        if (next == nullptr)
            for (const LauncherGameEntry* entry : playable)
                if (GameSlot& slot = SlotFor(*FindGame(entry->id)); SlotStatus(&slot).state == SlotState::Checking)
                {
                    next = &slot;
                    break;
                }
        const SlotLine nextLine = next != nullptr ? SlotStatus(next) : SlotLine{};

        // The page from the top down: the next step, the games' heading, their cards, then at the foot the games still
        // to come and the project's links (beside them, or under them when the window is narrow), and the pad legend.
        const float legendH = PlayBandH(); // the pad legend's band at the foot, as on the game page
        const float bottom = std::min(origin.y + ImGui::GetContentRegionAvail().y, size.y - legendH - ui::space::M);
        const float mark = ui::height::Small;
        ui::ButtonOptions report;
        report.icon = ui::Icon::Warning;
        report.size = ui::Size::Small;
        const float reportW = ui::ButtonWidth(Tr("Report a problem"), report);
        const float linksW = reportW + 2 * (ui::space::S + mark);
        const float laterCaptionW = ui::TextSize(ui::TextStyle::Caption, Tr("Coming later")).x;
        float laterW = later.empty() ? 0 : laterCaptionW;
        for (const LauncherGameEntry* entry : later)
            laterW += ui::space::S + ui::TagWidth(entry->name);
        // Narrow: the tags on their own lines over the links, wrapped to the page's width. Each tag's x from the page's
        // left edge, and its line.
        const bool laterAbove = laterW > width - linksW - ui::space::L;
        std::vector<ImVec2> tagAt;
        int laterLines = 1;
        for (float x = laterCaptionW + ui::space::S; const LauncherGameEntry* entry : later)
        {
            const float w = ui::TagWidth(entry->name);
            if (laterAbove && x + w > width)
            {
                laterLines++;
                x = 0;
            }
            tagAt.emplace_back(x, float(laterLines - 1));
            x += w + ui::space::S;
        }
        const float footerTop = bottom - ui::height::Normal;
        const float laterH = float(laterLines) * ui::height::Small + float(laterLines - 1) * ui::space::XS;
        const float laterTop = laterAbove ? footerTop - ui::space::M - laterH
                                          : std::round(footerTop + (ui::height::Normal - ui::height::Small) / 2);
        const float gridBottom = (laterAbove && !later.empty() ? laterTop : footerTop) - ui::space::L;

        // The cards: GameCardColumns a row; the painting's strip and the next step's card share the height (SplitHome).
        constexpr size_t Columns = ui::GameCardColumns;
        const float gap = ui::space::L;
        const size_t rows = std::max<size_t>((playable.size() + Columns - 1) / Columns, 1);
        const float cardW = std::floor((width - gap * float(Columns - 1)) / float(Columns));
        const float band = ui::GameCardBandHeight();
        const float headingH = ui::height::Normal; // the heading's row: as high as Update all
        const float flexible = gridBottom - origin.y -
                               (ui::space::L + headingH + ui::space::M + float(rows) * band + float(rows - 1) * gap);
        const ui::HomeHeights heights = ui::SplitHome(flexible, rows, std::round(cardW / 2));
        const float heroH = heights.hero, strip = heights.strip;

        // The next step: the game played last, an installed one or how to start, and its action.
        ui::HeroCardOptions hero;
        std::string title, detail;
        const ArtTexture* heroLogo = nullptr;
        if (next != nullptr)
        {
            if (const ArtTexture* art = CachedArt(next->game.id, LauncherAssets::Role::HeroBackground, BackdropArtW))
            {
                hero.art = Ref(art->texture);
                SDL_GetTextureSize(art->texture, &hero.artSize.x, &hero.artSize.y);
                hero.artDim = ArtDim;
            }
            heroLogo = CachedArt(next->game.id, LauncherAssets::Role::Logo, 0);
        }
        hero.heading = next == nullptr ? Tr("Get started") : played ? Tr("Continue") : nextLine.text.c_str();
        ui::MainActionOptions action;
        std::string label;
        if (next == nullptr)
        {
#if defined(__ANDROID__)
            hero.sentence = Tr("Choose your .iso.");
#else
            hero.sentence = Tr("Drop an .iso here, or choose the folder with your discs.");
#endif
            detail = Tr("1. Choose a disc   2. Install   3. Play");
#if defined(__ANDROID__)
            label = Tr("Choose a disc");
#else
            label = Tr("Choose your discs");
#endif
            action.icon = ui::Icon::Disc;
        }
        else
        {
            hero.series = "Skylanders";
            title = GameTitle(next->game);
            hero.name = title.c_str();
            if (heroLogo != nullptr)
            {
                hero.logo = [&](ImVec2 at, ImVec2 box) { DrawLogo(draw, *heroLogo, at, box, 1, false); };
                hero.logoAspect = heroLogo->aspect;
            }
            if (played)
                detail = Tf("{} played", FormatPlayTime(m_homePlay.totalSeconds)) + " \xC2\xB7 " +
                         Tf("Last played: {}", FormatLastPlayed(m_homePlay.lastEnd, int64_t(std::time(nullptr))));
            label = nextLine.button;
            action.enabled = nextLine.buttonEnabled;
            if (const char* blocked = PlayBlocked(); blocked != nullptr && !Installing(*next) && !action.enabled)
                detail = blocked;
            action.style = &StyleOf(next->game.id);
            action.icon = next->disc != DiscState::Ready ? ui::Icon::Disc
                          : NeedsInstall(*next)          ? ui::Icon::Download
                          : UpdateAvailable(*next)       ? ui::Icon::Update
                                                         : ui::Icon::Play;
        }
        hero.detail = detail.c_str();
        action.label = label.c_str();
        action.gear = false;
        action.width = std::min(ui::height::MainWidth, std::floor(width * ui::HeroActionShare));
        // Player 1's figure in that game's Toy Box, over the action: a click chooses another (the Toy Box window while
        // the game runs).
        bool figure = false;
        const std::string figureTip = Tf("Choose a figure for {}", Tr("Player 1"));
        if (const collection::Game* toys =
                next != nullptr ? collection::Catalogue::Get().FindGame(next->game.id) : nullptr;
            toys != nullptr && !toys->seats.empty())
        {
            hero.asideSide = ui::height::Normal;
            hero.aside = [&](ImVec2 at, float side) {
                figure = next->collection->PlayerOneButton(next->game.id, at, side, figureTip.c_str());
            };
        }
        const ImVec2 actionAt =
            ui::HeroCard(origin, ImVec2(width, heroH), ImVec2(action.width, ui::height::Main), hero);
        ImGui::SetCursorScreenPos(actionAt);
        const bool act = ui::MainAction(action).hit == ui::MainActionHit::Main;
        if (action.enabled)
            TakeFocus(FocusTo::Page);
        if (figure)
        {
            if (next != m_s)
                SelectGame(next->game);
            if (m_session.Running() == m_s->game.id)
                OpenToyboxWindow();
            else
            {
                m_s->collection->ChooseSeat(0);
                GoTo(Page::Collection);
            }
            return;
        }
        if (act && next == nullptr)
        {
            if (Installing()) // as a dropped disc: the install is using this game's
            {
                Toast(Tr("Wait for the installation to finish"));
                return;
            }
#if defined(__ANDROID__)
            const std::string path = ChooseIsoDialog(m_window, m_s->game, "", Tr("Choose a disc"));
            if (!path.empty())
            {
                m_homeDisc = path;
                GoTo(Page::Play);
                StartVerify(path);
            }
#else
            if (!m_discScan.running)
                SDL_ShowOpenFolderDialog(FolderAnswer::Chosen, &g_discsFolder, m_window, nullptr, false);
#endif
            return;
        }
        if (act)
        {
            if (next != m_s)
                SelectGame(next->game);
            GoTo(Page::Play);
            // The game page's main action (DrawPlayAction).
            if (m_s->disc == DiscState::Verifying)
                return; // its first visit reads the disc
            if (m_s->disc != DiscState::Ready)
                Browse();
            else if (NeedsInstall() || UpdateAvailable())
                StartInstall();
            else
                PlayNow();
            return;
        }

        // "Games", and Update all on its row's right.
        const float headingTop = origin.y + heroH + ui::space::L;
        ImGui::PushFont(ui::Ctx().fonts.bold, ui::type::Title);
        ui::DrawText(draw,
            ImVec2(origin.x, std::round(headingTop + headingH / 2 - ui::CapMiddle(ui::TextStyle::Title))),
            ui::Col(ui::color::Ink), Tr("Games"));
        ImGui::PopFont();
        DrawUpdateAll(ImVec2(origin.x + width, headingTop));

        // The playable games: a card each, the game's painting in its strip, its name and state under it.
        const ImVec2 row(origin.x, headingTop + headingH + ui::space::M);
        const ImVec2 cardSize(cardW, strip + band);
        for (size_t i = 0; i < playable.size(); i++)
        {
            const LauncherGameEntry& entry = *playable[i];
            const ImVec2 at(
                row.x + float(i % Columns) * (cardW + gap), row.y + float(i / Columns) * (cardSize.y + gap));
            ImGui::PushID(entry.id);
            const ui::GameCardState state = ui::GameCardButton("##card", at, cardSize);
            if (state.pressed)
            {
                if (std::string_view(entry.id) != m_s->game.id)
                    SelectGame(*FindGame(entry.id));
                GoTo(Page::Play);
            }
            if (!action.enabled && std::string_view(entry.id) == m_s->game.id) // the main action can't take the focus
                TakeFocus(FocusTo::Page);
            ImGui::PopID();

            const SlotLine line = GameLine(SlotFor(*FindGame(entry.id)));
            ui::GameCardOptions card = GameCardOf(entry, line);
            if (const ArtTexture* logo = CachedArt(entry.id, LauncherAssets::Role::Logo, 640))
                card.logo = [&, logo](
                                ImVec2 logoAt, ImVec2 logoSize) { DrawLogo(draw, *logo, logoAt, logoSize, 1, false); };
            ui::DrawGameCard(at, cardSize, state, card);
            if (m_testSidebar)
                m_drawn[std::string("home:") + entry.id] = line.text;
        }

        // The games still to come: a caption and a tag each, in their colours, quietly.
        if (!later.empty())
        {
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(draw,
                ImVec2(origin.x, std::round(laterTop + ui::height::Small / 2 - ui::CapMiddle(ui::TextStyle::Caption))),
                ui::Col(ui::color::Dim), Tr("Coming later"));
            ui::PopText();
            for (size_t i = 0; i < later.size(); i++)
            {
                ImGui::SetCursorScreenPos(
                    ImVec2(origin.x + tagAt[i].x, laterTop + tagAt[i].y * (ui::height::Small + ui::space::XS)));
                ui::Tag(later[i]->name, later[i]->accent);
            }
        }

        // The project's links, bottom right: Report a problem, the Discord mark and the GitHub mark.
        const ImVec2 githubAt(origin.x + width - mark, footerTop);
        const ImVec2 discordAt(githubAt.x - ui::space::S - mark, footerTop);
        ImGui::SetCursorScreenPos(ImVec2(discordAt.x - ui::space::S - reportW, footerTop));
        if (ui::Button(Tr("Report a problem"), report))
            OpenProblemReport();
        ImGui::SetCursorScreenPos(discordAt);
        ui::IconButtonOptions discord;
        discord.size = ui::Size::Small;
        discord.image = m_discord != nullptr ? Ref(m_discord) : ImTextureRef();
        if (ui::IconButton("##discord", ui::Icon::External, Tr("Arkeyan Launcher on Discord"), discord))
            SDL_OpenURL(Discord);
        ImGui::SetCursorScreenPos(githubAt);
        ui::IconButtonOptions github;
        github.size = ui::Size::Small;
        github.image = m_github != nullptr ? Ref(m_github) : ImTextureRef();
        if (ui::IconButton("##github", ui::Icon::Info, Tr("Arkeyan Launcher on GitHub"), github))
            SDL_OpenURL(Project);
        if (legendH > 0)
        {
            // Over the page's padding, edge to edge.
            const ImVec2 window = ImGui::GetWindowPos();
            ImGui::PushClipRect(window, ImVec2(window.x + ImGui::GetWindowWidth(), size.y), false);
            ImGui::SetCursorScreenPos(ImVec2(window.x, size.y - legendH));
            ui::PageLegend(Tr("Back"), ImGui::GetWindowWidth(), true);
            ImGui::PopClipRect();
        }
    }

    float App::PlayBandH() const { return ui::Ctx().glyphs != ui::Glyphs::Keyboard ? ui::height::Normal : 0.0f; }

    void App::DrawPlay()
    {
        RefreshProgress();
        if (m_testHero)
        {
            m_testHeroControls.clear();
            ui::Ctx().testNavigationItems = &m_testHeroControls;
        }
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImVec2 available = ImGui::GetContentRegionAvail();
        ui::NavColumn(0); // the actions; the portal is column 1
        const float margin = ui::space::XL;
        const float left = position.x + margin;
        const float innerW = available.x - 2 * margin;
        const float panelW = std::clamp(innerW * 0.32f, ui::hero::PanelMinWidth, ui::hero::PanelWidth);
        const float leftW = innerW - panelW - ui::space::L;
        const float foot = position.y + available.y - margin - PlayBandH();
        const SlotLine state = SlotStatus(m_s);
        if (m_testSidebar)
            m_drawn["button"] = state.button + (state.buttonEnabled ? "" : " (off)");
        const bool running = state.state == SlotState::Running;
        const bool stopping = running && m_session.Stopping();
        const bool showGame =
            running && (m_testHero ? LauncherEnv("ARKEYAN_LAUNCHER_TEST_HERO_WINDOW") == nullptr ||
                                         std::string_view(LauncherEnv("ARKEYAN_LAUNCHER_TEST_HERO_WINDOW")) != "0"
                                   : m_session.CanShow());
        const bool installing = Installing() || (m_testHero && m_testHeroState == 2);
        const bool noDisc = state.state == SlotState::NoDisc;
        const bool ready = m_s->disc == DiscState::Ready;
        const bool verifying = state.state == SlotState::Checking;
        const bool install = ready && NeedsInstall();
        if (install)
            StartGpuCheck();
        const bool update = ready && !install && UpdateAvailable();
        if ((installing || m_s->installView) &&
            ui::PadAction(ui::PadButton::West, m_s->installLog ? Tr("Hide details") : Tr("Show details")))
        {
            m_s->installLog = !m_s->installLog;
            RequestFocus(FocusTo::Page);
        }
        const bool detailed = m_s->installView && (!installing || m_s->installLog);
        const PlayState play{ state, running, stopping, showGame, installing, noDisc, ready, verifying, install, update,
            detailed };
        const bool compact = panelW < ui::hero::PanelWidth;
        const collection::Game* figures = collection::Catalogue::Get().FindGame(m_s->game.id);
        const float panelH = noDisc ? (compact ? ui::hero::CompactStepsHeight : ui::hero::StepsHeight)
                                    : std::max(compact ? ui::hero::CompactPanelHeight : ui::hero::PanelHeight,
                                          CollectionPage::HeroPortalHeight(figures ? figures->seats.size() : 0));

        // One lower edge for the portal and the commands; the painting remains visible between the columns.
        float hintH = 2 * ui::type::Body + ui::space::XS;
        if (!m_testHero && m_s->disc == DiscState::Failed)
        {
            // The disc's message can run to several lines, and a button may follow it (two with an update to remove).
            const std::string more = EditionText();
            const std::string text = m_s->check.message + "\n" + more;
            ui::PushText(more.empty() ? ui::TextStyle::Caption : ui::TextStyle::Body);
            hintH = std::max(hintH, ImGui::CalcTextSize(text.c_str(), nullptr, false, leftW).y +
                                        (UpdateFolder().empty() ? 1 : 2) * (ui::height::Normal + ui::space::XS) +
                                        ui::space::XS);
            ui::PopText();
        }
        const float pillY = foot - PickerH - hintH - ui::space::M;
        // The same rows running or not (the logo, the status and the button do not move when the game starts): the running
        // game's hint takes the pickers' row.
        const float buttonY =
            pillY - ui::space::M - (installing ? 2 * ui::height::Normal + ui::space::L : ui::height::Main);
        const float statusY = buttonY - ui::space::L - ui::type::Body;
        const ArtTexture* logo = m_testHeroNoArt ? nullptr
                                 : m_s->logo     ? &m_s->logo
                                                 : CachedArt(m_s->game.id, LauncherAssets::Role::Logo, 0);
        const float titleW = std::min(leftW, ui::hero::TitleWidth);
        const std::string title = GameTitle(m_s->game);
        // A short page (a phone's) takes the title down to the room above the status, under the page's top.
        const float titleH =
            std::min(logo != nullptr ? ui::hero::LogoHeight : ui::HeroHeadingHeight(titleW, title.c_str()),
                statusY - ui::space::M - position.y - ui::space::S);
        const ImVec2 titleAt(left, statusY - ui::space::M - titleH);
        if (m_testPhone)
            m_drawn["play-title"] = fmt::format("{},{}", titleAt.x, titleAt.y - position.y);
        if (!detailed)
        {
            const std::string status =
                DrawPlayHeading(play, logo, titleAt, ImVec2(titleW, titleH), ImVec2(left, statusY), leftW);

            if (installing)
                DrawHeroInstall(ImVec2(left, buttonY), leftW);
            else
                DrawPlayAction(play, ImVec2(left, buttonY), leftW, status);
        }
        else
            DrawInstall(ImVec2(left, position.y + margin), ImVec2(leftW, pillY - position.y - margin - ui::space::M));

        DrawPlayPickers(running, ImVec2(left, pillY), leftW);

        DrawPlayHint(play, ImVec2(left, pillY), leftW);

        DrawPlayDiscActions(play, ImVec2(left, position.y + margin), leftW, pillY);

        ui::NavColumn(1);
        if (noDisc)
            DrawHeroSteps(ImVec2(left + leftW + ui::space::L, foot - panelH), ImVec2(panelW, panelH));
        else
            m_s->collection->DrawHeroPortal(
                ImVec2(left + leftW + ui::space::L, foot - panelH), ImVec2(panelW, panelH), running);
        if (m_testInstall)
        {
            const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
            m_drawn["install-panel-rect"] = fmt::format("{},{},{},{}", min.x, min.y, max.x, max.y);
        }

        DrawPlayProgress(position, available);
        // Y: the game's settings, as the gear beside the main action (none while the game runs).
        if (!running && ui::PadAction(ui::PadButton::North, Tr("Game settings")))
            GoTo(Page::GameSettings);
        if (ui::Ctx().glyphs != ui::Glyphs::Keyboard)
        {
            ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + available.y - ui::height::Normal));
            ui::PageLegend(Tr("Back"), available.x, true);
        }
        ui::NavColumn(-1);
        ui::Ctx().testNavigationItems = nullptr;
    }

    std::string App::DrawPlayHeading(
        const PlayState& play, const ArtTexture* logo, ImVec2 titleAt, ImVec2 titleSize, ImVec2 at, float leftW)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float left = at.x, statusY = at.y;
        const float titleW = titleSize.x, titleH = titleSize.y;
        const std::string title = GameTitle(m_s->game);
        if (logo != nullptr)
        {
            const float logoW = std::min(leftW, titleH * logo->aspect);
            DrawHeroLogo(draw, *logo, titleAt, ImVec2(logoW, titleH));
        }
        else
            ui::HeroHeading(draw, titleAt, ImVec2(titleW, titleH), "Skylanders", title.c_str());

        std::string status = play.running ? Tr("Playing now") : play.slot.text;
        if (play.running)
        {
            const uint64_t now = SDL_GetTicks();
            const uint64_t seconds = m_testHero ? 42 : (now - std::min(now, m_sessionStart)) / 1000;
            status = m_online.with.empty()
                         ? Tf("Playing now · {} this session", fmt::format("{}:{:02}", seconds / 60, seconds % 60))
                         : Tf("Online with {}", m_online.with);
        }
        if (play.stopping)
            status = Tr("Stopping...");
        if (play.installing)
        {
            const InstallChecklist list =
                MakeInstallChecklist(m_testHero ? m_testHeroProgress : InstallSnapshot(), SDL_GetTicks(), m_s->game.id);
            const std::string eta = InstallTimeLeft(list.etaMs);
            if (!eta.empty())
                status = Tf("Installing · {}", eta);
        }
        if (play.slot.state == SlotState::Ready && m_progress.play.totalSeconds > 0)
        {
            status = Tf("Ready · {} played", FormatPlayTime(m_progress.play.totalSeconds));
            if (m_progress.play.lastEnd > 0)
                status += " · " +
                          Tf("Last played: {}", FormatLastPlayed(m_progress.play.lastEnd, int64_t(std::time(nullptr))));
        }
        const char* blocked = play.slot.state == SlotState::Ready && !play.slot.buttonEnabled ? PlayBlocked() : nullptr;
        if (blocked != nullptr)
            status = blocked;
        ImGui::SetCursorScreenPos(ImVec2(left, statusY));
        if (play.running)
        {
            draw->AddCircleFilled(ImVec2(left + ui::icon::Small / 2, statusY + ui::CapMiddle(ui::TextStyle::Body)),
                ui::icon::Small / 4, ui::Col(ui::color::Success));
            ImGui::SetCursorScreenPos(ImVec2(left + ui::icon::Small + ui::space::XS, statusY));
            ui::Text(ui::TextStyle::Body, status.c_str(), ui::color::InkSoft, -1);
        }
        else
            ui::StatusLine(blocked != nullptr ? ui::Status::Info : StatusOf(play.slot.state), status.c_str(), leftW,
                blocked != nullptr ? ui::Icon::Pause : IconOf(play.slot.state)); // the sidebar's and Home's icon

        return status;
    }

    void App::DrawPlayAction(const PlayState& play, ImVec2 at, float leftW, const std::string& status)
    {
        const float left = at.x, buttonY = at.y;
        // Online set up in the game's Online tab: PLAY says what it does, opening a room or joining the friend's.
        const bool plainPlay = !play.running && play.ready && !play.install && !play.update && !play.installing &&
                               !play.verifying && !play.noDisc && !m_s->installed.runtime.empty();
        const online::Mode onlineMode =
            plainPlay ? online::ReadGameOnline(m_config, m_s->game.id).mode : online::Mode::Solo;
        const char* label = play.running                       ? Tr("Stop")
                            : onlineMode == online::Mode::Host ? Tr("HOST A ROOM")
                            : onlineMode == online::Mode::Join ? Tr("JOIN A ROOM")
                                                               : play.slot.button.c_str();
        MainAction action{ label, play.slot.buttonEnabled && !m_testButtonsOff };
        action.icon = play.running   ? ui::Icon::Stop
                      : play.noDisc  ? ui::Icon::Disc
                      : play.install ? ui::Icon::Download
                      : play.update  ? ui::Icon::Update
                                     : ui::Icon::Play;
        action.danger = play.running;
        action.width = ActionWidth(leftW);
        ui::ButtonOptions showOptions;
        showOptions.size = ui::Size::Large;
        showOptions.icon = ui::Icon::Monitor;
        showOptions.overArt = true;
        if (play.running)
        {
            action.enabled = (m_testHero || m_session.Ours()) && !play.stopping && !m_testButtonsOff;
            action.width = std::min(ui::height::MainWidth, leftW);
            if (play.showGame)
                action.width = std::min(
                    ui::height::MainWidth, leftW - ui::space::S - ui::ButtonWidth(Tr("Show the game"), showOptions));
        }
        if (play.verifying)
        {
            action.progress = m_s->verify.progress;
            action.indeterminate = m_s->verify.progress >= 0.97f;
        }
        const MainActionHit hit = DrawMainAction(ImVec2(left, buttonY), action);
        const ImVec2 actionMin = ImGui::GetItemRectMin(), actionMax = ImGui::GetItemRectMax();
        if (m_testRunning || m_testHero)
        {
            m_drawn["hero-main"] = std::string(action.label) + (action.enabled ? "" : " (off)");
            m_drawn["hero-show"] = play.showGame ? "shown" : "hidden";
            m_drawn["hero-status"] = status;
            m_drawn["hero-gear"] = play.running && m_testGearAt.x < 0 ? "hidden" : "shown";
        }
        if (hit == MainActionHit::Settings)
            GoTo(Page::GameSettings);
        else if (hit == MainActionHit::Main && !m_testHero)
        {
            if (play.running)
                m_session.Stop(SDL_GetTicks());
            else if (!play.ready)
                Browse();
            else if (play.install || play.update)
                StartInstall();
            else if (onlineMode != online::Mode::Solo)
                StartOnline();
            else
                PlayNow();
        }
        if (play.showGame)
        {
            ImGui::SetCursorScreenPos(ImVec2(left + action.width + ui::space::S, buttonY));
            if (ui::Button(Tr("Show the game"), showOptions) && !m_testHero)
                if (!m_session.Show())
                    Toast(Tr("Couldn't show the game window."), ui::ToastKind::Error);
            if (m_testHero || m_testRunning)
            {
                const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                m_drawn["hero-aligned"] =
                    min.y == actionMin.y && max.y == actionMax.y && max.x <= left + leftW && min.x > left + action.width
                        ? "yes"
                        : "no";
            }
        }
    }

    void App::DrawPlayPickers(bool running, ImVec2 at, float leftW)
    {
        const float left = at.x, pillY = at.y;
        // One game, several consoles' editions, each with its own disc, build and saves: the page shows the one picked.
        // Those to come are listed too, greyed out.
        const auto editions = Editions(m_s->game, m_config);
        const std::string_view first = FirstEdition(m_s->game);
        std::vector<GamePlatform> later;
        for (const GameInfo& each : g_games)
            if (each.editionOf != nullptr && first == each.editionOf && FindEnabledGame(each.id, m_config) == nullptr)
                later.push_back(each.platform);
        std::ranges::copy(PlannedConsoles(first), std::back_inserter(later));
        const bool pickEdition = editions.size() + later.size() > 1;
        const std::string edition = std::string(ConsoleName(m_s->game.platform)) + "##edition";
        const ui::ButtonOptions editionPicker{ .trailing = ui::Icon::ChevronDown, .overArt = true, .spread = true };
        const float editionW = ui::ButtonWidth(edition.c_str(), editionPicker);
        const float width =
            !pickEdition ? ActionWidth(leftW) : std::min(ActionWidth(leftW), leftW - ui::space::S - editionW);
        if (m_testHero || m_testRunning)
            m_drawn["hero-pickers"] = running ? "hidden" : "shown";
        if (!running && m_s->game.platform != GamePlatform::Android) // every controller moves its one pointer
        {
            // These are the same device choices as in Settings.
            const std::string device = CurrentDevice();
            const std::string label = DeviceLabel();
            const std::string pickerId = label + "##controller";
            const std::string pickerTip = Tf("Controller: {}", label) + "\n" + GamepadsLine();
            ui::ButtonOptions picker;
            picker.icon = ui::Icon::Gamepad;
            picker.trailing = ui::Icon::ChevronDown;
            picker.width = width;
            picker.spread = true;
            picker.overArt = true;
            picker.tooltip = pickerTip.c_str();
            // The controller picker: its caption, then what the game listens to as a select, a menu of the choices above it.
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(
                ImGui::GetWindowDrawList(), ImVec2(left, pillY), ui::Col(ui::color::InkSoft), Tr("Controller"));
            ui::PopText();
            ImGui::SetCursorScreenPos(ImVec2(left, pillY + PickerH - ui::height::Normal));
            const bool open = ui::Button(pickerId.c_str(), picker) || m_testControllers;
            if (m_testInstall)
            {
                const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                m_drawn["install-controller-rect"] = fmt::format("{},{},{},{}", min.x, min.y, max.x, max.y);
            }
            if (open)
            {
                m_testControllers = false;
                RefreshGamepads();
                // Anchored on the caption and the select together: the menu above covers neither.
                ImGui::SetCursorScreenPos(ImVec2(left, pillY));
                ImGui::Dummy(ImVec2(width, PickerH));
                ui::OpenMenu("##controllers", { .above = true });
            }
            // The choices, the one in use checked.
            if (ui::BeginMenu("##controllers"))
            {
                for (const Choice& choice : DeviceChoices)
                    if (ui::MenuItem((std::string(Tr(choice.label)) + "##" + choice.value).c_str(),
                            { .checked = device == choice.value }))
                        SetDevice(choice.value);
                ui::EndMenu();
            }
        }
        if (!running && pickEdition)
        {
            const float x = left + width + ui::space::S;
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(ImGui::GetWindowDrawList(), ImVec2(x, pillY), ui::Col(ui::color::InkSoft), Tr("Edition"));
            ui::PopText();
            ImGui::SetCursorScreenPos(ImVec2(x, pillY + PickerH - ui::height::Normal));
            if (ui::Button(edition.c_str(), editionPicker) || std::exchange(m_testEditions, false))
            {
                ImGui::SetCursorScreenPos(ImVec2(x, pillY));
                ImGui::Dummy(ImVec2(editionW, PickerH));
                ui::OpenMenu("##editions", { .above = true });
            }
            if (ui::BeginMenu("##editions"))
            {
                for (const GameInfo* each : editions)
                {
                    const SlotLine line = SlotLineOf(&SlotFor(*each));
                    const std::string console = ConsoleName(each->platform);
                    // The text moves with the work: "###" keeps the item the same one.
                    const std::string label =
                        (line.progress >= 0 ? console + " · " + line.text : console) + "###" + each->id;
                    if (ui::MenuItem(label.c_str(), { .checked = each == &m_s->game }) && each != &m_s->game)
                        SelectGame(*each);
                }
                for (const GamePlatform each : later)
                    ui::MenuItem(
                        (std::string(ConsoleName(each)) + " · " + Tr("Coming later")).c_str(), { .disabled = true });
                ui::EndMenu();
            }
        }
    }

    void App::DrawPlayDiscError(float left, float leftW)
    {
        const std::string more = EditionText();
        const ui::TextStyle style = more.empty() ? ui::TextStyle::Caption : ui::TextStyle::Body;
        ui::Text(style, m_s->check.message.c_str(), ui::color::Danger, leftW);
        if (!UpdateFolder().empty()) // the game may only be missing its update
        {
            ImGui::SetCursorScreenPos(ImVec2(left, ImGui::GetCursorScreenPos().y));
            if (ui::Button(Tr("Remove the update")))
                SetUpdateFolder({});
        }
        if (const GameInfo* other = FindEnabledGame(m_s->check.otherGame, m_config);
            other != nullptr && m_s->check.status == GameSourceStatus::WrongGame)
        {
            ImGui::SetCursorScreenPos(ImVec2(left, ImGui::GetCursorScreenPos().y));
            if (ui::Button(Tf("Use it for {}", other->name).c_str(), { .kind = ui::ButtonKind::Primary }))
                UseDiscForOtherGame();
        }
        if (!more.empty())
        {
            ImGui::SetCursorScreenPos(ImVec2(left, ImGui::GetCursorScreenPos().y));
            ui::Text(style, more.c_str(), ui::color::InkSoft, leftW);
            ImGui::SetCursorScreenPos(ImVec2(left, ImGui::GetCursorScreenPos().y));
            DrawAskEdition({ .kind = ui::ButtonKind::Primary, .icon = ui::Icon::External });
        }
    }

    std::string App::AskEditionLabel() const
    {
        return (!m_s->editionJob.Running() ? std::string(Tr("Ask for this version"))
                   : m_s->game.platform == GamePlatform::WiiU || m_s->game.platform == GamePlatform::N3DS
                       ? std::string(Tr("Reading the file"))
                       : Tf("Reading your disc… {}", ui::FormatPercent(m_s->editionJob.Fraction()))) +
               "##ask";
    }

    void App::AskEdition()
    {
        if (!m_s->editionJob.Running())
            m_s->editionJob.Start(m_s->discPath, m_s->check.discDetails, UpdateFolder());
    }

    void App::DrawAskEdition(ui::ButtonOptions options)
    {
        options.loading = m_s->editionJob.Running();
        if (ui::Button(AskEditionLabel().c_str(), options))
            AskEdition();
    }

    // The disc is read: the file is saved and its folder shown, and the form opens, filled in, to drop it in.
    void App::FinishEditionFile()
    {
        const std::optional<EditionFile> file = m_s->editionJob.Take();
        if (!file || file->text.empty()) // empty: another disc was chosen meanwhile
            return;
        const SavedReport saved =
            SaveProblemReportText(file->text, true, fmt::format("ArkeyanLauncher-disc-version-{}.txt", m_s->game.id));
        if (saved.file.empty())
        {
            Toast(Tr("Couldn't save the report"), ui::ToastKind::Error);
            return;
        }
        m_s->editionFile = datadir::Text(saved.file.filename());
        if (m_s->check.untested) // its page keeps its own texts
            Toast(Tf("Add {} to the GitHub form before you send it.", m_s->editionFile));
        SDL_SetClipboardText(file->summary.c_str()); // a form that opens empty can still be filled in
        SDL_OpenURL(EditionIssueUrl(m_s->game, file->summary).c_str());
    }

    // Under a refused edition's message: the languages of the disc, then what its button does. Empty for any other disc.
    std::string App::EditionText() const
    {
        if (m_s->check.status != GameSourceStatus::WrongVersion || m_s->check.discDetails.empty())
            return {};
        std::string held;
        if (!m_s->check.languages.text.empty())
            for (const Choice& choice : ChoicesOnDisc(AllLanguageChoices, m_s->check.languages.text))
                held += (held.empty() ? "" : ", ") + std::string(Tr(choice.label));
        return (held.empty() ? "" : Tf("Languages of your disc: {}", held) + "\n") +
               (m_s->editionFile.empty()
                       ? Tr("You can ask for it on GitHub, with a file the launcher makes from your disc.")
                       : Tf("Add {} to the GitHub form before you send it.", m_s->editionFile));
    }

    void App::DrawPlayHint(const PlayState& play, ImVec2 at, float leftW)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float left = at.x, pillY = at.y;
        ImGui::SetCursorScreenPos(ImVec2(
            left, play.running ? std::round(pillY + (PickerH - ui::type::Body) / 2) : pillY + PickerH + ui::space::M));
        if (play.noDisc)
            ui::Text(ui::TextStyle::Body,
#if defined(__ANDROID__)
                m_s->game.platform == GamePlatform::Wii       ? Tr("Choose your .rvz.")
                : m_s->game.platform == GamePlatform::Android ? Tr("Choose your .xapk.")
                                                              : Tr("Choose your .iso."),
#else
                m_s->game.platform == GamePlatform::Wii
                    ? (AnyEditionTaken() ? Tr("Or drop your .rvz or your 3DS file on this window.")
                                         : Tr("Or drop your .rvz on this window."))
                : m_s->game.platform == GamePlatform::WiiU
                    ? Tr("Or drop your .wua or the game's folder on this window.")
                : m_s->game.platform == GamePlatform::Android ? Tr("Or drop your .xapk on this window.")
                : m_s->game.platform == GamePlatform::N3DS    ? Tr("Or drop your 3DS file on this window.")
                : AnyEditionTaken() && EditionOn(GamePlatform::WiiU) && EditionOn(GamePlatform::N3DS)
                    ? Tr("Or drop your .iso, your .wua, your Wii U game's folder or your 3DS file on this window.")
                : AnyEditionTaken() && EditionOn(GamePlatform::WiiU)
                    ? Tr("Or drop your .iso, your .wua or your Wii U game's folder on this window.")
                : AnyEditionTaken() ? Tr("Or drop your .iso or your 3DS file on this window.")
                                    : Tr("Or drop your .iso on this window."),
#endif
                ui::color::InkSoft, leftW);
        // Without a portal yet, a phone game has nothing to say while it installs or runs.
        else if ((play.installing || play.running) && m_s->game.platform == GamePlatform::Android)
            ImGui::Dummy(ImVec2(leftW, 0));
        else if (play.installing)
            ui::Text(ui::TextStyle::Body, Tr("You can set up your portal while you wait."), ui::color::InkSoft, leftW);
        else if (play.running)
        {
            const std::string shown = Tf("Toy Box in the game: {}, or {} on a controller.",
                KeyDisplayName(ToyboxKeyName(m_config, ToyboxKeys()[0])),
                ToyboxPadName(m_config, ToyboxPads()[1], PadFamilyNow()));
            const char* hint = shown.c_str();
            const float hintSize = ui::FitSize(ui::Ctx().fonts.text, ui::type::Body, hint, leftW);
            ImGui::PushFont(ui::Ctx().fonts.text, hintSize);
            ui::DrawText(draw, ImGui::GetCursorScreenPos(), ui::Col(ui::color::InkSoft), hint);
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(leftW, hintSize));
        }
        else if (!m_testHero && m_s->disc == DiscState::Failed)
        {
            DrawPlayDiscError(left, leftW);
        }
        else if (play.update && !play.installing && play.slot.buttonEnabled)
        {
            const float rowY = ImGui::GetCursorScreenPos().y;
            float buttonX = left;
            if (const GameUpdate* pending = PendingUpdate(*m_s); pending != nullptr && !play.detailed)
            {
                std::string size;
                if (KitNeedsFetch(*m_s))
                {
                    const ReleaseInfo kit = m_updates.Snapshot().kit;
                    if (const ReleaseAsset* asset = FindAsset(kit, KitAssetName()); asset != nullptr && asset->size > 0)
                        size = LauncherFormatSize(asset->size);
                }
                const std::string version = VersionLabel(m_s->game, pending->version);
                const std::string offer = size.empty()
                                              ? Tf("{} · ~{} min", version, InstallMinutesFor(m_s->game.id))
                                              : Tf("{} · {} · ~{} min", version, size, InstallMinutesFor(m_s->game.id));
                // On the button's middle, the button after it.
                ImGui::SetCursorScreenPos(
                    ImVec2(left, std::round(rowY + ui::height::Small / 2 - ui::CapMiddle(ui::TextStyle::Caption))));
                ui::Text(ui::TextStyle::Caption, offer.c_str(), ui::color::InkSoft);
                buttonX = left + ui::TextSize(ui::TextStyle::Caption, offer.c_str()).x + ui::space::XS;
            }
            ImGui::SetCursorScreenPos(ImVec2(buttonX, rowY));
            if (ui::Button(Tr("Play without updating"),
                    { .kind = play.detailed ? ui::ButtonKind::Secondary : ui::ButtonKind::Ghost,
                        .size = ui::Size::Small,
                        .overArt = true }) ||
                m_testPlayWithout)
            {
                m_testPlayWithout = false;
                m_s->skipUpdate = true;
                if (play.detailed)
                    m_s->installView = false;
            }
        }
        else if (play.ready && !play.running && !play.detailed && ShowsVersion(*m_s))
        {
            // The update is the player's choice: said here, added or removed in the game's settings.
            const float rowY = ImGui::GetCursorScreenPos().y;
            std::string version = VersionText(m_s->game, m_s->check);
            const bool japanese = JapaneseOnly(m_s->game) && !LanguagesAdded();
            if (japanese)
                version += std::string(" · ") + Tr("In Japanese only");
            ImGui::SetCursorScreenPos(
                ImVec2(left, std::round(rowY + ui::height::Small / 2 - ui::CapMiddle(ui::TextStyle::Caption))));
            ui::Text(ui::TextStyle::Caption, version.c_str(), ui::color::InkSoft);
            ImGui::SetCursorScreenPos(
                ImVec2(left + ui::TextSize(ui::TextStyle::Caption, version.c_str()).x + ui::space::XS, rowY));
            // A version nobody tried: its update stays in the settings, and asking for it takes the place.
            if (m_s->check.untested)
                DrawAskEdition({ .kind = ui::ButtonKind::Ghost, .size = ui::Size::Small, .overArt = true });
            else if (japanese)
            {
                if (ui::Button(Tr("Add languages (optional)"),
                        { .kind = ui::ButtonKind::Ghost, .size = ui::Size::Small, .overArt = true }))
                {
                    GoTo(Page::GameSettings);
                    ShowGameTab(GameTab::Sound);
                }
            }
            else if (UpdateInside() || !HasUpdate(m_s->game))
                ImGui::Dummy(ImVec2(0, ui::height::Small));
            else if (ui::Button(!UpdateFolder().empty()       ? Tr("Change the update")
                                : UpdateAddsLevels(m_s->game) ? Tr("Add the update (two more levels)")
                                                              : Tr("Add the update (optional)"),
                         { .kind = ui::ButtonKind::Ghost, .size = ui::Size::Small, .overArt = true }))
            {
                GoTo(Page::GameSettings);
                ShowGameTab(GameTab::Manage, GameSection::Disc);
            }
        }
        else // nothing to say: the cursor moved above still needs an item after it, and a phone game has no portal card
            ImGui::Dummy(ImVec2(leftW, 0));
    }

    void App::DrawPlayDiscActions(const PlayState& play, ImVec2 at, float leftW, float pillY)
    {
        const float left = at.x;
        // A good disc is changed in the game's settings; the main button chooses one when there is none.
        const bool otherDisc = play.ready && !play.detailed && !play.installing && !play.running && DiscDamaged(*m_s);
        if (otherDisc)
        {
            ImGui::SetCursorScreenPos(ImVec2(left, at.y));
            if (ui::Button(SourceText(m_s->game, N_("Change disc..."), N_("Change file...")),
                    { .kind = ui::ButtonKind::Ghost, .size = ui::Size::Small, .overArt = true }))
                Browse();
            ui::Tooltip(m_s->discPath.c_str());
        }
        if (play.ready && !play.detailed && !play.installing && !play.running && (play.install || DiscDamaged(*m_s)))
        {
            // Under a Wii U game's version and its update's button (DrawPlayHint).
            const float under = ShowsVersion(*m_s) ? ui::height::Small : 0;
            ImGui::SetCursorScreenPos(ImVec2(left, pillY + PickerH + ui::space::M + under));
            if (DiscDamaged(*m_s))
                ui::Text(ui::TextStyle::Caption,
                    SourceText(m_s->game, N_("Copy the disc again, then choose the new image."),
                        N_("Copy or download the file again, then choose it.")),
                    ui::color::Danger, leftW);
            else
                ui::Text(ui::TextStyle::Caption,
                    Tf("Builds the game on your device: about {} min, {} GB, internet needed once.",
                        InstallMinutesFor(m_s->game.id), InstallGigabytesFor(m_s->game.id))
                        .c_str(),
                    ui::color::InkSoft, leftW);
        }
        if (play.ready && !play.detailed && !m_s->fromCopy && m_s->copy.state == gamedata::State::Damaged)
        {
            ImGui::SetCursorScreenPos(ImVec2(left, otherDisc ? at.y + ui::height::Normal : at.y));
            ui::StatusPill(ui::Status::Error, Tr("Game data damaged: using the disc image."));
        }
    }

    void App::DrawPlayProgress(ImVec2 position, ImVec2 available)
    {
        if (m_s->installView)
            return;
        // Over the painting, at its top right, from the right: the speaker, the achievements, Online, the chests. The
        // portal's column (down from them goes to the portal). Buttons as the gear beside the main action: Normal high.
        const float top = position.y + ui::space::XL;
        float right = position.x + available.x - ui::space::XL;
        const auto place = [&](float width) {
            right -= width;
            ImGui::SetCursorScreenPos(ImVec2(right, top));
            right -= ui::space::XS;
        };
        if (m_music.HasTrack(m_s->game.id))
        {
            const bool on = GameMusicOn() && GameMusicVolume(m_config) > 0;
            place(ui::height::Normal);
            if (ui::IconButton("##gamemusic", on ? ui::Icon::Sound : ui::Icon::Muted, Tr("Game music"),
                    { .kind = ui::ButtonKind::Secondary, .overArt = true, .square = true }))
                ui::OpenMenu("##gamemusicmenu", { .alignRight = true });
            DrawGameMusicMenu("##gamemusicmenu");
        }
        if (m_progress.hasList)
        {
            const std::string count = fmt::format("{} / {}##progress", m_progress.unlocked, m_progress.rows.size());
            const ui::ButtonOptions progress = {
                .icon = ui::Icon::Trophy, .overArt = true, .tooltip = Tr("Achievements")
            };
            place(ui::ButtonWidth(count.c_str(), progress));
            if (ui::Button(count.c_str(), progress))
                GoTo(Page::Achievements);
        }
        // Once installed, as the music; a Wii or phone game has no online play yet.
        if (m_s->game.platform == GamePlatform::Xbox360 && GameInstalled(m_s->game.id))
        {
            const online::Mode mode = online::ReadGameOnline(m_config, m_s->game.id).mode;
            const std::string label = (mode == online::Mode::Solo      ? std::string(Tr("Online"))
                                          : mode == online::Mode::Host ? Tf("Online · {}", Tr("Host"))
                                                                       : Tf("Online · {}", Tr("Join"))) +
                                      "##online";
            const ui::ButtonOptions options = {
                .icon = ui::Icon::Globe, .trailing = ui::Icon::ChevronDown, .overArt = true
            };
            place(ui::ButtonWidth(label.c_str(), options));
            if (ui::Button(label.c_str(), options) || std::exchange(m_openOnlineMenu, false))
                ui::OpenMenu("##onlinemenu", { .alignRight = true });
            DrawOnlineMenu("##onlinemenu");
        }
        // Imaginite chests: how many wait in the pile of the save played last (Chests page).
        if (ChestsOffered(m_s->game.id) && m_s->disc == DiscState::Ready)
        {
            RefreshChests();
            const std::string label =
                (m_chests.known ? Tf("Chests · {}", m_chests.pile) : std::string(Tr("Chests"))) + "##chests";
            const ui::ButtonOptions chests = {
                .icon = ui::Icon::Chest, .overArt = true, .tooltip = Tr("Imaginite chests")
            };
            place(ui::ButtonWidth(label.c_str(), chests));
            if (ui::Button(label.c_str(), chests))
                GoTo(Page::Chests);
        }
    }

    void App::DrawGameMusicMenu(const char* id)
    {
        ImGui::SetNextWindowSize(ImVec2(MusicMenuWidth, 0));
        if (!ui::BeginMenu(id))
            return;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ui::space::S, ui::space::S));
        ImGui::Indent(ui::space::XS);
        DrawGameMusicSwitch(fmt::format("{}##gamemusicon", Tr("Game music")).c_str());
        ui::Text(ui::TextStyle::Caption, Tr("Each game's menu theme, on its page."), ui::color::Dim,
            ImGui::GetContentRegionAvail().x - ui::space::XS);
        // "Volume" on the slider's middle, the slider after it.
        const float labelW = ui::TextSize(ui::TextStyle::Caption, Tr("Volume")).x + ui::space::S;
        const ImVec2 row = ImGui::GetCursorPos();
        ImGui::SetCursorPosY(std::round(row.y + ui::height::Normal / 2 - ui::CapMiddle(ui::TextStyle::Caption)));
        ui::Text(ui::TextStyle::Caption, Tr("Volume"), ui::color::InkSoft);
        ImGui::SetCursorPos(ImVec2(row.x + labelW, row.y));
        DrawGameMusicVolume(ImGui::GetContentRegionAvail().x - ui::space::XS);
        ImGui::Unindent(ui::space::XS);
        ImGui::PopStyleVar();
        ui::EndMenu();
    }

    void App::DrawGameMusicSwitch(const char* label)
    {
        bool on = GameMusicOn();
        if (ui::Toggle(label, &on))
            Set("launcher", "game_music", on ? "1" : "0");
    }

    void App::DrawGameMusicVolume(float width)
    {
        int volume = GameMusicVolume(m_config);
        if (ui::Slider("##gamemusicvolume", &volume, 0, 100, { .width = width, .step = 5 }))
        {
            SetGameMusicVolume(m_config, volume);
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        }
    }

    void App::DrawPortalStatus()
    {
        const std::string line = m_portal.Current().Line();
        if (line.empty())
            return;
        ui::StatusPill(m_portal.Current().connected ? ui::Status::Success : ui::Status::Neutral, line.c_str());
        ui::Tooltip(Tr(strings::PortalTip));
    }

    // Settings > Controls: the controller, then what every game inherits (controls_page.cpp).
    void App::DrawControls()
    {
        const std::string current = CurrentDevice();

        if (ui::BeginSettings("##controller"))
        {
            ui::SettingRow(Tr("Controller"),
                (Tf("{} Xbox, PlayStation and Switch pads are compatible.", GamepadsLine()) + " " +
                    Tr("Automatic: the keyboard and the first gamepad are Player 1. Separated: each keyboard or "
                       "gamepad is a player of its own, in the order they press a button."))
                    .c_str());
            if (ui::BeginSelect("##device", DeviceLabel().c_str()))
            {
                for (const Choice& choice : DeviceChoices)
                    if (ui::SelectOption(Tr(choice.label), current == choice.value))
                        SetDevice(choice.value);
                ui::EndSelect();
            }
            ui::SettingRow(Tr("Button glyphs"), nullptr);
            SettingSelect("##glyphs", "input", "glyphs", GlyphChoices, 0);
            ui::EndSettings();
        }
        DrawGlobalControls();
    }

    void App::DrawPortalTab()
    {
        const ImVec2 head = ImGui::GetCursorScreenPos();
        const float headW = ImGui::GetContentRegionAvail().x;
        ui::SectionHeader(Tr("Portal of Power"), nullptr, false);
        if (const std::string line = m_portal.Current().Line(); !line.empty())
        {
            // The portal's state at the heading's right.
            const ImVec2 after = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(head.x + headW - ui::StatusPillWidth(line.c_str()),
                std::round(head.y + ui::CapMiddle(ui::TextStyle::Title) - ui::PillHeight / 2)));
            DrawPortalStatus();
            ImGui::SetCursorScreenPos(after);
        }
        if (ui::BeginSettings("##portal"))
        {
            ui::SettingRow(Tr("Portal"), nullptr);
            SettingSelect("##portal", "portal", "mode", PortalChoices, 0);
            DrawPortalTest();
            ui::SettingRow(Tr("Auto-open Toy Box"), Tr("Opens the Toy Box when the game asks for a figure."));
            bool autoOpen = ParseBool(SettingGet(m_config, "portal", "toybox_auto_open", "1"));
            if (ui::Toggle("##toyboxautoopen", &autoOpen))
                Set("portal", "toybox_auto_open", autoOpen ? "1" : "0");
            ui::SettingRow(Tr("Keep a copy of real toys"),
                Tr("Play each toy later without it, and change its stats in the Toy Box."));
            bool keepCopies = ParseBool(SettingGet(m_config, "portal", "keep_real_copies", "0"));
            if (ui::Toggle("##keeprealcopies", &keepCopies))
                Set("portal", "keep_real_copies", keepCopies ? "1" : "0");
            ui::EndSettings();
        }
        DrawPortalResult();
    }

    // The pictures of the pad's buttons where the window names them whatever the input in use (the Toy Box keys): the pad in
    // use or the one chosen, else Xbox's.
    ui::Glyphs App::PadGlyphs() const
    {
        const PadFamily family = PadFamilyNow();
        return family == PadFamily::PlayStation || family == PadFamily::PlayStation3 ? ui::Glyphs::PlayStation
               : family == PadFamily::Nintendo                                       ? ui::Glyphs::Nintendo
                                                                                     : ui::Glyphs::Xbox;
    }

    // The tabs of a settings page: words on one line, an accent line under the selected one (like the sidebar's bar).
    // LT / RT change tab (LB / RB change the main page), as in the console launchers.
    bool App::DrawTabBar(const char* const* labels, int count, int* current)
    {
        std::vector<const char*> shown;
        for (int i = 0; i < count; i++)
            shown.push_back(Tr(labels[i]));
        ui::TabsOptions options;
        options.focusSelected = m_focusTo == FocusTo::Page;
        options.showFocus = m_focusShow;
        if (options.focusSelected)
            m_focusTo = FocusTo::None;
        ui::TabChange change = ui::Tabs("##tabs", shown, current, options);
        if (change == ui::TabChange::Bumper)
            RequestFocus(FocusTo::Page); // the ring follows to the new tab
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        if (change != ui::TabChange::None)
        {
            CancelCaptures();
            m_s->saveBackupsLoaded = m_s->dataSizesLoaded =
                false; // the saves and the folders may have changed since the tab was open
        }
        return change != ui::TabChange::None;
    }

    // The launcher's settings, apart from any game's: the controller (all games read the same), the launcher
    // itself, support and About. Each game has its own settings page (game_settings_page.cpp).
    void App::BeginSettingsPage(const char* id, const char* caption, const char* title, bool back, bool focusBack)
    {
        const float available = ImGui::GetContentRegionAvail().x;
        const float width = std::min(available, ui::width::Page);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (available - width) / 2);
        BeginPageColumn(id, width, true, true); // the scrollbar is always there: the card is as wide on every tab
        // As the game page's "Skylanders" over its name: the caption over the title, Back at their left.
        const ImVec2 top = ImGui::GetCursorPos();
        const float textX = back ? top.x + ui::height::Normal + ui::space::M : top.x;
        ImGui::SetCursorPosX(textX);
        ui::Text(ui::TextStyle::Caption, caption, ui::color::Dim, -1);
        ImGui::SetCursorPosX(textX);
        ui::Text(ui::TextStyle::Display, title, ui::color::Ink, -1);
        const float bottom = ImGui::GetCursorPosY();
        if (back)
        {
            const float textBottom = bottom - ImGui::GetStyle().ItemSpacing.y;
            ImGui::SetCursorPos(ImVec2(top.x, std::round((top.y + textBottom - ui::height::Normal) / 2)));
            if (ui::IconButton(
                    "##back", ui::Icon::ChevronLeft, Tr("Back"), { .kind = ui::ButtonKind::Secondary, .square = true }))
                GoTo(Page::Play);
            if (focusBack)
                TakeFocus(FocusTo::Page);
            ImGui::SetCursorPosY(bottom);
        }
        ImGui::Dummy(ImVec2(0, ui::space::XS));
    }

    // The launcher's settings, apart from any game's: the launcher itself, the controls all games share, the portal and
    // help. Each game has its own settings page (game_settings_page.cpp).
    void App::DrawSettings()
    {
        // A centred column: settings read badly when they stretch across a wide window.
        BeginSettingsPage("##settingscolumn", "Arkeyan Launcher", Tr("Settings"), false);

        static const char* const Tabs[] = { N_("General"), N_("Controls"), N_("Portal"), N_("Help") };
        int tab = int(m_tab);
        DrawTabBar(Tabs, int(std::size(Tabs)), &tab);
        m_tab = m_uninstalled ? SettingsTab::General
                              : SettingsTab(tab); // once uninstalled the window shows the result only
        BeginCard("##settings", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
        switch (m_tab)
        {
        case SettingsTab::General: DrawLauncherTab(); break;
        case SettingsTab::Controls: DrawControls(); break;
        case SettingsTab::Portal: DrawPortalTab(); break;
        case SettingsTab::Help:
            DrawSupport();
            ui::SectionHeader(Tr("About"));
            ImGui::PushID("##about");
            DrawAbout();
            ImGui::PopID();
            break;
        }
        EndCard();
        if (m_testScrollEnd)
            ImGui::SetScrollHereY(1.0f); // the screenshot tests show the bottom of the tab
        EndSettingsPage();
    }

    void App::DrawLauncherTab()
    {
        if (m_un.stage != UninstallStage::Closed)
        {
            DrawUninstall(); // the list and the result take the tab
            return;
        }
        DrawLauncherLanguage();
        DrawGamesShown();
        ui::SectionHeader(Tr("Updates"));
        DrawUpdates();
        if (ui::BeginSettings("##buildsatonce"))
        {
            ui::SettingRow(
                Tr("Update every game at once"), Tr("Else two at a time. More at once can slow the device down."));
            bool all = BuildsAllAtOnce();
            if (ui::Toggle("##buildsallatonce", &all))
                Set("update", "all_at_once", all ? "1" : "0");
            ui::EndSettings();
        }
        ui::SectionHeader(Tr("Game music"));
        if (ui::BeginSettings("##gamemusicsettings"))
        {
            ui::SettingRow(Tr("Play the music"), Tr("Each game's menu theme, on its page."));
            DrawGameMusicSwitch("##gamemusicon");
            ui::SettingRow(Tr("Volume"));
            DrawGameMusicVolume();
            ui::EndSettings();
        }
        ui::SectionHeader(Tr("Discord"));
        if (ui::BeginSettings("##discord"))
        {
            ui::SettingRow(Tr("Show my activity on Discord"),
                Tr("The game you play, its achievements and version, or that you are in the launcher."));
            bool presence = SettingGet(m_config, "discord", "presence", "1") != "0";
            if (ui::Toggle("##discordpresence", &presence))
            {
                Set("discord", "presence", presence ? "1" : "0");
                UpdatePresence(SDL_GetTicks()); // shown or taken back at once
            }
            ui::EndSettings();
        }
        ui::SectionHeader(Tr("Collection"));
        DrawFigurePictures();
        ui::SectionHeader(Tr("Folders"));
        const std::string dataPath = datadir::Text(LauncherDataFolder()); // in the tooltip, not in the text
        ui::ButtonOptions folder;
        folder.icon = ui::Icon::Folder;
        folder.tooltip = dataPath.c_str();
        folder.width = -1; // the control column's, as the selects
        if (ui::BeginSettings("##datafolder"))
        {
            ui::SettingRow(Tr("Data folder"), Tr(strings::DataFolderHint));
            if (ui::Button(Tr("Show in folder"), folder))
            {
                std::error_code error;
                std::filesystem::create_directories(LauncherDataFolder(), error);
                if (!OpenFolder(LauncherDataFolder()))
                    Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
            }
            ui::EndSettings();
        }
        ImGui::PushID("##gamesfolder"); // its Show in folder is not the data folder's
        DrawGamesFolder();
        ImGui::PopID();
        DrawUninstallSection();
    }

    namespace
    {
        // The system's languages as the launcher's codes, most wanted first ("nb" and "nn" are the disc's "no").
        std::vector<std::string> SystemLanguages()
        {
            std::vector<std::string> codes;
            int count = 0;
            if (SDL_Locale** locales = SDL_GetPreferredLocales(&count))
            {
                for (int i = 0; i < count; i++)
                {
                    std::string code = locales[i]->language != nullptr ? locales[i]->language : "";
                    codes.push_back(code == "nb" || code == "nn" ? "no" : code);
                }
                SDL_free(locales);
            }
            return codes;
        }
    }

    // The language of the launcher's text: ARKEYAN_LAUNCHER_LANGUAGE (tests, screenshots), else [launcher] language: a code is that
    // language, and nothing (the default) is the system's. Never the shown game's.
    void App::UpdateLanguage()
    {
        static const std::vector<std::string> system = SystemLanguages();
        const char* forced = LauncherEnv("ARKEYAN_LAUNCHER_LANGUAGE");
        std::string setting = forced != nullptr && *forced != 0 ? forced : SettingGet(m_config, "launcher", "language");
        i18n::SetLanguage(i18n::Resolve(setting, system));
    }

    // One dropdown, for the whole launcher (not the profile): every game with its check. The last game shown and the game
    // running stay on; the list stays open while games are ticked.
    void App::DrawGamesShown()
    {
        const std::vector<LauncherGameEntry> all = LauncherGameCatalog({});
        const std::vector<LauncherGameEntry> shownGames = LauncherGameCatalog(m_config);
        const bool lastShown = shownGames.size() == 1;
        const bool running = !m_session.Running().empty();
        std::string hint = Tr("A hidden game leaves the sidebar, Home and Update all. Its files stay.");
        if (running)
            hint += std::string(" ") + Tr("A game stays shown while it runs.");
        if (lastShown)
            hint += std::string(" ") + Tr("The last game shown stays.");
        std::string preview = Tr("All games");
        if (shownGames.size() < all.size())
        {
            preview.clear();
            for (const LauncherGameEntry& entry : shownGames)
                preview += (preview.empty() ? "" : ", ") + ShortGameName(entry.id);
        }
        if (!ui::BeginSettings("##gamesshown"))
            return;
        ui::SettingRow(Tr("Games shown"), hint.c_str());
        if (!m_testHide.empty())
        {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            m_drawn["shown:box"] = fmt::format("{},{},{}", at.x + ImGui::GetContentRegionAvail().x / 2,
                at.y + ui::height::Normal / 2, ImGui::GetID("##gamesshownselect"));
        }
        if (ui::BeginSelect("##gamesshownselect", preview.c_str()))
        {
            const GameInfo* inGame = FindGame(m_session.Running());
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            for (const LauncherGameEntry& entry : all)
            {
                const bool shown = FindEnabledGame(entry.id, m_config) != nullptr;
                const bool locked = shown && ((inGame != nullptr && FirstEdition(*inGame) == entry.id) || lastShown);
                ImGui::PushID(entry.id);
                const bool picked = ui::SelectOption(FullGameName(entry.id).c_str(), shown, locked);
                if (!m_testHide.empty())
                {
                    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                    m_drawn[std::string("shown:") + entry.id] =
                        fmt::format("{},{},{}", (min.x + max.x) / 2, (min.y + max.y) / 2, ImGui::GetItemID());
                }
                if (picked)
                {
                    Set("launcher", "hidden_games", HiddenGamesWith(m_config, entry.id, shown));
                    if (shown && FirstEdition(m_s->game) == entry.id)
                        SelectGame(*DefaultGame(m_config));
                }
                ImGui::PopID();
            }
            ImGui::PopItemFlag();
            ui::EndSelect();
        }
        ui::EndSettings();
    }

    void App::DrawLauncherLanguage()
    {
        const std::string setting = SettingGet(m_config, "launcher", "language");
        std::string shown = i18n::Current();
        for (const i18n::Language& language : i18n::Languages())
            if (language.code == i18n::Current())
                shown = language.name;
        if (setting.empty())
            shown = Tr("System default");
        if (!ui::BeginSettings("##launcherlanguage"))
            return;
        ui::SettingRow(Tr("Language"), Tr(strings::LauncherLanguageHint));
        if (ui::BeginSelect("##launcherlanguage", shown.c_str()))
        {
            if (ui::SelectOption(Tr("System default"), setting.empty()))
                Set("launcher", "language", "");
            for (const i18n::Language& language : i18n::Languages())
                if (ui::SelectOption(language.name.c_str(), language.code == setting))
                    Set("launcher", "language", language.code);
            ui::EndSelect();
        }
        ui::EndSettings();
    }

    namespace
    {
        // A game whose figure pictures were read from its disc: a game to choose them from.
        bool HasFigurePictures(const std::string& game)
        {
            std::error_code error;
            return std::filesystem::is_directory(datadir::Game(game) / "portraits", error);
        }
    }

    // The choice for every figure (shared/collection/icons.h): the original game, the newest one, or one game.
    // A card can still have its own (the figure's sheet).
    void App::DrawFigurePictures()
    {
        const std::string setting = collection::PicturesDefault();
        auto label = [](const std::string& choice) {
            if (choice == collection::PicturesNewest)
                return std::string(Tr("Newest game"));
            if (collection::Catalogue::Get().FindGame(choice) != nullptr)
                return FullGameName(choice);
            return std::string(Tr("Original game"));
        };
        if (!ui::BeginSettings("##figurepictures"))
            return;
        ui::SettingRow(Tr("Figure pictures"), Tr("Which game's pictures the figures show."));
        if (ui::BeginSelect("##figurepictures", label(setting).c_str()))
        {
            const bool known =
                setting == collection::PicturesNewest || collection::Catalogue::Get().FindGame(setting) != nullptr;
            if (ui::SelectOption(Tr("Original game"), !known))
                collection::SetPicturesDefault(collection::PicturesOrigin);
            if (ui::SelectOption(Tr("Newest game"), setting == collection::PicturesNewest))
                collection::SetPicturesDefault(collection::PicturesNewest);
            for (const collection::Game& game : collection::Catalogue::Get().Games())
                if (setting == game.id || HasFigurePictures(game.id))
                    if (ui::SelectOption(FullGameName(game.id).c_str(), setting == game.id))
                        collection::SetPicturesDefault(game.id);
            ui::EndSelect();
        }
        ui::EndSettings();
    }

    void App::DrawSupport() { DrawLogs(); }

    void App::CancelCaptures()
    {
        m_capturing = nullptr;
        m_mouseCapturing = nullptr;
        m_toyboxCapturing = nullptr;
        m_toyboxPadCapturing = nullptr;
    }

    void App::GoTo(Page page)
    {
        CancelCaptures();
        if (page != Page::Play)
            m_launchPending = false;
        if (m_uninstalled)
            return; // nothing else to do in a launcher that has removed itself (and nothing to write back)
        if ((page == Page::Settings || page == Page::Collection) && (m_page == Page::Home || m_page == Page::Play))
            m_backPage = m_page;
        // A game's settings, achievements and chests open from its page and close back to it.
        else if (GameSubPage(page))
            m_backPage = Page::Play;
        else if (page == Page::Settings && GameSubPage(m_page))
            m_backPage = Page::Play;
        else if (page == Page::Collection && GameSubPage(m_page))
            m_backPage = Page::Play;
        m_page = page;
        m_capturing = nullptr;
        m_toyboxPadCapturing = nullptr;
        RequestFocus(FocusTo::Page);
    }

    // B / Escape when nothing else took it, one step back: out of the uninstall list (the General tab stays), out of a game's
    // settings or achievements to its page, out of any other page to Home, and on Home to the sidebar.
    void App::Back()
    {
        if (m_page == Page::Settings && m_un.stage == UninstallStage::List)
            m_un = {};
        else if (m_page == Page::Settings && m_un.stage == UninstallStage::Result && !m_uninstalled)
            m_un.stage = UninstallStage::Closed;
        else if (GameSubPage(m_page))
            GoTo(Page::Play);
        else if (m_page != Page::Home)
            GoTo(Page::Home);
        else
            RequestFocus(FocusTo::Sidebar);
        m_focusShow = true;
    }

    // LB / RB: the main page before or after, in the sidebar's order (Home, the games, Collection, Settings); a game's settings
    // and achievements count as its page. No wrap at the ends.
    void App::StepMainPage(int step)
    {
        std::vector<std::pair<Page, const GameInfo*>> pages{ { Page::Home, nullptr } };
        for (const LauncherGameEntry& entry : LauncherGameCatalog(m_config))
            if (entry.enabled && FindGame(entry.id) != nullptr)
                pages.push_back({ Page::Play, FindGame(entry.id) });
        pages.push_back({ Page::Collection, nullptr });
        pages.push_back({ Page::Settings, nullptr });
        const Page shown = GameSubPage(m_page) ? Page::Play : m_page;
        int at = 0;
        for (size_t i = 0; i < pages.size(); i++)
            if (pages[i].first == shown &&
                (pages[i].second == nullptr || std::string_view(pages[i].second->id) == m_s->game.id))
                at = int(i);
        const int to = std::clamp(at + step, 0, int(pages.size()) - 1);
        if (to == at || m_uninstalled)
            return;
        if (pages[size_t(to)].second != nullptr && std::string_view(pages[size_t(to)].second->id) != m_s->game.id)
            SelectGame(*pages[size_t(to)].second);
        GoTo(pages[size_t(to)].first);
        m_focusShow = true;
    }

    void App::TakeFocus(FocusTo where)
    {
        if (m_focusTo != where)
            return;
        ImGui::SetWindowFocus();
        ImGui::FocusItem();
        if (m_focusShow)
            ImGui::SetNavCursorVisible(true);
        m_focusTo = FocusTo::None;
    }

    constexpr float ToastWidth = 420; // the longest line of a message before it wraps

    void App::Toast(std::string text, ui::ToastKind kind) { m_toasts.Push(std::move(text), kind); }

    void App::DrawToast()
    {
        // Above the game page's band and Home's links (their row over the band); a message closed with the keyboard or the
        // pad gives the focus back to the page.
        float wrap = std::min(ToastWidth, ImGui::GetIO().DisplaySize.x - PageLeft() - 2 * Pad - 80);
        const float inset = m_page == Page::Play   ? PlayBandH()
                            : m_page == Page::Home ? PlayBandH() + ui::space::M + ui::height::Normal
                                                   : 0.0f;
        if (m_toasts.Draw(inset, wrap))
            RequestFocus(FocusTo::Page);
    }

    // Quitting during an install: keep installing (the default, B / Escape) or quit.
    void App::DrawQuitPrompt()
    {
        if (!m_quitPrompt)
            return;
        const bool installing = AnyInstalling();
        if (!installing && WorkingSlots().empty()) // it ended meanwhile: nothing to lose any more
        {
            m_running = false;
            return;
        }
        // Keep installing is the default (the focus starts there, B / Escape keep installing); Quit is the danger.
        bool open = true;
        const bool shown = ui::BeginModal("##quit", Tr(installing ? strings::QuitTitle : strings::QuitWorkTitle), &open,
            ui::ModalSize::Medium); // its title on one line in French too
        if (shown)
        {
            ui::Text(
                ui::TextStyle::Body, Tr(installing ? strings::QuitText : strings::QuitWorkText), ui::color::InkSoft);
            switch (ui::ModalActions(
                &open, Tr(strings::Quit), installing ? Tr(strings::KeepInstalling) : Tr("Stay"), ui::ModalKind::Danger))
            {
            case ui::ModalResult::Confirm: m_running = false; break;
            default: break;
            }
            ui::EndModal();
        }
        if (!open && m_running)
            m_quitPrompt = false;
    }

    void App::Frame()
    {
        // Poll workers while hidden; render the current state as soon as the window returns.
        if (m_shots.empty() &&
            (SDL_GetWindowFlags(m_window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN)))
            return;
        UploadPictures();
        UpdateLanguage();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ExpireToyboxPadCapture(SDL_GetTicks());
        // A captured B or bumper must not navigate away.
        const bool capturingPad = m_toyboxPadCapturing != nullptr || m_toyboxPadBlockInput;
        ImGuiIO& frameIo = ImGui::GetIO();
        if (!capturingPad && !m_openPads.empty())
            ui::FeedPadKeys(frameIo, ui::ReadPads(m_openPads), m_stickDpad);
        if (capturingPad)
        {
            for (int key = ImGuiKey_GamepadStart; key <= ImGuiKey_GamepadRStickDown; key++)
                frameIo.AddKeyAnalogEvent(ImGuiKey(key), false, 0);
            bool held = false;
            for (SDL_JoystickID id : m_gamepads)
                if (SDL_Gamepad* pad = SDL_GetGamepadFromID(id))
                {
                    for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; button++)
                        held |= SDL_GetGamepadButton(pad, SDL_GamepadButton(button));
                    held |= SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000 ||
                            SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000;
                }
            m_toyboxPadBlockInput = held;
        }
        // The launcher's points are m_uiScale window units: a smaller page, drawn (and its fonts rasterized) denser.
        frameIo.DisplaySize = ImVec2(frameIo.DisplaySize.x / m_uiScale, frameIo.DisplaySize.y / m_uiScale);
        frameIo.DisplayFramebufferScale =
            ImVec2(frameIo.DisplayFramebufferScale.x * m_uiScale, frameIo.DisplayFramebufferScale.y * m_uiScale);
        const bool testPointer =
            m_testSeatX || (m_testPadWalk && (m_walk.hover == 1 || m_walk.hover == 2)); // the test's own pointer
        if (SDL_GetMouseFocus() == nullptr &&
            !testPointer) // the backend's outside-the-window position is in unscaled window units
            frameIo.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        if (m_testHero || m_testNav || m_testSeatX || m_testPadInput)
            frameIo.BackendFlags |= ImGuiBackendFlags_HasGamepad; // the test's pad keys count with no pad plugged in
        ImGui::NewFrame();
        // The components' context: the time, the focus ring in the shown game's colour on its pages, the pad family in use.
        ui::NewFrame(SDL_GetTicks());
        // On the dark panels the game's glow reads as a ring, a tab bar or a switch only when bright enough: a dark one (Trap
        // Team's red) is lightened toward white until it reaches 4.5:1 on the panels.
        ui::Ctx().accent = m_page == Page::Play || GameSubPage(m_page) ? ReadableAccent(m_s->game.id) : Accent;
        ui::Ctx().reduceMotion = ReduceMotion();
        // The shown game's menu theme plays on its page only; it fades out when a game starts.
        m_music.Update(gamemusic::Playback{ .game = m_s != nullptr ? m_s->game.id : std::string(),
            .gamePage = m_page == Page::Play,
            .running = !m_session.Running().empty(),
            .installing = AnyInstalling(),
            .launching = m_launchPending,
            .muted = !GameMusicOn(),
            .volume = GameMusicVolume(m_config) });
        if (const int view = int(m_page) * 100 + (m_page == Page::GameSettings  ? int(m_gameTab)
                                                     : m_page == Page::Settings ? int(m_tab)
                                                                                : 0);
            m_testPadInput && m_testScreens == 0 && view != m_testFocusView)
        {
            // A script's page (or tab) shown as a pad player arrives there: the focus on its first stop, the ring shown.
            m_testFocusView = view;
            m_focusTo = FocusTo::Page;
            m_focusShow = true;
            ImGui::SetNavCursorVisible(true);
        }
        if (m_gamepads.empty() && !m_testNav && !m_testPadInput && !CollectionPage::TestPad())
            ui::Ctx().glyphs = ui::Glyphs::Keyboard;
        else
            ui::Ctx().glyphs = PadGlyphs();
#if defined(__ANDROID__)
        const bool menuOnPad = true; // no keyboard there: always the controller's buttons
#else
        const bool menuOnPad = ui::Ctx().glyphs != ui::Glyphs::Keyboard;
#endif
        ui::Ctx().gameMenu = GameMenuShortcut(m_config, menuOnPad, PadFamilyNow());
        if (m_testGallery)
        {
            DrawGallery();
            ImGui::Render();
            ImGuiIO& galleryIo = ImGui::GetIO();
            SDL_SetRenderScale(m_renderer, galleryIo.DisplayFramebufferScale.x, galleryIo.DisplayFramebufferScale.y);
            SDL_SetRenderDrawColor(m_renderer, 30, 30, 36, 255);
            SDL_RenderClear(m_renderer);
            ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), m_renderer);
            if (!m_shots.empty() && m_testAt != 0 && SDL_GetTicks() >= m_testAt)
            {
                Screenshot(m_testShot.c_str());
                m_testAt = 0;
                m_testStep++;
            }
            SDL_RenderPresent(m_renderer);
            return;
        }
        if (!m_backTaken && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                (!m_bannerTakesBack && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))))
            Back();
        if (!m_pagesTaken &&
            (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)))
            StepMainPage(ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? -1 : 1);
        if (m_testPadWalk)
        {
            m_walk.frameStops.clear();
            m_walk.items.clear();
            m_walk.frameLegends.clear();
            ui::Ctx().testLegendHints.clear();
            ui::Ctx().testLegends = &m_walk.frameLegends;
            ui::Ctx().testStops = &m_walk.frameStops;
            ui::Ctx().testNavigationItems = &m_walk.items; // and their labels
        }
        if (ToyboxWindow())
            DrawToyboxPage();
        else
        {
            DrawBackdrop();
            ImVec2 size = ImGui::GetIO().DisplaySize;
            const bool compact = CompactLayout(size);
            if (!compact)
                DrawSidebar();
            // No sidebar: the page takes its focus (Home: the shown game's card).
            else if (m_focusTo == FocusTo::Sidebar)
                m_focusTo = FocusTo::Page;

            m_bannerH = BannerHeight(); // an update on offer, or being installed: a band above the page
            m_bannerTakesBack = false;
            if (m_bannerH > 0)
                DrawUpdateBanner(m_bannerH);
            const float barH = compact && m_page != Page::Home ? CompactBarH : 0;
            if (barH > 0)
                DrawCompactBar();
            // A new page's content fades in and rises into place; the sidebar and the backdrop stay still.
            if (m_page != m_lastPage)
                m_pageShownAt = ui::Ctx().reduceMotion ? 0 : SDL_GetTicks();
            const float shown =
                m_pageShownAt == 0
                    ? 1
                    : ui::Smooth(std::min(1.0f, float(SDL_GetTicks() - m_pageShownAt) / ui::motion::Normal));
            if (shown < 1)
                ui::Ctx().animating = true;
            ImGui::SetNextWindowPos(ImVec2(PageLeft(), m_bannerH + barH + std::round((1 - shown) * PageRise)));
            ImGui::SetNextWindowSize(ImVec2(size.x - PageLeft(), size.y - m_bannerH - barH));
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::max(shown, 0.01f)); // at 0 ImGui skips the window's items
            // Play fills the page to its edges; Settings sits inside the usual margins.
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, m_page == Page::Play ? ImVec2(0, 0)
                                                             : compact            ? ImVec2(ui::space::M, ui::space::M)
                                                                                  : ImVec2(Pad + 8, Pad + 4));
            ImGui::Begin("##page", nullptr,
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
            switch (m_page)
            {
            case Page::Home: DrawHome(); break;
            case Page::Play: DrawPlay(); break;
            case Page::Collection: m_s->collection->Draw(); break;
            case Page::Settings: DrawSettings(); break;
            case Page::GameSettings: DrawGameSettings(); break;
            case Page::Achievements: DrawAchievements(); break;
            case Page::Chests: DrawChests(); break;
            case Page::Online: DrawOnline(); break;
            }
            ImGui::End();
            ImGui::PopStyleVar(2);
            m_lastPage = m_page; // LogoDrop: a new arrival on the game page starts the logo's fall
            DrawWhatsNew();
            DrawDowngrade();
            DrawIntegrity();
            DrawProfiles();
            DrawProblemReport();
            DrawRoomPicker();
            DrawRoomLeave();
            DrawQuitPrompt();
            DrawDefenderNotice();
            DrawGpuWarning();
            DrawGamesFolderMissing();
            DrawGameStopped();
            DrawDiscOffer();
            DrawSourceAsk();
            DrawToast();
            // Who answers B / Escape next frame: an open menu or dialog, a field being edited, the collection's search or View.
            // LB / RB belong to the pages unless a dialog, a menu or a field has the input.
            m_pagesTaken = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) ||
                           ImGui::IsAnyItemActive() || m_toasts.HasFocus() || m_reportOpen || m_whatsNewOpen ||
                           m_downgradeOpen || m_integrityOpen || m_quitPrompt || m_defenderNoticeOpen ||
                           m_gpuWarningOpen || m_gamesMissingOpen || m_gameStopped.has_value() ||
                           m_discOffer.has_value() || m_sourceAsk != SourceAsk::None || m_online.picker ||
                           bool(m_afterRoomLeave);
            m_backTaken = m_pagesTaken || (m_page == Page::Collection && m_s->collection->TakesBack());
            m_focusTo = FocusTo::None; // a request no page answered (its item wasn't drawn) is dropped
        }

        ImGui::Render();
        // A picture asked for in this frame is in the next one: the shot waits for it.
        const bool shotNow = !m_shots.empty() && m_testAt != 0 && SDL_GetTicks() >= m_testAt && !m_pictures.Pending();
        // The pad walk checks focus and legends, which need ImGui's layout, not pixels: in its quick mode only the frames
        // it saves are drawn. Offscreen, SDL draws in software and that drawing was 96 % of the walk's time.
        static const bool quickWalk =
            m_testPadWalk && std::string_view(LauncherEnv("ARKEYAN_LAUNCHER_TEST_PADWALK")) == "quick";
        if (quickWalk && !shotNow)
            return;
        // ImGui works in window points: scale them to the output's pixels (Retina and other high-density displays).
        ImGuiIO& io = ImGui::GetIO();
        SDL_SetRenderScale(m_renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(m_renderer, 11, 15, 46, 255);
        SDL_RenderClear(m_renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), m_renderer);
        if (ToyboxWindow())
            ToyboxShot();
        if (shotNow)
        {
            static const char* const Names[] = { "01-no-iso", "02-verified", "03-game-video", "04-controls",
                "05-collection", "06-home", "07-figure-sheet", "08-new-figure", "09-play-with", "10-language",
                "11-game-disc", "12-game-saves", "13-game-data", "14-launcher-settings", "15-disc-gone", "16-logo-drop",
                "17-launcher-support", "18-launcher-about", "19-problem-report" };
            static const char* const InstallNames[] = { "10-install", "11-installing", "12-quit-while-installing",
                "13-install-details", "14-install-failed", "15-installed", "16-game-data", "17-install-interrupted" };
            static const char* const UpdateNames[] = { "20-update-banner", "21-whats-new", "22-about",
                "23-about-checked", "24-update-failed" };
            static const char* const NavNames[] = { "40-nav-start", "41-nav-sidebar", "42-nav-down",
                "43-nav-collection", "44-nav-search", "45-nav-search-left", "46-nav-seat", "47-nav-choosing",
                "48-nav-card", "49-nav-placed", "50-nav-sheet", "51-nav-back-to-play", "52-nav-settings-controls",
                "53-nav-settings-back" };
            static const char* const UninstallNames[] = { "01-settings", "02-list", "03-ticked", "04-confirm",
                "05-result" };
            if (m_testPadWalk || m_testExperimental || m_testProfiles || m_testHero || m_testHdTex || m_testLanguages ||
                m_testButtons || m_testSidebar || m_testCopy || m_testLogo || m_testKeys || !m_testGameTabs.empty() ||
                m_testPad || m_testAchievements || m_testChests || LauncherEnv("ARKEYAN_LAUNCHER_TEST_ONLINE_UI") ||
                m_testRunning || m_testScreens != 0 || !m_testKit.empty() || m_testPhone || !m_testHide.empty())
                Screenshot(m_testShot.c_str());
            else if (m_testUninstall)
                Screenshot(UninstallNames[std::min<int>(m_testStep, int(std::size(UninstallNames)) - 1)]);
            else if (m_testNav)
                Screenshot(NavNames[std::min<int>(m_testStep, int(std::size(NavNames)) - 1)]);
            else if (m_testSeatX)
                Screenshot(fmt::format("60-seat-x-{:02}", m_testStep).c_str());
            else if (m_testCollection)
                Screenshot(CollectionPage::TestShotName(m_testStep));
            else if (m_testReal)
                Screenshot(fmt::format("30-real-{:02}", m_testStep).c_str());
            else if (m_testUpdate)
            {
                if (const char* mode = LauncherEnv("ARKEYAN_LAUNCHER_TEST_UPDATE");
                    mode != nullptr && std::string_view(mode) == "downgrade")
                    Screenshot(m_testStep == 1 ? "channel-downgrade-dialog" : "channel-downgrade-banner");
                else
                    Screenshot(UpdateNames[std::min<int>(m_testStep, int(std::size(UpdateNames)) - 1)]);
            }
            else if (m_testInstall)
                Screenshot(InstallNames[std::min<int>(m_testStep, int(std::size(InstallNames)) - 1)]);
            else
                Screenshot(Names[std::min<int>(m_testStep, int(std::size(Names)) - 1)]);
            m_testAt = 0;
            m_testStep++;
        }
        SDL_RenderPresent(m_renderer);
        if (!m_prefetched && m_shots.empty()) // after the first frame is shown
        {
            m_prefetched = true;
            PrefetchArt();
        }
    }

    void App::Screenshot(const char* name)
    {
        SDL_Surface* surface = SDL_RenderReadPixels(m_renderer, nullptr);
        if (surface == nullptr)
            return;
        if (SDL_Surface* rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32))
        {
            if (m_testHero && m_testStep < 8)
            {
                if (m_testHeroState == 3)
                {
                    auto expect = [&](bool ok, const char* what) {
                        if (ok)
                            return;
                        fprintf(stderr, "FAIL hero running: %s\n", what);
                        m_testFailures++;
                    };
                    expect(m_testGearAt.x < 0, "no settings button beside STOP");
                    expect(m_drawn["hero-status"] == Tf("Playing now · {} this session", "0:42"),
                        "session status and translation");
                    bool showSubmitted = false;
                    if (m_drawn["hero-show"] == "shown")
                        expect(m_drawn["hero-aligned"] == "yes",
                            "actions share their top and bottom and fit the left column");
                    for (uint32_t id : m_testHeroControls)
                    {
                        const std::string& label = ui::Ctx().testNavigationLabels[id];
                        showSubmitted |= label == Tr("Show the game");
                        expect(label.find("##controller") == std::string::npos &&
                                   label.find("##hero-portal-link") == std::string::npos && label != "##gamesettings",
                            "no controller picker, portal link or settings button in navigation");
                    }
                    expect(showSubmitted == (m_drawn["hero-show"] == "shown"),
                        "Show is submitted only with a game window");
                    fprintf(stderr, "hero running: aligned actions, session status, no settings or pickers; Show %s\n",
                        m_drawn["hero-show"].c_str());
                }
                // Compare the clear upper sky in each art/no-art pair, not just the loaded texture's existence.
                std::vector<uint8_t> samples;
                const float sidebar = SidebarW / ImGui::GetIO().DisplaySize.x * rgba->w;
                for (int y = 0; y < 6; y++)
                    for (int x = 0; x < 6; x++)
                    {
                        int px = int(sidebar + (rgba->w - sidebar) * (0.4f + 0.08f * x));
                        int py = int(rgba->h * (0.12f + 0.02f * y));
                        const auto* pixel = static_cast<const uint8_t*>(rgba->pixels) + py * rgba->pitch + px * 4;
                        samples.insert(samples.end(), pixel, pixel + 3);
                    }
                if (!m_testHeroNoArt)
                    m_testHeroArtPixels = std::move(samples);
                else
                {
                    int changed = 0;
                    if (samples.size() == m_testHeroArtPixels.size())
                        for (size_t i = 0; i < samples.size(); i += 3)
                        {
                            int difference = 0;
                            for (size_t c = 0; c < 3; c++)
                                difference += std::abs(int(samples[i + c]) - int(m_testHeroArtPixels[i + c]));
                            if (difference > 24)
                                changed++;
                        }
                    if (changed < 18)
                    {
                        fprintf(stderr, "FAIL hero background hidden: %d/36 sky samples differ\n", changed);
                        m_testFailures++;
                    }
                    else
                        fprintf(stderr, "hero background visible: %d/36 sky samples differ\n", changed);
                }
            }
            std::string path = m_shots + "/" + name + ".png";
            if (stbi_write_png(path.c_str(), rgba->w, rgba->h, 4, rgba->pixels, rgba->pitch))
                fprintf(stderr, "launcher: shot %s\n", path.c_str());
            SDL_DestroySurface(rgba);
        }
        SDL_DestroySurface(surface);
    }

}

using namespace launcher_ui;
using namespace LauncherTheme;

void LauncherTheme::Apply(ImGuiStyle& style)
{
    style.WindowRounding = 0;
    style.DisplaySafeAreaPadding = ImVec2(12, 12); // tooltips and popups keep a margin from the window's edges
    style.ChildRounding = RadiusLarge;
    style.FrameRounding = RadiusSmall;
    style.PopupRounding = RadiusSmall;
    style.GrabRounding = RadiusSmall;
    style.TabRounding = RadiusSmall;
    style.ScrollbarRounding = RadiusSmall;
    style.FramePadding = ImVec2(14, 9);
    style.ItemSpacing = ImVec2(12, 12);
    style.CellPadding = ImVec2(10, 12);
    style.GrabMinSize = 22;
    style.WindowBorderSize = 0;
    style.ChildBorderSize = 1.5f;
    style.FrameBorderSize = 1;
    style.FontSizeBase = TextSize;
    style.DisabledAlpha = ui::DisabledAlpha; // the one disabled look: everything at this alpha
    ImVec4* colors = style.Colors;
    auto color = [](unsigned rgb, float alpha = 1.0f) {
        return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, alpha);
    };
    colors[ImGuiCol_Text] = color(Text);
    colors[ImGuiCol_TextDisabled] = color(TextDim);
    colors[ImGuiCol_WindowBg] = color(SkyTop, 0);
    colors[ImGuiCol_ChildBg] = color(Panel, 0);
    colors[ImGuiCol_PopupBg] = color(Panel, 0.98f);
    colors[ImGuiCol_Border] = color(Border);
    colors[ImGuiCol_FrameBg] = color(Field);
    colors[ImGuiCol_FrameBgHovered] = color(FieldHover);
    colors[ImGuiCol_FrameBgActive] = color(FieldActive);
    colors[ImGuiCol_Button] = color(PanelRaised);
    colors[ImGuiCol_ButtonHovered] = color(PanelRaisedHover);
    colors[ImGuiCol_ButtonActive] = color(PanelRaisedActive);
    colors[ImGuiCol_Header] = color(PanelRaised);
    colors[ImGuiCol_HeaderHovered] = color(PanelRaisedHover);
    colors[ImGuiCol_HeaderActive] = color(Accent, 0.35f);
    colors[ImGuiCol_SliderGrab] = color(Accent);
    colors[ImGuiCol_SliderGrabActive] = color(AccentHover);
    colors[ImGuiCol_CheckMark] = color(Accent);
    colors[ImGuiCol_PlotHistogram] = color(Accent);
    colors[ImGuiCol_ScrollbarBg] = color(SkyTop, 0);
    colors[ImGuiCol_ScrollbarGrab] = color(Border);
    colors[ImGuiCol_NavCursor] = color(Accent);
    colors[ImGuiCol_TableRowBg] = color(Panel, 0);
    colors[ImGuiCol_TableBorderLight] = color(Border, 0.5f);
}

std::vector<LauncherGameEntry> LauncherGameCatalog(const LauncherConfig& config)
{
    // The names are game_names.h's (the short one: the sidebar's rows).
    // A tile is its game's colour (its GameStyle's).
    static constexpr auto Games = std::to_array<LauncherGameEntry>({
        { "ssa", GameName("ssa", GameNameForm::Short), LauncherTheme::SpyrosAdventureStyle.fill, true },
        { "giants", GameName("giants", GameNameForm::Short), LauncherTheme::GiantsStyle.fill, true },
        { "swapforce", GameName("swapforce", GameNameForm::Short), LauncherTheme::SwapForceStyle.fill, true },
        { "trapteam", GameName("trapteam", GameNameForm::Short), LauncherTheme::TrapTeamStyle.fill, true },
        { "superchargers", GameName("superchargers", GameNameForm::Short), LauncherTheme::SuperChargersStyle.fill,
            true },
        { "racing", GameName("racing", GameNameForm::Short), LauncherTheme::SuperChargersStyle.fill, true },
        { "imaginators", GameName("imaginators", GameNameForm::Short), LauncherTheme::ImaginatorsStyle.fill, true },
        { "battlegrounds", GameName("battlegrounds", GameNameForm::Short), LauncherTheme::BattlegroundsStyle.fill,
            true },
        { "lostislands", GameName("lostislands", GameNameForm::Short), LauncherTheme::LostIslandsStyle.fill, true },
        { "cloudpatrol", GameName("cloudpatrol", GameNameForm::Short), LauncherTheme::CloudPatrolStyle.fill, true },
    });
    // The console games, then the phone games, but those the player hid (FindEnabledGame); an old
    // experimental_superchargers line is ignored.
    std::vector<LauncherGameEntry> shown;
    for (LauncherGameEntry entry : Games)
    {
        entry.id = ShownEdition(*FindGame(entry.id), config).id; // under the game's one name
        if (FindEnabledGame(entry.id, config) != nullptr)
            shown.push_back(entry);
    }
    return shown;
}

std::string LauncherLanguageLabel(const LauncherConfig& config, const GameInfo& game)
{
    std::string code = SettingGet(config, game.id, "language", "en");
    for (const Choice& choice : AllLanguageChoices) // a superset of every game's
        if (code == choice.value)
            return Tr(choice.label);
    return code;
}

std::string LauncherVoiceLabel(const LauncherConfig& config, const GameInfo& game)
{
    std::string code = SettingGet(config, game.id, "voice_language", "");
    if (code.empty())
        return LauncherLanguageLabel(config, game); // the voices follow the text
    for (const Choice& choice : AllLanguageChoices)
        if (code == choice.value)
            return Tr(choice.label);
    return code;
}

bool LauncherFullscreen(const LauncherConfig& config)
{
    return ParseBool(SettingGet(config, "launcher", "fullscreen", SettingGet(config, "", "fullscreen")));
}

std::string LauncherWindowTitle()
{
    const char* title = LauncherEnv("ARKEYAN_LAUNCHER_WINDOW_TITLE");
    return title != nullptr && *title != '\0' ? title : "Arkeyan Launcher";
}

std::string LauncherFormatSize(uint64_t bytes)
{
    return ui::FormatSize(bytes); // the one size format (components/format.h)
}

std::string LauncherMiddleEllipsis(std::string_view text, size_t max)
{
    // Counts UTF-8 characters, not bytes.
    std::vector<size_t> starts{ 0 };
    for (size_t at = 0; at < text.size();)
    {
        unsigned char lead = static_cast<unsigned char>(text[at]);
        at = std::min(text.size(), at + (lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : 4));
        starts.push_back(at);
    }
    size_t characters = starts.size() - 1;
    if (characters <= max)
        return std::string(text);
    if (max <= 3)
        return std::string(text.substr(0, starts[max]));
    size_t keep = max - 3, head = (keep + 1) / 2, tail = keep / 2;
    return std::string(text.substr(0, starts[head])) + "..." + std::string(text.substr(starts[characters - tail]));
}

std::string LauncherDisplayName(std::string_view xdbfName, const GameInfo& game)
{
    return xdbfName.empty() ? std::string(game.name) : std::string(xdbfName);
}

std::string RunLauncherWindow(const GameInfo& game, const std::string& configPath, LauncherConfig& config,
    const std::string& previous, std::string* installed, const GameInfo** played, const LauncherOptions& options)
{
    if (!previous.empty())
        config[game.id]["iso"] = previous;
    App app(game, configPath, config, options);
    std::string chosen = app.Run();
    if (installed != nullptr)
        *installed = app.ChosenRuntime();
    if (played != nullptr)
        *played = &app.ChosenGame();
    return chosen;
}

// These pages share the window translation unit to keep the explicit build source list unchanged.
#include "launcher/ui/online_page.cpp"
