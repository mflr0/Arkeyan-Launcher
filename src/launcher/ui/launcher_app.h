#pragma once

// The launcher window's internals, shared by its page files: launcher_ui.cpp (window, sidebar, Play, Settings, widgets)
// and collection_page.cpp (the figure collection). Nothing outside launcher/ui includes this; launcher_ui.h is the
// public entry point.
#include "assets/launcher_assets.h"
#include "launcher/disc_check.h"
#include "launcher/discord_presence.h"
#include "launcher/game_copy.h"
#include "launcher/portable_export.h"
#include "launcher/save_transfer.h"
#include "launcher/edition_file.h"
#include "launcher/game_install.h"
#include "launcher/games_folder.h"
#include "launcher/install_checklist.h"
#include "launcher/game_music.h"
#include "shared/pad_key.h"
#include "launcher/game_chests.h"
#include "launcher/game_progress.h"
#include "launcher/game_keys.h"
#include "launcher/game_run.h"
#include "launcher/game_settings.h"
#include "launcher/gpu_check.h"
#include "launcher/portal_driver.h"
#include "launcher/i18n.h"
#include "launcher/integrity.h"
#include "launcher/updater.h"
#include "launcher/launcher.h"
#include "launcher/profiles.h"
#include "launcher/shader_prepare.h"
#include "launcher/ui/launcher_ui.h"
#include "launcher/ui/online_page.h"
#include "launcher/ui/pad_input.h"
#include "launcher/portal_status.h"
#include "launcher/toybox_link_client.h"
#include "launcher/portal_toys_client.h"
#include "launcher/uninstall.h"
#include "launcher/ui/theme/launcher_theme.h"
#include "launcher/ui/collection_page.h"
#include "launcher/ui/picture_loader.h"
#include "launcher/ui/components/cards.h"
#include "launcher/ui/components/components.h"
#include "shared/collection/icons.h"
#include "shared/collection/save_backup.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <imgui.h>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace launcher_ui
{
    using namespace LauncherTheme;

    // ---- Settings file --------------------------------------------------------------------------------------------

    std::string SettingGet(
        const LauncherConfig& config, std::string_view section, std::string_view key, std::string fallback = {});
    int SettingInt(const LauncherConfig& config, std::string_view section, std::string_view key, int fallback);
    bool ParseBool(std::string_view value);
    // [launcher] game_music_volume, the game pages' theme level: 0-100, gamemusic::DefaultVolume when unset or not a number.
    int GameMusicVolume(const LauncherConfig& config);
    // A level chosen is meant to be heard: it turns [launcher] game_music back on too.
    void SetGameMusicVolume(LauncherConfig& config, int volume);

    struct Choice
    {
        const char* value;
        const char* label;
        const char* aliases = nullptr; // other values of the settings file that show as this choice (space separated)
    };

    // 30 and 60 only (MaxFrameRate). The older values the runtime reads as 60 ("display", above 60, no limit) show as 60.
    inline constexpr Choice FpsChoices[] = { { "30", N_("30 (original)") },
        { "60", N_("60 (experimental)"), "display 0 120 144 240" } };
    // The frame rates a game is offered.
    inline std::span<const Choice> FrameRateChoices(std::string_view gameId)
    {
        (void)gameId;
        return FpsChoices;
    }
    inline constexpr Choice RumbleChoices[] = { { "off", N_("Off") }, { "low", N_("Low") }, { "normal", N_("Normal") },
        { "strong", N_("Strong") } };

    inline constexpr Choice AspectChoices[] = { { "auto", N_("Auto (follows the window)") },
        { "fill", N_("Fill (covers a taller screen)") }, { "16:9", N_("16:9 (with bars)") } };
    // The 3DS games': their host knows no Fill, and 16:9 there is the console's own shape.
    inline constexpr Choice CtrAspectChoices[] = { { "auto", N_("Auto (follows the window)"), "fill" },
        { "16:9", N_("Original (with bars)") } };
    // [<game>.video] of the 3DS and Wii U games: where the console's second screen goes (docs/settings.md).
    inline constexpr Choice CtrScreensChoices[] = {
        { "inset", N_("In a corner") }, { "swapped", N_("Large, the top screen in a corner") }, { "top", N_("Hidden") },
#if !defined(__ANDROID__) // one window there
        { "window", N_("In its own window") }
#endif
    };
    inline constexpr Choice GamePadScreenChoices[] = {
        { "top", N_("Hidden") }, { "inset", N_("In a corner") }, { "swapped", N_("Large, the TV in a corner") },
#if !defined(__ANDROID__)
        { "window", N_("In its own window") }
#endif
    };
    inline constexpr Choice CtrCornerChoices[] = { { "bottom_right", N_("Bottom right") },
        { "bottom_left", N_("Bottom left") }, { "top_right", N_("Top right") }, { "top_left", N_("Top left") } };
    inline constexpr int CtrInsetMin = 10, CtrInsetMax = 50, CtrInsetDefault = 25; // % of the window's height
    inline constexpr Choice ScaleChoices[] = { { "auto", N_("Auto") }, { "1", "x1" }, { "2", "x2" }, { "3", "x3" },
        { "4", "x4" }, { "5", "x5" }, { "6", "x6" }, { "7", "x7" }, { "8", "x8" }, { "9", "x9" }, { "10", "x10" } };
    inline constexpr Choice GlyphChoices[] = { { "auto", N_("Automatic") }, { "xbox360", "Xbox 360" },
        { "xboxone", N_("Xbox One / Series"), "xbox" }, { "playstation", "PlayStation" }, { "nintendo", "Nintendo" },
        { "keyboard", N_("Keyboard") } };
    // The Controller list, [input] device: Automatic (the keyboard and the first gamepad are Player 1) or Separated
    // (each device a player of its own, in the order of their first press).
    inline constexpr Choice DeviceChoices[] = { { "auto", N_("Automatic") }, { "separated", N_("Separated") } };
    // The list's value for the saved [input] device and keyboard_player: "keyboard" and "gamepad" (one device,
    // before 0.10.0) read as "auto", "auto" with keyboard_player player1 or player2 (the 0.10.0 betas' two-player
    // entries) as "separated".
    std::string DeviceChoice(const std::string& device, const std::string& keyboardPlayer);
    // The [input] keys a value of the list writes; keyboard_player=shared clears a former two-player entry.
    std::vector<std::pair<std::string, std::string>> DeviceChoiceSettings(const std::string& value);
    // [launcher] builds_at_once and play_beside_builds (Settings > General > Installs).
    inline constexpr Choice BuildsAtOnceChoices[] = { { "auto", N_("Automatic") }, { "1", "1" }, { "2", "2" },
        { "3", "3" }, { "4", "4" }, { "all", N_("No limit") } };
    inline constexpr Choice PlayBesideChoices[] = { { "auto", N_("Automatic") }, { "1", N_("Always") },
        { "0", N_("Never") } };
    inline constexpr Choice FilterChoices[] = { { "1", N_("Trilinear") }, { "2", N_("Anisotropic 2x") },
        { "4", N_("Anisotropic 4x") }, { "8", N_("Anisotropic 8x") }, { "16", N_("Anisotropic 16x") } };
    // The game's FXAA pass (Swap Force, Trap Team): the values are the runtime's edge_smoothing (docs/settings.md).
    inline constexpr Choice EdgeSmoothingChoices[] = { { "game", N_("Game") }, { "light", N_("Gentle") },
        { "off", N_("None") } };
    // FSR 3's presets (upscaler=fsr3), from the sharpest: the values are the runtime's fsr_quality, the labels AMD's names
    // (docs/settings.md). Native AA renders at full size (FSR as anti-aliasing); Quality, the second, is the default.
    inline constexpr Choice FsrQualityChoices[] = { { "native", N_("Native AA") }, { "quality", N_("Quality") },
        { "balanced", N_("Balanced") }, { "performance", N_("Performance") },
        { "ultra_performance", N_("Ultra Performance") } };
    // [<game>.video] upscaler: none, AMD FSR 1 (spatial), FSR 3 (temporal); the runtime's values.
    inline constexpr Choice UpscalerChoices[] = { { "off", N_("None") }, { "fsr1", "FSR 1" }, { "fsr3", "FSR 3" } };
    // FSR 1 has no Native AA: its list starts at Quality, which a saved "native" shows as (what the game runs then).
    inline std::span<const Choice> FsrQualityChoicesOf(std::string_view upscaler)
    {
        return upscaler == "fsr1" ? std::span<const Choice>(FsrQualityChoices).subspan(1) : FsrQualityChoices;
    }
    // The index of Quality, the default, in FsrQualityChoicesOf(upscaler).
    inline int FsrQualityDefault(std::string_view upscaler) { return upscaler == "fsr1" ? 0 : 1; }
    // [<game>.video] gpu_backend, Windows only (the other systems have one graphics API): Direct3D 12 by default, the game
    // starts the other one when the chosen one cannot (docs/settings.md).
    inline constexpr Choice GpuBackendChoices[] = { { "d3d12", "Direct3D 12" }, { "vulkan", "Vulkan" } };
#if defined(_WIN32)
    inline constexpr bool GpuBackendShown = true;
#else
    inline constexpr bool GpuBackendShown = false;
#endif
    // [<game>.audio] speakers: auto is 5.1 when the output device has six channels or more.
    inline constexpr Choice TouchStickChoices[] = { { "floating", N_("Floating") }, { "fixed", N_("Fixed") } };
    inline constexpr Choice SpeakerChoices[] = { { "auto", N_("Auto") }, { "stereo", N_("Stereo") }, { "5.1", "5.1" } };
    inline constexpr Choice PortalChoices[] = { { "auto", N_("Automatic detection") },
        { "emulated", N_("Virtual (no portal needed)") },
        { "real", N_("Real portal (Wii, PlayStation, Xbox)"), "hid usb" } };
    inline constexpr Choice LanguageChoices[] = { { "en", "English" }, { "fr", "Français" }, { "de", "Deutsch" },
        { "es", "Español" }, { "it", "Italiano" }, { "nl", "Nederlands" }, { "sv", "Svenska" }, { "no", "Norsk" },
        { "da", "Dansk" }, { "fi", "Suomi" } };
    // Giants' disc has twelve text and voice languages: Spanish twice (Spain, Latin America) and Portuguese.
    inline constexpr Choice GiantsLanguageChoices[] = { { "en", "English" }, { "fr", "Français" }, { "de", "Deutsch" },
        { "es", "Español" }, { "es-419", "Español (Latinoamérica)" }, { "it", "Italiano" }, { "nl", "Nederlands" },
        { "pt", "Português" }, { "sv", "Svenska" }, { "no", "Norsk" }, { "da", "Dansk" }, { "fi", "Suomi" } };
    // Every language a disc of Swap Force or Trap Team can hold (art::LanguagesOnDisc names them, in this order): Giants' twelve, then
    // the other languages of the engines' list. A name the font cannot draw (Cyrillic, Greek, Japanese, Korean, Chinese) is the
    // launcher's own word for the language, translated; the others are the language's own name, as above.
    inline constexpr Choice AllLanguageChoices[] = { { "en", "English" }, { "fr", "Français" }, { "de", "Deutsch" },
        { "es", "Español" }, { "es-419", "Español (Latinoamérica)" }, { "it", "Italiano" }, { "nl", "Nederlands" },
        { "pt", "Português" }, { "sv", "Svenska" }, { "no", "Norsk" }, { "da", "Dansk" }, { "fi", "Suomi" },
        { "pl", "Polski" }, { "ru", N_("Russian") }, { "cs", "Čeština" }, { "hu", "Magyar" }, { "tr", "Türkçe" },
        { "el", N_("Greek") }, { "ja", N_("Japanese") }, { "ko", N_("Korean") }, { "zh", N_("Chinese") } };
    // An empty voice_language: the voices follow the text (GameLanguageToPass).
    inline constexpr Choice SameAsText{ "", N_("Same as text") };

    inline int ChoiceIndex(std::span<const Choice> choices, const std::string& value, int fallback)
    {
        for (size_t i = 0; i < choices.size(); i++)
            if (value == choices[i].value)
                return int(i);
        for (size_t i = 0; i < choices.size(); i++)
            if (choices[i].aliases != nullptr &&
                (" " + std::string(choices[i].aliases) + " ").find(" " + value + " ") != std::string::npos)
                return int(i);
        return fallback;
    }

    // The language choices a disc holds (OffersLanguage, launcher.h), in their order; every choice when the list is empty (not known).
    inline std::vector<Choice> ChoicesOnDisc(std::span<const Choice> choices, const std::vector<std::string>& onDisc)
    {
        std::vector<Choice> shown;
        for (const Choice& choice : choices)
            if (OffersLanguage(onDisc, choice.value))
                shown.push_back(choice);
        return shown;
    }

    // A game's text (`voice` false) or voice language choices: those its disc holds (stored at the last disc check), else a short list
    // (a game checked before this was stored: Swap Force's was English and French, Trap Team's is English, the one language every disc
    // of it can hold). Swap Force and Trap Team name any language of AllLanguageChoices, the discs differing by release. The choice
    // shown when the saved one is not among them is the first, the game's default ("Same as text" for voices).
    inline std::vector<Choice> GameLanguageChoices(const LauncherConfig& config, std::string_view game, bool voice)
    {
        const art::DiscLanguages onDisc = StoredDiscLanguages(config, game);
        std::vector<std::string> fewer;
        if (game == "swapforce")
            fewer = { "en", "fr" };
        else if (game == "imaginators")
            fewer = { "fr" }; // its one known disc has no English
        else if (IsCtrGame(game))
            fewer = { "en" };
        else if (const std::string_view first = FirstEdition(game);
            first == "trapteam" || first == "superchargers" || first == "imaginators")
            fewer = { "en" };
        else if (game == "ssa_wiiu")
            fewer = { "ja" };
        std::span<const Choice> all = LanguageChoices;
        if (const std::string_view first = FirstEdition(game); game == "ssa_wiiu" || IsCtrGame(game) ||
                                                               first == "swapforce" || first == "trapteam" ||
                                                               first == "superchargers" || first == "imaginators")
            all = AllLanguageChoices;
        else if (game == "giants")
            all = GiantsLanguageChoices;
        const std::vector<std::string>& held = voice ? onDisc.voice : onDisc.text;
        std::vector<Choice> shown = ChoicesOnDisc(all, held.empty() ? fewer : held);
        if (shown.empty()) // a stored list of codes the launcher does not know: as if it were not stored
            shown = ChoicesOnDisc(all, fewer);
        if (voice && game != "trapteam" && game != "trapteam_wiiu") // Trap Team has one choice for both
            shown.insert(shown.begin(), SameAsText);
        return shown;
    }

    // ---- Files and images -----------------------------------------------------------------------------------------

    bool ReadWholeFile(const std::string& path, std::vector<uint8_t>& out);
    // The save dialog's answer for the problem report (support page): writes the text it was given to the file chosen. Tests call it.
    void SDLCALL SaveReport(void* userdata, const char* const* files, int filter);
    // `maxSide`: a picture wider or higher than that is refused before it is decoded (PngFits); 0: any.
    SDL_Texture* LoadPng(SDL_Renderer* renderer, std::span<const uint8_t> png, int maxSide = 0);
    bool PngFits(std::span<const uint8_t> png, int maxSide);
    SDL_Texture* LoadPngFile(SDL_Renderer* renderer, const std::string& path);
    SDL_Texture* LoadRgba(SDL_Renderer* renderer, const std::vector<uint8_t>& rgba, int width, int height);
    ImTextureRef Ref(SDL_Texture* texture);
    // Opens a folder in Explorer / the Finder / the file manager (a path, not a URL: spaces and accents are fine).
    bool OpenFolder(const std::filesystem::path& folder);
    // The system's file dialog for one picture (PNG, JPEG); empty when the player cancels.
    std::string ChoosePicture(SDL_Window* window);
    // The system's file dialog, waited for: the files (or the folder) chosen, none when the player cancels. `location`: the
    // folder it opens in, or the file a save dialog offers.
    std::vector<std::string> ChooseFiles(SDL_Window* window, SDL_FileDialogType type, const char* title,
        std::span<const SDL_DialogFileFilter> filters, bool many, const char* location = nullptr);
    // A folder dialog left open beside the window: the answer arrives on a thread of its own (Chosen, `this` as its
    // userdata) and waits here for the window's next frame (Take: the folder, once).
    struct FolderAnswer
    {
        static void SDLCALL Chosen(void* self, const char* const* folders, int filter);
        std::string Take();
        std::mutex mutex;
        std::string folder;
    };
    // A PNG or JPEG file as RGBA; empty when it is not one.
    collection::Image ReadPicture(const std::string& path);

    // ---- Drawing --------------------------------------------------------------------------------------------------

    // ---- Disc verification on a worker thread ---------------------------------------------------------------------

    struct VerifyJob
    {
        std::thread thread;
        std::atomic<bool> done{ false };
        std::atomic<float> progress{ 0 };
        std::mutex mutex;
        std::string stage;
        GameSourceCheck check;
        TitleMetadata meta;
        LauncherAssets::Provider
            assets; // the disc's art and figure pictures, cached here too (4 s on the UI thread before)

        // The game's scenes (art::ExtractScenes), read from the disc after the check: Giants' take a few seconds, and
        // the page already shows the menu painting meanwhile. Stopped at the next scene when the launcher quits.
        std::thread scenes;
        std::atomic<bool> stopScenes{ false };

        ~VerifyJob()
        {
            Join();
            StopScenes();
        }
        void Join()
        {
            if (thread.joinable())
                thread.join();
        }
        void StopScenes()
        {
            stopScenes = true;
            if (scenes.joinable())
                scenes.join();
        }
        void StartScenes(const std::string& image, const std::string& game);
        std::string Stage()
        {
            std::lock_guard lock(mutex);
            return stage;
        }
        void Start(const std::string& image, const GameInfo& game, const std::filesystem::path& builder = {},
            const std::string& kitVersion = {}, const std::string& update = {});
    };

    // "Test the portal": the runtime's --portal-probe, on a worker thread.
    struct ProbeJob
    {
        std::thread thread;
        std::atomic<bool> done{ true }, ran{ false }; // `ran`: a result is there to show
        PortalProbeResult result;
        ~ProbeJob() { Join(); }
        void Join()
        {
            if (thread.joinable())
                thread.join();
        }
        void Start(const std::string& runtime)
        {
            Join();
            done = false;
            ran = true;
            thread = std::thread([this, runtime] {
                result = RunPortalProbe(runtime);
                done = true;
            });
        }
    };

    // "Set up the portal": an Xbox 360 portal's driver on Windows (portal_driver.h), on a worker thread.
    struct PortalDriverJob
    {
        std::thread thread;
        std::atomic<bool> done{ true }, stop{ false };
        portaldriver::Result result = portaldriver::Result::Done;
        bool ran = false; // a result is there to show, or to test the portal again after
        ~PortalDriverJob()
        {
            stop = true;
            Join();
        }
        void Join()
        {
            if (thread.joinable())
                thread.join();
        }
        void Start(void* window)
        {
            Join();
            done = false;
            ran = true;
            thread = std::thread([this, window] {
                result = portaldriver::Run(window, stop);
                done = true;
            });
        }
    };

    // Home's "Choose your discs": FindDiscs on a worker thread.
    struct DiscScanJob
    {
        std::thread thread;
        std::atomic<bool> done{ false };
        std::vector<FoundDisc> found;
        bool running = false; // started and not yet taken
        ~DiscScanJob() { Join(); }
        void Join()
        {
            if (thread.joinable())
                thread.join();
        }
        void Start(const std::string& folder)
        {
            Join();
            done = false;
            running = true;
            thread = std::thread([this, folder] {
                found = FindDiscs(folder);
                done = true;
            });
        }
        std::optional<std::vector<FoundDisc>> Take()
        {
            if (!running || !done)
                return std::nullopt;
            Join();
            running = false;
            return std::move(found);
        }
    };

    // Home is the menu (the title opens it), Play is the game art and the main button, Collection is the
    // figures (its sidebar row), the gear opens the launcher's Settings, and the game's Settings button (on its Play
    // page) opens that game's own settings.
    enum class Page
    {
        Home,
        Play,
        Collection,
        Settings,
        GameSettings,
        Achievements,
        Online,
        Chests, // Imaginite chests (chests_page.cpp)
        Tasks // what runs in the background (tasks_page.cpp)
    };
    // A page of the shown game opened from its Play page, which closes back to it.
    constexpr bool GameSubPage(Page page)
    {
        return page == Page::GameSettings || page == Page::Achievements || page == Page::Chests || page == Page::Online;
    }
    enum class SettingsTab
    {
        General,
        Controls,
        Portal,
        Help
    };
    enum class GameTab
    {
        Picture,
        Controls,
        Sound, // and language
        Manage,
        Extras, // the tweaks and the cheats
        Online
    };
    // The tabs of a game's settings, the first ones of GameTab: none for a Wii or a phone game, which has few settings on one
    // page. No online play yet on the Wii U; nothing in Extras on the 3DS.
    inline int GameTabCount(const GameInfo& game)
    {
        switch (game.platform)
        {
        case GamePlatform::Xbox360: return int(GameTab::Online) + 1;
        case GamePlatform::WiiU: return int(GameTab::Extras) + 1;
        case GamePlatform::N3DS: return int(GameTab::Extras);
        default: return 0;
        }
    }
    // The part of a game tab a link opens: one of Controls' two pages, or one of Manage's folded rows.
    enum class GameSection
    {
        None,
        Keyboard,
        Controller,
        Disc,
        Saves,
        Repair
    };
    enum class DiscState
    {
        None,
        Verifying,
        Ready,
        Failed
    };
    // Everything a game can be in, read from its slot by App::SlotStatus: the one place that decides (docs/launcher_ui.md).
    enum class SlotState
    {
        NoDisc,
        Checking,
        DiscGone,
        DiscUnreadable,
        DiscWrong,
        DiscUnknown,
        DiscNotGame,
        DataDamaged,
        DiscDamaged, // the image check found it damaged (disc_check.h)
        DownloadingTools,
        Installing,
        Updating,
        Finishing,
        Waiting, // a build waiting for its turn (BuildMayStartNow)
        Failed,
        Interrupted,
        ReadyToInstall,
        UpdateAvailable,
        Ready,
        Running
    };
    // The shape and colour that say a game's state: never the colour alone (the sidebar, Home's cards, the page). IconOf: the
    // state's own icon (a disc, an update, a download...), else the status's.
    ui::Status StatusOf(SlotState state);
    ui::Icon IconOf(SlotState state);
    // Where the keyboard and pad focus goes on the next frame: the sidebar's current row, or the page's first control.
    enum class FocusTo
    {
        None,
        Sidebar,
        Page
    };

    class App;

    // A picture from the disc and the part of it that is drawn (a logo's opaque bounds: the disc's logos have wide empty
    // margins), possibly made smaller once on the CPU: the renderer has no mipmaps, so art drawn much smaller than its
    // size would shimmer.
    struct ArtTexture
    {
        SDL_Texture* texture = nullptr;
        ImVec2 uv0{ 0, 0 }, uv1{ 1, 1 };
        float aspect = 2; // width / height of that part
        bool pending = false; // still being read by App::m_pictures (CachedArt)
        uint64_t readyAt = 0; // when it arrived, for its fade (FadeIn); 0: shown whole

        explicit operator bool() const { return texture != nullptr; }
        void Destroy()
        {
            if (texture != nullptr)
                SDL_DestroyTexture(texture);
            texture = nullptr;
        }
    };
    // Loads a PNG; `crop`: to its opaque bounds; `maxWidth` > 0: averaged down to at most that many pixels wide. Empty if
    // the file can't be read.
    ArtTexture LoadArt(SDL_Renderer* renderer, const std::string& path, bool crop, int maxWidth = 0);
    // The same, without the texture: what the loader's thread does (picture_loader.h).
    DecodedPicture DecodeArt(const std::string& path, bool crop, int maxWidth = 0);
    // A picture's opacity `readyAt` ms after it arrived: a short fade in, whole with reduced motion (readyAt 0). Marks
    // the frame as animating while it fades.
    float FadeIn(uint64_t readyAt);
    inline constexpr const char* FigurePictureKey =
        "fig "; // App::m_pictures' keys: a figure's picture (CollectionPage)
    inline constexpr const char* ArtPictureKey = "art "; // a game's backdrop or logo (CachedArt)
    using ui::GradientRect; // a rounded rectangle filled with a vertical gradient (components/core.h)
    // Whether the system asks for less motion (macOS: Reduce motion; Windows: animations off). [launcher] reduce_motion
    // = 1 / 0 overrides it.
    bool SystemReducesMotion();

    // One game's state in the window: its disc and install, its art, its saves' backups, its collection page. Each game
    // the player opens keeps one for the session, so going back to it is instant; its jobs go on in the background.
    struct GameSlot
    {
        GameSlot(const GameInfo& info, App& app) : game(info), collection(std::make_unique<CollectionPage>(app)) {}
        const GameInfo& game;
        bool started = false; // its remembered disc has been sent to the check
        bool discQueued = false; // it has a remembered disc, not checked yet (its line says so)
        uint64_t appCheckedMs = 0; // Android: when its app was last looked for (AppMissing)
        bool appMissing = false;
        std::string chosen;
        std::string chosenRuntime; // the game built for the chosen disc, if any
        DiscState disc = DiscState::None;
        std::string discPath;
        uint64_t discSize = 0;
        VerifyJob verify;
        // "Copy files" (game_copy.h): what the game's copy is, whether discPath is that copy (the game plays from
        // it, the disc image is not needed), and the copy being made.
        gamedata::Status copy;
        bool fromCopy = false;
        GameCopyJob copyJob;
        std::string copyMessage; // why the last copy didn't finish
        // The image check (disc_check.h) of the verified disc (its image or its copy): wanted (it runs when its turn
        // comes: one at a time, never while a game runs), running, its result. An install waits for it (its first row).
        disccheck::Job discCheck;
        bool discCheckWanted = false;
        std::optional<disccheck::Result> discChecked;
        bool installAfterCheck = false; // INSTALL was pressed before the check's end
        bool checkUsed = false; // this install started with the check: its row in the checklist
        InstallProgress::Step checkStep;
        std::string checkError; // the check found the image damaged: the install stopped there
        // Game settings > Game > Portable copy (portable_export.h): the export running, the last one made, why the last one failed.
        PortableExportJob portableJob;
        std::filesystem::path portablePath;
        std::string portableMessage;
        // The export dialog, read when it opens: the HD textures' size (0: none made), the switch, the settings' summary.
        uint64_t portableHdBytes = 0;
        bool portableHd = false;
        std::string portableSettings;
        GameSourceCheck check;
        TitleMetadata meta;
        LauncherAssets::Provider assets;
        SDL_Texture* icon = nullptr;
        ArtTexture logo; // the game's logo, cropped, from the player's disc once verified (game page)
        // Install state for the verified disc.
        std::optional<InstallKit> kit;
        InstalledGame installed;
        std::string ownRuntime; // a runtime the player set up (FindRuntime): no install needed
        GameInstaller installer;
        // Game settings > Video > Use HD textures (docs/tools/hd_textures.md): the kit's texture step alone, and how the last one ended.
        GameInstaller hdJob;
        bool hdWatch = false; // hdJob was started and its end is not handled yet
        bool hdWaiting =
            false; // turned on while other builds hold every place (BuildMayStartNow): FinishHdTextures starts it
        uint64_t waitSince = 0; // when it began to wait its turn (WaitsItsTurn): first come, first served
        bool hdOn = false; // it makes the pack (else it removes it)
        std::string hdMessage; // why the last one failed, in the launcher's language
        // Game settings > Language > More languages (languages_page.cpp): the kit's step alone, and how the last one ended.
        GameInstaller languagesJob;
        bool languagesWatch = false,
             languagesOn = false; // its end is not handled yet; it adds them (else removes them)
        bool languagesAsked = false; // the running installation adds them at its end
        bool languagesWaiting = false; // their disc was given while the game's file was checked: used once it is
        bool languagesQueued = false; // as hdWaiting: FinishLanguages starts them
        std::string languagesMessage; // why the last one failed
        KitDownloader kitDownload; // the first step of an install when there is no kit yet
        EditionFileJob editionJob; // "Ask for this version": reading the refused disc
        std::string editionFile; // the file it saved, to drop in the form that opened
        std::string kitError; // why the downloaded kit can't be used
        bool kitUsed = false; // this install started with that download
        bool kitWaiting = false; // past its disc check while another tools download runs: PollInstall goes on after it
        bool buildWaiting =
            false; // ready to build while other builds hold every place (BuildMayStartNow): PollInstall starts it
        InstallProgress::Step waitStep;
        std::string kitTag; // the release whose kit that download fetches
        bool skipUpdate = false; // "Play without updating", until the launcher is closed
        InstallProgress::Step kitStep;
        std::string installSha; // the disc being installed
        std::string installKitVersion;
        bool installView = false; // the progress card replaces the logo
        bool installLog = false; // "Show details"
        InstallProgress installPast; // an install of an earlier launcher session, read back from its install.log
        uint32_t installPastPid = 0; // its Arkeyan-Builder, if that one may still be running
        uint64_t installPastCheck = 0; // when to look again whether it still runs

        // Game settings > Saves: the saves' backups (save_backup.h), read when the tab opens and after a restore.
        std::vector<savebackup::Entry> saveBackups;
        bool saveBackupsLoaded = false;
        // Game settings > Game: what delete and uninstall would free, read when the tab opens and after an action.
        GameDataSizes dataSizes;
        bool dataSizesLoaded = false;

        // The collection page and its state.
        std::unique_ptr<CollectionPage> collection;
    };

    class App
    {
    public:
        App(const GameInfo& game, const std::string& configPath, LauncherConfig& config,
            const LauncherOptions& options = {});
        ~App() { Shutdown(); }
        std::string Run();
        const GameInfo& ChosenGame() const { return m_s->game; } // the game that was shown when Run returned
        const std::string& ChosenRuntime() const { return m_s->chosenRuntime; }
        int TestFailures() const { return m_testFailures; } // ARKEYAN_LAUNCHER_TEST_SWITCH: the checks that failed
        // What a game is doing, in a few words, for the sidebar and Home: the same state the game page draws, read from
        // the game's own slot. `progress` is 0..1 while it installs or updates.
        struct SlotLine
        {
            std::string text;
            unsigned dot;
            float progress = -1;
            SlotState state = SlotState::NoDisc;
            std::string button; // the game page's main button: its label
            bool buttonEnabled = true; // and whether it can be pressed
        };
        SlotLine SlotStatus(GameSlot* slot);
        SlotLine SlotLineOf(GameSlot* slot); // the same, as if no game were running
        // The game's row and card: its shown edition's line, or another edition's work, which goes on after a switch.
        SlotLine GameLine(GameSlot& slot);
        GameSlot* WorkingEdition(const GameInfo& shown); // the game's other edition at work; null: none
        // The sidebar's block of what runs in the background, over the Collection: nothing when nothing does.
        std::vector<GameSlot*> WorkingSlots();
        // What a game's slot works on or waits for, in SlotLineOf's order: one line a game.
        enum class TaskKind
        {
            None,
            Install, // or an update
            Languages,
            HdTextures,
            Copy,
            Export
        };
        static TaskKind TaskOf(const GameSlot& slot);
        // What ended since the launcher opened, the newest first: the Tasks page keeps it, the sidebar until it is seen.
        struct TaskResult
        {
            const GameInfo* game;
            TaskKind kind;
            std::string text;
            bool failed;
            int64_t at; // UTC, seconds
            uint64_t shownAt = 0;
            bool seen = false;
        };
        std::string TaskName(const GameInfo& game) const;
        std::string TaskStep(GameSlot& slot);
        void StopTask(GameSlot& slot);
        void OpenTask(GameSlot& slot, TaskKind kind); // the page that shows the work, with its Stop
        void InstallFailed(); // m_s's: the same
        void KeepResult(TaskKind kind, const std::string& text, bool failed); // m_s's work ended: its line
        void TaskEnded(TaskKind kind, const std::string& text, bool failed); // and a message
        void TaskStopped(const std::string& text); // by the player: the message alone
        std::vector<TaskResult*> NewResults();
        bool TasksKeepGames() const; // the games wait for what runs now
        float TasksHeight(size_t rows) const;
        void DrawTasks(const std::vector<GameSlot*>& tasks, const std::vector<TaskResult*>& results);
        void DrawPhoneTasks(const std::vector<GameSlot*>& tasks, const std::vector<TaskResult*>& results, float width);
        void DrawTaskRow(GameSlot& slot);
        void DrawTasksPage();
        void DrawBuildLimits(); // Settings > General > Installs
        void UpdateTaskbar();
        float PlayBandH() const; // space reserved only for the pad legend on the game page
        void
        DrawPortalStatus(); // "Portal: <model>" or "Portal: not detected", with its tooltip; nothing when HID is unavailable

    private:
        friend struct ReviewChecks;
        friend struct OnlineUiChecks;
        friend struct PerformanceProbe;
        bool Init();
        void Shutdown();
        bool LoadFonts();
        void HandleEvent(const SDL_Event& event);
        bool CaptureToyboxPad(const SDL_Event& event);
        void ExpireToyboxPadCapture(uint64_t now); // a controller capture ends after a few seconds without a press
        static int VisibilityWait(int requested, SDL_WindowFlags flags);
        int ContentWait();
        int IdleWait(); // how long the loop may sleep before the next frame, in ms (0: draw now)
        static constexpr int RoomWaitMs = 4; // at most, while an online room is open
        void Frame();
        void DrawBackdrop();
        void DrawSidebar();
        void DrawHome();
        void DrawCompactHome(); // phone_home.cpp: Home with no sidebar (CompactLayout)
        void DrawCompactBar(); // the Back bar over the other pages, in its place
        // Started by RecompLauncher on Android: pick a game, choose its file, wait, play. The rest is in the game's own
        // menu or RecompLauncher's (docs/recomplauncher.md, "On Android").
        bool BareFlow() const;
        bool SettingsOnPage() const; // the shown game's page has its settings button
        ui::GameCardOptions GameCardOf(const LauncherGameEntry& entry, const SlotLine& line); // Home's card, no logo
        struct PlayState
        {
            const SlotLine& slot;
            bool running, stopping, showGame, installing, noDisc, ready, verifying, install, update, detailed;
        };
        void DrawPlay();
        void DrawOnline();
        void OpenRoomPage();
        void OpenRoomPicker();
        void DrawRoomPicker();
        bool SetRoomSeat(size_t seat, const std::string& path);
        bool ConfirmRoomLeave(std::function<void()> action);
        void ResolveRoomLeave(bool leave);
        void DrawRoomLeave();
        void RequestQuit();
        void DrawGameOnline(); // the game's Online tab: Solo, Host or Join, and what each needs
        void DrawOnlineMode(const char* id, float width = 0); // Solo, Host or Join, saved at once
        void DrawOnlineMenu(const char* id); // the game page's Online menu: the mode, Join's room code, and the tab
        // Join's room code: the masked field, Paste, Show; true when it changed. `onMenu`: buttons darker than the menu.
        bool DrawRoomCodeField(float width, bool onMenu = false);
        bool PasteRoomCode(std::string_view text); // the room code from the clipboard, trimmed, saved; false when blank
        static constexpr float OnlineMenuWidth = 300;
        void DrawRoomPlayers(const online::Status& status);
        void DrawRoomInvite(const online::Status& status);
        bool DrawOnlineHelp(const OnlineHelp& help); // true when its action was pressed
        void LoadOnlineFields();
        void SaveOnlineFields();
        void OpenOnlineTab();
        void StartOnline(); // HOST A ROOM / JOIN A ROOM: the room page, opened or joined with the tab's settings
        bool BeginRoom();
        bool RoomOpen() const; // a room waits or holds both players (the player may be choosing figures meanwhile)
        bool OpenOnline();
        void PollOnline();
        void CloseOnline();
        void CloseOnlineForDisc();
        void LaunchOnline();
        void PollRoomLink();
        void RunRoomAction(const toyboxlink::Message& message);
        roomlink::Room RoomForGame() const;
        bool RoomInGame() const; // the running game's menu shows the room
        void StartRoom(); // host: Start pressed
        void SendLastSave();
        void NewRoomCode();
        void BackToGame();
        void RoomToast(const std::string& text, ui::ToastKind kind = ui::ToastKind::Info);
        void RecoverOnline();
        // `side`: "host" or "join", the side this player was on; "": as the Online tab is set.
        void PlayTogetherAgain(const std::string& game, bool automatic, const std::string& side);
        void TestOnlineScript(uint64_t now);
        void DrawChests();
        std::string DrawPlayHeading(
            const PlayState& play, const ArtTexture* logo, ImVec2 titleAt, ImVec2 titleSize, ImVec2 at, float leftW);
        void DrawPlayAction(const PlayState& play, ImVec2 at, float leftW, const std::string& status);
        void DrawPlayPickers(bool running, ImVec2 at, float leftW);
        void DrawPlayHint(const PlayState& play, ImVec2 at, float leftW);
        void DrawPlayDiscError(float left, float leftW);
        // "Ask for this version": its label, then what it does.
        std::string AskEditionLabel() const;
        void AskEdition();
        void DrawAskEdition(ui::ButtonOptions options);
        std::string EditionText() const;
        void FinishEditionFile();
        void DrawPlayDiscActions(const PlayState& play, ImVec2 at, float leftW, float pillY);
        void DrawPlayProgress(ImVec2 position, ImVec2 available);
        void DrawHeroInstall(ImVec2 at, float width);
        void DrawHeroSteps(ImVec2 at, ImVec2 size);
        void TestHeroScript(uint64_t now);
        void TestHeroNavigation();
        void DrawSettings(); // the launcher's settings (the gear): Controls, Launcher, Support, About
        void DrawControls();
        // Settings > Controls' global layout every game inherits, under the controller choice (controls_page.cpp).
        void DrawGlobalControls();
        void DrawToyboxKeys();
        // A game's tabs' rows (controls_page.cpp); a key cap and a pad select also draw the global layout's (empty game).
        void DrawKeyCrosses(const std::string& game, std::span<const GameKey> keys);
        void DrawKeyRows(const std::string& game, std::span<const GameKey> keys);
        void DrawKeyCap(const std::string& game, const GameKey& key, const std::string& purpose);
        void DrawMouseRows(const std::string& game, std::span<const GameKey> keys);
        void DrawPadSelect(const std::string& game, int button);
        void DrawPadRows(const std::string& game);
        void DrawRumbleRows(const std::string& scope);
        void DrawLauncherTab();
        // The Games folder (games_folder_page.cpp): the setting, the move with its progress and Stop, and the question
        // asked when the folder is missing at Play or Install.
        void DrawGamesFolder();
        void ChooseGamesFolder(const std::filesystem::path& folder);
        void DrawGamesVolumes(); // Android's Choose...: this device, or an SD card
        void PollGamesMove();
        bool GamesBusy() const; // a game runs or builds: the games can't move now
        bool GamesFolderMissingFirst(std::function<void()> retry);
        void DrawGamesFolderMissing();
        void DrawLauncherLanguage(); // Settings > Launcher > Language
        void DrawGamesShown(); // Settings > General > Games shown: [launcher] hidden_games
        void DrawFigurePictures(); // Settings > Launcher > Collection: which game's pictures the figures show
        void UpdateLanguage(); // each frame: the text follows [launcher] language, never the shown game's
        void DrawSupport(); // support_page.cpp: logs and the problem report
        // A game's own settings (game_settings_page.cpp), opened from the Settings button on its Play page.
        void DrawGameSettings();
        // A game's achievements and play time (achievements_page.cpp), opened from its Play page.
        void DrawAchievements();
        void RefreshProgress(bool force = false);
        void RefreshChests(bool force = false); // chests_page.cpp
        void TestChestsScript(uint64_t now);
        // Player profiles (profiles_page.cpp, launcher/profiles.h): the active one's environment and settings.
        void LoadProfiles();
        void UseProfileEnvironment();
        LauncherConfig ProfileConfig() const;
        bool SaveConfig(); // m_config to launcher.ini, and the player's part to the profile's file
        std::string GameSettingsPath() const;
        void TakeBackGameSettings();
        void SwitchProfile(const std::string& id);
        void RememberProfileGame(const std::string& game);
        unsigned ReadableAccent(const char* game, float contrast = 4.5f) const;
        std::string ProfileName(const profiles::Profile& profile) const; // "Player 1" for the first until it is named
        unsigned ProfileColor(const profiles::Profile& profile) const;
        void DrawAvatar(ImDrawList* draw, ImVec2 center, float radius, const profiles::Profile& profile);
        void DrawProfileButton();
        void OpenProfileEditor(const std::string& id); // empty: a new profile
        void DrawProfileEditor();
        void DrawProfiles(); // the profile menu's Manage profiles dialog, and the editor over it
        bool m_profilesOpen = false;
        bool m_globalKeysOpen = false, m_toyboxShortcutsOpen = false; // Settings > Controls' folded sections
        void DrawGlobalKeys();
        bool DrawFold(const char* title, bool* open);
        void DrawPortalTab();
        std::string m_profileToRemove; // the profile whose removal waits for its confirmation
        const ArtTexture* AchievementIcon(const std::filesystem::path& image);
        void DrawGameVideo();
        bool DrawFrameRate(const char* video); // the Frame rate limit row; true at 60
        void DrawSecondScreen(const char* video, bool gamePad); // a 3DS or Wii U game's
        void DrawWindowSize(const char* video); // the Video tab's Window size row, and Custom's width and height
        void DrawGameSound();
        void DrawGameKeyboard();
        void DrawGameLanguage();
        void DrawGameDisc();
        void DrawGameData(); // game_data_page.cpp: the Disc section's "Game data" section
        void StartCopy();
        void FinishCopy();
        void RemoveCopy();
        bool CopyInUse() const; // the game runs from the copy, an install or a portable export reads it
        // game_data_page.cpp: the image check. Wanted once a disc is verified (its kept result read back when the file
        // is unchanged), run by RunDiscChecks, shown as the Disc section's pill; the dialog after a game whose movies didn't
        // open (OfferDiscCheck, from PollGame).
        void WantDiscCheck(bool again = false); // again: "Check again", the kept result is forgotten
        void RunDiscChecks(); // starts the next wanted check (all slots)
        void StopDiscChecks(); // a game starts: the running check stops and runs again later
        void FinishDiscCheck();
        void ContinueAfterCheck(); // an install waiting for the check
        static bool DiscDamaged(const GameSlot& slot); // checked, and not to be installed or copied
        static bool DiscChecking(const GameSlot& slot); // verified, the check not done yet
        void DrawDiscCheck(); // the Disc section's pill and its line
        void DrawCheckAgain();
        void OfferDiscCheck(const GameInfo& game);
        void DrawDiscOffer();
        void CancelInstall(); // the install card's Cancel
        void ContinueInstall(); // StartInstall's end: the kit, then the builder
        void DrawSaveBackups();
        void RefreshSaveBackups();
        void RestoreSaveBackup(const std::string& stamp);
        // Export and import of the saves (save_transfer.h): the file dialog, then a toast. `name`: the file offered, no date.
        void ExportSaves(const std::vector<savetransfer::GameSaves>& games, const std::string& name);
        void ImportSaves(const std::vector<savetransfer::GameSaves>& games);
        void ShowGameTab(GameTab tab, GameSection section = GameSection::None);
        void DrawGameControls();
        void DrawGameManage();
        void DrawGameExtras();
        void DrawNightmareRow();
        void DrawCheatRows(uint32_t offered);
        void DrawGameRepair();
        void DrawPortableDialog();
        void DrawGameController();
        void DrawUpdateAll(ImVec2 right);
        void CreateShortcut();
        void DrawHdTextures(); // the Video tab's "Use HD textures" row: the switch
        void TestHdTexturesScript(uint64_t now);
        void TestLanguagesScript(uint64_t now);
        void TestTasksScript(uint64_t now); // tasks_page.cpp
        void DrawHdStatus(); // under the Video list: the work's progress and Stop, or why it failed
        bool HdTexturesOffered() const; // the kit doubles this game's textures from its disc (every game)
        bool HdTexturesWanted(const GameSlot& slot) const;
        std::filesystem::path HdTexturesFolder() const; // the active game's textures-hd, where its build reads them
        void SetHdTextures(bool on);
        void StartHdTextures(bool on);
        void FinishHdTextures();
        bool AnyHdTextures() const;
        bool LanguagesAdded() const; // the shown Japanese game has another disc's languages
        std::string LanguagesToInstall() const;
        bool AnyLanguagesJob() const;
        void DrawAddedLanguages(); // the settings' section, under the game's languages
        void BrowseLanguages();
        void SetLanguagesDisc(const std::string& path); // empty: removes them
        void StartLanguages(bool on);
        void RefreshAddedLanguages();
        void CleanLanguages(); // what a stopped or failed step left beside them
        void FinishLanguages();
        void DrawPortableExport(); // Manage's "Portable copy" row: the button, the message, the progress
        void OpenPortableExport(); // reads what the export dialog shows
        void StartPortableExport(const std::filesystem::path& folder);
        void FinishPortableExport();
        void ForgetDisc(); // "Remove the disc": the game forgets its image; the built game and the files stay
        void RefreshDataSizes();
        void RunDataAction(const DataResult& result, const char* done); // the toast, and the lists read again
        void RunUninstall(const DataResult& result);
        // "Uninstall everything" (uninstall_page.cpp), in Settings > Launcher: the list, the tick, the hold, the result.
        void DrawUninstallSection();
        void DrawUninstall();
        void OpenUninstall();
        void RunUninstallEverything();
        void ExportFiguresFirst(); // collection_manage.cpp: the existing export, of every figure
        void TestUninstallScript(uint64_t now);
        // The tabs of a settings page: words on one line, an accent line under the selected one; LT / RT change tab.
        // True when the tab changed (by a click or a bumper).
        bool DrawTabBar(const char* const* labels, int count, int* current);
        // A settings page's head: the centred column, the caption over the title (Display) and, when `back`, the Back
        // button at their left. EndSettingsPage closes the column.
        void BeginSettingsPage(const char* id, const char* caption, const char* title, bool back,
            bool focusBack = false); // focusBack: Back is the page's first stop (no tabs)
        void EndSettingsPage() { EndPageColumn(); }
        void DrawAbout(); // update_page.cpp: About
        void DrawUpdates(); // update_page.cpp: check for updates, and the automatic check; in Settings > Launcher
        void StartUpdateCheck(bool manual);
        void PollUpdates();
        bool m_bannerTakesBack = false; // a focused update banner answers B before its page
        float BannerHeight();
        void DrawUpdateBanner(float height);
        void DrawWhatsNew();
        void DrawDowngrade();
        void UpdateLauncherNow(); // the launcher's own update, after the Defender notice
        // defender_notice.cpp: once, on Windows, before the first install or update; true while it holds `then` back.
        bool DefenderNoticeFirst(std::function<void()> then);
        void DrawDefenderNotice();
        // gpu_warning.cpp: before a game's install, when it can't run on this device; true while it holds `then` back.
        // The check runs in the background from the moment a page shows INSTALL (StartGpuCheck).
        void StartGpuCheck();
        bool GpuWarningFirst(std::function<void()> then);
        void DrawGpuWarning();
        void DrawGameStopped();
        // integrity_page.cpp: the file check at start (integrity.h), its dialog and Repair.
        void StartIntegrityCheck();
        void PollIntegrity();
        void DrawIntegrity();
        void RepairFinding(const IntegrityFinding& finding);
        void ShowFinding(IntegrityFinding finding); // in front of the others, the dialog opened on it
        bool KitIntact(); // before an install: false, and the dialog, when the kit lost a file
        void DrawPortalTest(); // support_page.cpp: the "Test the portal" row, inside an open settings table
        void StartPortalTest(const std::string& runtime);
        void DrawPortalResult(); // and what the test found, under the table
        void DrawLogs();
        void OpenProblemReport();
        void BuildProblemReport();
        void DrawProblemReport();
        void DrawToast();
        void DrawQuitPrompt();
        // ARKEYAN_LAUNCHER_TEST_GALLERY (gallery.cpp): every component in every state, page by page, in place of the window's pages.
        void DrawGallery();
        void TestGalleryScript(uint64_t now);

        // Pages and focus (docs/launcher_ui.md, "Navigation model"). The sidebar and the page are separate windows, which the
        // D-pad doesn't cross: LT / RT change tabs, LB / RB the main page. B goes back one step (to Home,
        // then on Home to the sidebar); A on a sidebar row moves the focus into its page.
        void GoTo(Page page);
        void Back();
        void StepMainPage(int step); // LB -1, RB +1
        void TakeFocus(FocusTo where); // after the item that takes the focus when `where` is asked for
        void RequestFocus(FocusTo where)
        {
            m_focusTo = where;
            m_focusShow = ImGui::GetIO().NavVisible;
        }

        // The collection (collection_page.h): its page draws with the widgets below.
        friend class CollectionPage;

        // The game page in the game's own look (game_look.cpp, docs/launcher_ui.md "Each game's look").
        // The hero's main action and separate settings button. Takes the page's first available focus stop.
        struct MainAction
        {
            const char* label;
            bool enabled = true;
            float progress = -1; // 0..1 while busy (checking the disc, installing); < 0 otherwise
            bool indeterminate = false; // busy with no known end: a sweep in place of the percentage
            ui::Icon icon = ui::Icon::None;
            bool danger = false;
            bool gear = true;
            float width = ui::height::MainWidth;
        };
        enum class MainActionHit
        {
            None,
            Main,
            Settings
        };
        MainActionHit DrawMainAction(ImVec2 at, const MainAction& action);
        // A logo inside `size` at `at` (centred, aspect kept), with a soft shadow; `alpha` 0..1.
        void DrawLogo(
            ImDrawList* draw, const ArtTexture& logo, ImVec2 at, ImVec2 size, float alpha = 1, bool shadow = true);
        // A game's mark in a sidebar row: its logo once its disc was read, else its tile (its initials on its colour).
        void DrawGameMark(ImDrawList* draw, const LauncherGameEntry& entry, ImVec2 at, ImVec2 size);
        // The logo's arrival on the game page: 0 when it starts falling, 1 once landed (always 1 with reduced motion).
        float LogoDrop();
        // The game page's logo inside `size` at `at`, falling in on arrival (LogoDrop), with its shadow.
        void DrawHeroLogo(ImDrawList* draw, const ArtTexture& logo, ImVec2 at, ImVec2 size);
        // A game's cached picture (its logo, cropped; its background), at most `maxWidth` pixels wide, loaded once; nullptr
        // before the game's disc was ever read. The sidebar and Home use them for games not yet shown too. `editions`: an
        // edition whose own was never read shows another edition's.
        const ArtTexture* CachedArt(const char* game, LauncherAssets::Role role, int maxWidth, bool editions = true);
        void ForgetCachedArt(const char* game); // its disc was read again
        // Once a frame, before drawing: the pictures m_pictures finished, made textures within a small time budget (every
        // one, at once and without a fade, for the screenshot test: FinishPictures).
        void UploadPictures(bool all = false);
        void FinishPictures();
        void
        PrefetchArt(); // the enabled games' Play page backdrops and logos, so that switching game shows them at once
        // The picture behind a game's page and its Home card: one of the game's cached scenes, picked at random at the
        // first need of this run and kept (never the one of the last run when there are two or more, which settings'
        // `last_scene` records); the disc's menu painting while the scenes are not read yet; empty before any read.
        std::string SceneOf(const char* game);
        bool ReduceMotion() const;
        bool GameMusicOn() const; // [launcher] game_music, on by default
        // The game music's switch and level, in Settings > Launcher and in the game page's speaker menu.
        void DrawGameMusicSwitch(const char* label);
        void DrawGameMusicVolume(float width = -1);
        void DrawGameMusicMenu(const char* id); // the two in the speaker's menu, under the last item
        static constexpr float MusicMenuWidth = 260;

        // A page's centred column (the cursor is at its left): it reaches a few points past each side and over the page's
        // bottom padding, so the clip rect neither shaves the borders at its edges nor cuts the scrolling content short of the window.
        float m_columnBelow = 0;
        bool m_columnLegend = false;
        ImVec2 m_columnAt; // where the column starts (the legend under it)
        float m_columnWidth = 0;
        // `legend`: while a pad is in use the column leaves the foot of the page to a PadLegend (A Select, B Back), drawn by EndPageColumn.
        void BeginPageColumn(const char* id, float width, bool alwaysScrollbar = false, bool legend = false);
        void DrawFootLegend(); // the pad legend at the window's foot, edge to edge
        void CancelCaptures(); // a key, button or click waited for, when its row is left
        bool m_columnScrolls = true; // last frame, the settings column had something to scroll
        void EndPageColumn();
        // A settings row's select: the choices' labels, the value in [section] key; the control column's width.
        bool SettingSelect(
            const char* id, const char* section, const char* key, std::span<const Choice> choices, int fallback);
        void BeginCard(const char* id, ImVec2 size, ImGuiChildFlags flags = ImGuiChildFlags_None);
        void EndCard();

        // Installing the game: the hero progress and its detailed checklist.
        void RefreshInstall();
        bool NeedsInstall() const;
        bool NeedsInstall(const GameSlot& slot) const;
        bool GameInstalled(std::string_view id) const; // built, or the player's own runtime; never makes a slot
        bool Installing() const { return Installing(*m_s); }
        static bool Installing(const GameSlot& slot)
        {
            return slot.installer.Running() || slot.kitDownload.Running() || slot.installAfterCheck ||
                   slot.kitWaiting || slot.buildWaiting || slot.installPast.WaitingForApk();
        }
        void StartInstaller();
        void StartKitDownload();
        bool KitNeedsFetch(
            const GameSlot& slot) const; // no kit, one from an older release, or one that can't build the game
        bool
        UpdateAvailable() const; // the release has a newer version of this game than the one built (docs/updates.md)
        bool UpdateAvailable(const GameSlot& slot) const;
        bool AnyGameUpdate() const;
        std::string GameUpdateNote() const;
        bool ReceiveBetas() const;
        const GameUpdate* PendingUpdate(
            const GameSlot& slot) const; // the game's entry in the release's games line, if any
        std::string WantedKitTag(const GameSlot& slot) const; // the release whose kit INSTALL / UPDATE must be using
        std::string GameVersion(const GameSlot& slot)
            const; // "0.8.2": the built game's, else the kit's, else the release's; "" when unknown
        void StartInstall();
        void PollInstall();
        // "Update all" (Home): the games with an update, one after the other (docs/updates.md).
        int GamesToUpdate() const;
        void StartUpdateAll();
        void CancelUpdateAll();
        void PollUpdateAll();
        bool UpdatingAll() const { return !m_updateAll.queue.empty() || !m_updateAll.current.empty(); }
        int BuildsRunning() const; // Arkeyan-Builder runs of every game, the HD textures alone included
        // What Settings > General > Installs allows (docs/install.md, "Builds at once"). Where a game and a build may not
        // run together, PLAY waits for the builds and a new one for the game. Never together, whatever the setting: a game
        // and the work on its own files, or anything and an online game, whose friend would feel the slowdown.
        std::string BuildsSetting() const; // [launcher] builds_at_once, or what the older switch said
        int BuildPlaces() const; // builds at once
        bool PlaysBesideBuilds() const;
        bool MayRunBeside(const std::string& game) const; // that game and the other games' builds
        bool GameLetsBuild() const; // no game runs, or one that builds may run beside
        // Why its game waits, translated; null: it can start (`online`: for its Online page).
        const char* PlayBlocked(const GameSlot& slot, bool online = false) const;
        bool BuildMayStartNow() const; // the shown game's: a place is free and its turn has come
        int BesideBuild() const; // what a build starting now shares the machine with (SharedBuildJobs)
        static bool WaitsItsTurn(const GameSlot& slot)
        {
            return slot.buildWaiting || slot.hdWaiting || slot.languagesQueued;
        }
        std::string WaitReason(const GameSlot& slot) const; // what it waits for, translated
        struct InstallAction
        {
            std::string label;
            ui::ButtonOptions options;
            ImVec2 offset;
        };
        void DrawInstall(ImVec2 at, ImVec2 size);
        void DrawInstallTitle(const InstallProgress& progress, float left, float width);
        void DrawInstallProgress(const InstallChecklist& list, bool running, float width);
        void DrawInstallChecklist(
            const InstallChecklist& list, const InstallProgress& progress, float left, float width);
        void DrawInstallStep(const InstallChecklist::Row& row, bool current, bool running, float left, float width);
        void DrawInstallMessage(const InstallChecklist& list, const InstallProgress& progress, float width);
        float PrepareInstallActions(std::vector<InstallAction>& actions, const InstallProgress& progress, float width);
        void DrawInstallLog(const InstallProgress& progress, ImVec2 at, ImVec2 size, float width, float buttonsH);
        void DrawInstallActions(const InstallProgress& progress, const std::vector<InstallAction>& actions, ImVec2 at,
            ImVec2 size, float width, float buttonsH);
        InstallProgress InstallSnapshot(
            size_t logTail = 0); // this session's install, else the one read back from its log
        InstallProgress InstallSnapshot(GameSlot& slot, size_t logTail = 0); // the same, for any game's slot
        InstallProgress InstallSnapshotAfterCheck(GameSlot& slot, size_t logTail); // without the image check's row
        void SetInstallState(
            const std::string& sha, const char* state); // [install.<sha>] state=, for a launcher restart

        void UpdateUiScale(bool resize);
        GameSlot& SlotFor(const GameInfo& game);
        void SelectGame(const GameInfo& game); // the sidebar's switch: the window stays, its content is that game's
        void RememberEdition(const GameInfo& game);
        void PollSlots();
        bool AnyInstalling() const;
        bool KitDownloadBusy(const GameSlot& self) const; // another game's tools download, or a kit's Repair
        bool AnyVerifying() const;
        // The game tools can't change under a build (docs/install.md, "Housekeeping"); each says why and returns true when
        // its action must wait: KitInUseFirst before a step that removes or rewrites kits, KitChangingFirst before a build.
        bool KitInUseFirst();
        bool KitChangingFirst();
        // At start-up, the other games' discs are checked too, one after the other in the background (each as its first
        // visit would), so every game shows its real state and art at once.
        std::vector<std::string> m_discQueue;
        void CheckQueuedDiscs();
        void StartVerify(const std::string& path);
        void StartGameDisc(); // the remembered disc image, or the game's copy when it is complete (game_data_page.cpp)
        void FinishVerify();
        void
        UseDiscForOtherGame(); // the disc check found the other supported game's disc: switch to it and set the disc
        void Browse(); // for the edition shown: the system's dialog, a Wii U one after its file or folder is asked
        // The system's dialog; `folder`: a Wii U game's folder, not its .wua.
        void BrowseFor(bool folder);
        bool RefuseConsoleFile(const std::string& path); // true, and says why, for a console's game not playable yet
        bool AnyEditionTaken() const; // no edition of the shown game was given yet: a dropped file picks its own
        bool EditionOn(GamePlatform platform) const; // the shown game has an edition for that console
        // What the player has (an .iso, a .wua, a folder): a system dialog offers files or folders, never both.
        enum class SourceAsk
        {
            None,
            Game,
            Update
        };
        void DrawSourceAsk();
        SourceAsk m_sourceAsk = SourceAsk::None;
        // What the player gave (a dialog, a dropped file) for the shown game: a Wii U game's update joins the base game
        // already there, anything else is checked as the game itself.
        void GiveSource(const std::string& path);
        std::string UpdateFolder() const; // the shown Wii U game's update ([<game>] update=), empty without one
        bool UpdateInside() const; // the game's .wua holds its update too: nothing to add or remove
        void SetUpdateFolder(const std::string& path); // checked against the base game first; empty removes it
        void BrowseUpdate();
        void DrawGameUpdate(); // its row in the settings, under the game's folder
        // A disc given on Home or on another game's page, until its check ends: the game goes back to its own one when it fails.
        std::string m_homeDisc;
        // "Choose your discs" (Home, before any game is installed): the folder's images, read on a worker, each given to
        // its game.
        DiscScanJob m_discScan;
        void ApplyDiscScan(const std::vector<FoundDisc>& found);
        const GameInfo* m_homeLast = nullptr; // Home's cache: the game played last, and its play time
        progress::PlayTime m_homePlay;
        std::string m_homeRunning, m_homeProfile;
        int m_homeFrame = -2;
        bool DiscStillThere(); // false, and the disc's line says so, when the verified image is gone
        void Set(const char* section, const char* key, const std::string& value);
        // A message at the bottom right: an Error stays until it is closed; Info and Success go by themselves.
        void Toast(std::string text, ui::ToastKind kind = ui::ToastKind::Info);
        // The Toy Box window (toybox_window.cpp, docs/toybox_window.md). The option "Open with the game" (its own file).
        bool ToyboxWithGame(bool fresh = false) const; // `fresh`: read its file again (the window may have changed it)
        void SetToyboxWithGame(bool on);
        bool ToyboxWindow() const { return !m_toybox.empty(); } // this process is the Toy Box window
        // The window: the game runs but never wrote its link file (a game from before the link): it needs updating.
        bool ToyboxGameWithoutLink() const;
        void OpenToyboxWindow(); // the launcher: start it for the game running, or bring it to the front
        void RefreshGamepads(const char* why = nullptr);
        std::vector<padkey::Pad> GamepadList() const; // m_gamepads' pads, same order
        PadFamily PadFamilyNow() const; // whose button names the Keyboard tab shows (game_keys.h)
        ui::Glyphs PadGlyphs() const; // the same family as the pictures of its buttons (never the keyboard)
        std::string GamepadsLine() const; // how many gamepads are connected, and their names
        std::string CurrentDevice() const;
        std::string DeviceLabel() const;
        void SetDevice(const std::string& value);
        void Screenshot(const char* name);
        void TestScript();
        void TestScreensScript(uint64_t now);
        void TestHomeDiscChecks(); // a disc given on Home, and the captures a page or game change ends
        void TestInstallScript(uint64_t now);
        void TestUpdateScript(uint64_t now);
        void TestNavScript(uint64_t now);
        void TestSwitchScript(uint64_t now);
        void TestHideScript(uint64_t now);
        void TestCopyScript(uint64_t now);
        void TestSidebarScript(uint64_t now);
        void TestKitScript(uint64_t now);
        void TestIntegrityScript(uint64_t now);
        void TestUpdatesScript(uint64_t now);
        void TestSeatXScript(uint64_t now);
        void TestButtonsScript(uint64_t now);
        void TestRunningScript(uint64_t now);
        void TestPadWalkScript(uint64_t now); // pad_walk.cpp
        void
        PlayNow(); // PLAY on the shown game: starts it beside the window (m_startGames), else returns its disc and build
        void AutoPlay(); // --play: PLAY as soon as the shown game's disc is checked, if it can
        void PollRequests(); // what a second start asked (single_instance.h): the window to the front, a game to play
        void BringToFront();
        void PollGame(); // the game running: its end (a crash is told), or one found running
        void PollShaders(); // after a macOS update: the games whose shaders are compiled again (shader_prepare.h)
        ShaderPreparation m_shaders;
        std::string m_playAfterShaders; // PLAY was pressed on this game: it starts once its shaders are ready

        std::string m_configPath;
        LauncherConfig& m_config;
        LauncherConfig m_gameSettingsGiven; // a profile's game.ini as its game started (TakeBackGameSettings)
        profiles::List m_profiles;
        std::vector<std::pair<std::string, std::optional<std::string>>> m_profileEnv; // as the launcher found them
        std::map<std::string, ArtTexture> m_avatars; // the profiles' pictures, by file
        struct ProfileEditor
        {
            bool open = false;
            std::string id; // empty: a new profile
            char name[64] = {};
            int color = 2;
            std::string picture; // a picture chosen this time (a file), not yet the profile's
            bool removePicture = false;
        } m_profileEditor;
        bool m_running = true;
        bool m_quitPrompt = false; // a quit asked during an install: confirm it
        int m_busyFrames = 0; // frames still drawn after an input, while ImGui settles (hover, focus, menus)

        SDL_Window* m_window = nullptr;
        float m_uiScale = 1.0f; // launcher points per window unit (UpdateUiScale)
        bool m_uiScaleLogged = false;
        SDL_Renderer* m_renderer = nullptr;
        std::vector<uint8_t> m_fontData[3];
        ImFont* m_textFont = nullptr;
        ImFont* m_titleFont = nullptr;
        ImFont* m_monoFont = nullptr;
        ImFont* m_boldFont = nullptr; // Outfit SemiBold

        Page m_page = Page::Home; // the launcher opens on its menu; the player picks a game in the sidebar
        Page m_backPage = Page::Home; // where Settings and Collection go back to
        FocusTo m_focusTo = FocusTo::Sidebar;
        bool m_focusShow = false; // the focus request came from the keyboard or the pad: show the ring
        bool m_backTaken = false; // last frame, something else answered B / Escape (a menu, a dialog, a field)
        bool m_pagesTaken = false; // last frame, LB / RB were not the pages' (a menu, a dialog, a field)
        SettingsTab m_tab = SettingsTab::General;
        GameTab m_gameTab = GameTab::Picture;
        GameSection m_gameControls = GameSection::Keyboard, m_gameManage = GameSection::None;
        int m_gameSectionScroll = 0; // frames left to bring the linked section into view (its size needs one)
        // Window size: Custom chosen (it stays shown on a preset value), and the width and height being typed, filled from
        // the saved value each time it changes (`m_windowSizeShown`).
        std::string m_windowSizeShown;
        char m_windowSizeText[2][6] = {};
        bool m_autoPlay = false; // --play: start the game as soon as it is ready (a desktop shortcut)
        bool m_quitAfterPlay = false; // --play from RecompLauncher: it counts the game as running until we quit
        bool m_unseen = false; // ... and this window stays hidden: an exit code says what went wrong (playexit)
        bool m_startGames = false; // PLAY starts the game and the window stays (LauncherOptions)
        bool m_requests = false; // LauncherOptions::requests
        uint64_t m_requestAt = 0; // when the request file was last looked for
        uint64_t m_raiseUntil = 0; // a minimized window is raised once restored (macOS restores it with an animation)
        OnlineRoom m_online;
        CollectionModel m_roomFigures;
        std::function<void()> m_afterRoomLeave;
        GameSession m_session; // the game running: one at a time (game_run.h)
        uint64_t m_sessionStart = 0; // SDL_GetTicks when the game started: the time on the game page
        bool m_launchPending = false; // the page theme must finish fading before the process starts
        gamemusic::Player m_music; // the shown game's menu theme, softly (game_music.h)
        // Discord Rich Presence (discord_presence.h): the game it shows ("" in the launcher), since when (unix time), and
        // what it last read of the game's achievements and portal (SDL_GetTicks for the times).
        discordpresence::Client m_presence;
        std::string m_presenceGame;
        int64_t m_presenceSince = 0;
        uint64_t m_presenceAt = 0, m_presencePortalAt = 0; // when the achievements and the portal are read again
        std::string m_presenceAchievements; // "3/50 achievements"
        int m_presenceFigureType = -1; // the player's figure on the portal, -1: none
        std::string m_presenceFigureText; // "Eruptor · Level 7"
        std::string m_presenceLevel; // the level line: its name, "In a level" or "In the menus"; "" when unknown
        int m_presencePlayers = 0; // 2 while a second player plays
        std::string m_presencePlayTime; // "34 h 12" in all
        void UpdatePresence(uint64_t nowMs);
        // The running game's presence.txt, and player 1 as it plays it against the seats of portal.txt (Discord, the Play
        // page's On the portal card); read again every few seconds, reset when the game ends.
        std::string m_portalGame;
        uint64_t m_portalAt = 0;
        discordpresence::GameStatus m_gameStatus;
        discordpresence::PlayerOneWatch m_portalWatch;
        void WatchPortal(uint64_t nowMs);
        bool PresenceOn() const;
        std::string m_sessionIso; // the disc image it was started with (the crash report names it)
        ProbeJob m_probe;
        PortalDriverJob m_portalDriver;
        GameLog m_lastRun; // Support: the run Copy game log carries (LastGameLog)
        uint64_t m_lastRunLookAt = 0;
        launcher_portal::Watcher m_portal;
        // A real portal's toys while no game runs (portal_toys_client.h), for the Collection page; stopped before a game
        // or the portal test opens the portal.
        portaltoys::Client m_portalToys;
        uint64_t m_portalToysStartMs = 0, m_portalToysAfterMs = 0; // not started before After (a game just quit)
        uint64_t m_portalToysUsedMs = 0; // the launcher last touched, or a toy put on or lifted
        size_t m_portalToysCount = 0;
        int m_portalToysRestarts = 0; // by the watchdog, since the page was opened or a game ended
        bool m_portalToysAnswered = false, m_portalToysGaveUp = false;
        void UpdatePortalToys(uint64_t nowMs);
        bool m_reportOpen = false; // "Report a problem" shown (support_page.cpp)
        std::string m_reportText;
        std::string m_reportGame; // the game picked in the dialog
        std::string m_reportFile; // the saved report's name, without its folder
        bool m_reportDetails = false;

        // Updates (update_page.cpp).
        UpdateManager m_updates;
        bool m_updateManual = false; // the running check was asked for: say the answer, even "up to date"
        bool m_updateLater = false; // the player closed the banner for this session
        bool m_testPlayWithout = false; // tests: press "Play without updating" on the next frame
        bool m_openOnlineMenu = false; // open the game page's Online menu on the next frame
        std::vector<GameUpdate> m_gameUpdates; // the games line of the last answered check
        struct UpdateAllRun
        {
            std::vector<std::string> queue; // games still to start
            std::vector<std::string> current; // the games being updated (BuildsAtOnceNow at most)
            int total = 0, started = 0, failed = 0;
        } m_updateAll;
        bool m_whatsNewOpen = false;
        bool m_downgradeOpen = false;
        bool m_defenderNoticeOpen = false;
        std::function<void()> m_defenderThen; // what the player asked for, run on Continue
        std::future<gpucheck::Result> m_gpuCheck;
        std::optional<gpucheck::Result> m_gpuResult;
        bool m_gpuWarningOpen = false;
        std::function<void()> m_gpuThen; // run on Install anyway
        bool m_gpuAccepted = false; // the player said Install anyway
        gamesfolder::Mover m_gamesMove;
        bool m_gamesVolumesOpen = false;
        bool m_gamesMissingOpen = false;
        std::function<void()> m_gamesMissingThen; // Play or Install, asked again on Retry
        // A game that stopped unexpectedly (its exit code): the crash dialog, DrawGameStopped (game_stopped.cpp).
        struct GameStopped
        {
            std::string game, iso;
            int exitCode = 0;
        };
        std::optional<GameStopped> m_gameStopped;
        std::optional<std::string> m_discOffer; // the game whose disc image may be damaged (DrawDiscOffer)
        IntegrityCheck m_integrity;
        bool m_integrityPolled = true; // the last check's report has been taken
        std::vector<IntegrityFinding> m_findings; // what is wrong, the first one in the dialog
        std::vector<InstallKit> m_checkedKits; // the kits the check looked at (Repair needs their release)
        bool m_integrityOpen = false;
        KitDownloader m_kitRepair; // Repair of a kit: its release's kit unpacked over it
        bool m_kitRepairPolled = true;
        std::filesystem::path m_kitRepaired; // the kit just repaired: said so once the check finds it whole
        bool m_updateWasBusy = false;
        std::string m_updateDoneNote; // the last answer of a manual check, shown in About
        float m_bannerH = 0; // the height the banner takes at the top of the page, this frame
        SDL_Texture* m_github = nullptr;
        SDL_Texture* m_discord = nullptr;
        bool m_dragOver = false;

        std::vector<SDL_JoystickID> m_gamepads;
        std::vector<SDL_Gamepad*> m_openPads; // m_gamepads opened: their buttons and sticks drive the pages
        ui::StickDpad m_stickDpad;
        SDL_FingerID m_touchFinger = 0; // the finger dragging on a touch screen (HandleEvent: it scrolls)
        float m_touchDrag = 0; // how far it went up or down before it scrolled, in points
        bool m_touchScrolling = false;
        SDL_GamepadType m_lastPadType = SDL_GAMEPAD_TYPE_UNKNOWN; // the last pad connected
        const GameKey* m_capturing = nullptr; // the key row waiting for a key press
        std::string m_captureGame; // whose: a game's own line, empty for the global layout ([input])
        const GameKey* m_mouseCapturing = nullptr; // the mouse row waiting for a click or a wheel tick
        std::string m_mouseCaptureGame; // the same for the mouse row
        bool m_mouseArmed = false; // the click that started the wait has been released
        const ToyboxKey* m_toyboxCapturing = nullptr; // the Toy Box key row waiting for a key press
        const ToyboxPad* m_toyboxPadCapturing = nullptr;
        int m_toyboxPadFirst = -1;
        std::array<bool, 2> m_toyboxPadTriggers = {};
        uint64_t m_toyboxPadUntil = 0; // SDL_GetTicks() when the controller capture gives up
        bool m_toyboxPadBlockInput = false; // captured buttons stay out of navigation until released

        // The games opened this session (one slot each), and the one shown. Every slot's jobs are polled; the shown
        // one's state is what the pages draw (m_s).
        std::vector<std::unique_ptr<GameSlot>> m_slots;
        GameSlot* m_s = nullptr;
        GameSlot* m_shown = nullptr; // m_s, while PollSlots goes through every game

        // The Toy Box window (toybox_window.cpp). In the launcher: the window's process, and the game it was opened with;
        // in the window (--toybox <game>, m_toybox): its link to the game.
        std::string m_toybox;
        SDL_Process* m_toyboxProcess = nullptr;
        std::string m_toyboxOpenedFor;
        std::unique_ptr<toyboxlinkclient::Client> m_link;
        toyboxlinkclient::Client::State m_linkState = toyboxlinkclient::Client::State::Waiting;
        uint64_t m_linkSince = 0, m_linkGeneration = 0, m_nextRaiseLook = 0;
        bool m_linkSeen = false; // the game answered once: losing it then means it ended
        // The page the link shows live: the window's, or the launcher's for the running game while no window is open (the
        // game takes one at a time).
        CollectionPage* m_linkPage = nullptr;
        mutable int m_toyboxWithGame = -1; // the option as last read or set; -1: not read yet
        void PollToyboxWindow(); // the launcher: open it with the game, see its process end
        void PollLauncherLink(); // the launcher: its page live while the game runs and no window is open
        void DropLauncherLink();
        toyboxlinkclient::Client::State PumpLink(); // both: the link's state and the game's answers, to m_linkPage
        void PlaceToyboxWindow(); // the window: its saved place and size, its title
        void SaveToyboxPlace();
        void StartToyboxLink();
        void PollToyboxLink(); // the window: the link's state, the game's answers, a raise request, the end
        void DrawToyboxPage(); // the window: the Collection page over the whole window
        // ARKEYAN_LAUNCHER_TEST_TOYBOX="<s>:put <seat> <file>|<s>:off <seat>|<s>:choose <seat>|<s>:shot <name>|<s>:quit", times in
        // seconds after the game answered; shots in ARKEYAN_LAUNCHER_TOYBOX_SHOTS (toybox_window.cpp).
        struct ToyboxStep
        {
            double at = 0;
            std::string action;
        };
        std::vector<ToyboxStep> m_toyboxScript;
        size_t m_toyboxNext = 0;
        uint64_t m_toyboxConnectedAt = 0;
        std::string m_toyboxShot; // taken at the end of the next frame
        void RunToyboxScript();
        void ToyboxShot(); // in Frame, once drawn

        enum class UninstallStage
        {
            Closed,
            List,
            Result
        };
        struct UninstallState
        {
            UninstallStage stage = UninstallStage::Closed;
            uninstall::Environment env;
            uninstall::Plan plan;
            bool tick = false; // "Also delete my saves and my figures"
            uninstall::Result result;
            std::vector<uninstall::Left> notices; // what stays, as the plan knew it, for the result message
            bool launcherScheduled = false;
            uint32_t holdId = 0; // the hold button's ImGui ID, for the screenshot test
        } m_un;
        bool m_portableAsk = false; // the portable copy's message is open
        bool m_uninstalled = false; // done: the window only shows the result and quits
        bool m_testUninstall = false; // ARKEYAN_LAUNCHER_TEST_UNINSTALL: the uninstall screens
        bool m_testKeys = false; // ARKEYAN_LAUNCHER_TEST_KEYS: each game's Keyboard tab, one shot each
        std::string
            m_testGameTabs; // ARKEYAN_LAUNCHER_TEST_GAMETABS=<game>: each tab of that game's settings, one shot each
        int m_testScreens =
            0; // ARKEYAN_LAUNCHER_TEST_SCREENS: Home, the game page and its Keyboard tab; 1 with the mouse, 2 with a pad, 3 issue checks
        bool m_testPadInput =
            false; // ARKEYAN_LAUNCHER_TEST_INPUT=pad (or SCREENS=pad): any script's shots as with a pad (its legends, the ring)
        int m_testFocusView = -1; // the page and tab the last pad focus was given on
        bool m_testPad = false; // ARKEYAN_LAUNCHER_TEST_PAD: each game's Controller tab, and Swap Force's Game tab
        bool m_testRunning = false; // ARKEYAN_LAUNCHER_TEST_RUNNING: one game at a time (TestRunningScript)
        bool m_testHero = false; // ARKEYAN_LAUNCHER_TEST_HERO: four display fixtures, no game or install started
        std::string m_sidebarGame; // the game whose row the sidebar last scrolled to
        float m_sidebarTasksH = 0; // DrawTasks' block, on the frame before
        std::vector<TaskResult> m_taskResults;
        uint64_t m_taskbarAt = 0; // UpdateTaskbar's next look, and what the taskbar shows
        SDL_ProgressState m_taskbarState = SDL_PROGRESS_STATE_NONE;
        int m_taskbarPercent = -1;
        bool m_testPadWalk =
            false; // ARKEYAN_LAUNCHER_TEST_PADWALK: every page and dialog walked with the pad (pad_walk.cpp)
        struct PadWalk
        {
            int view = -1, phase = 0, wait = 0, moves = 0, direction = 0, indexAt = -1, pagesStep = 0, stepDir = 0;
            uint32_t from = 0, root = 0;
            ImGuiKey release = ImGuiKey_None;
            Page pageAt = Page::Home;
            std::vector<uint32_t> expected, seen, items;
            std::map<std::pair<uint32_t, int>, uint32_t> edges;
            std::vector<ui::Context::TestStop> frameStops; // the last frame's stops, their top windows and rectangles
            std::vector<ui::Context::TestStop> stopsAt; // the stops when the last move was made
            int disorder = 0; // moves out of reading order in this view
            int discBefore = -1; // view 13 without a disc image: the disc state it set aside
            int hover =
                0; // the collection's pointer-on-a-card check: 0 not started, 4 pointer beside the card, 1 on it, 2 pad pressed, 3 done
            std::vector<uint32_t> frameLegends; // the last frame's legends, by top window
            std::vector<std::string> disorderNotes;
        } m_walk;
        int m_testHeroState = -1; // ready, needs-disc, installing, running
        bool m_testHeroNoArt = false;
        std::vector<uint8_t> m_testHeroArtPixels;
        InstallProgress m_testHeroProgress;
        std::vector<uint32_t> m_testHeroControls, m_heroNavExpected, m_heroNavSeen;
        std::map<std::pair<uint32_t, int>, uint32_t> m_heroNavEdges;
        int m_heroNavCase = 0, m_heroNavPhase = -1, m_heroNavWarmup = 0, m_heroNavMoves = 0, m_heroNavDirection = 0;
        uint32_t m_heroNavFrom = 0;
        bool m_testAchievements =
            false; // ARKEYAN_LAUNCHER_TEST_ACHIEVEMENTS: the shown game's page with its play time, then its achievements
        bool m_testChests = false; // ARKEYAN_LAUNCHER_TEST_CHESTS: the Chests page's screenshots (chests_page.cpp)
        bool m_testTasks = false; // ARKEYAN_LAUNCHER_TEST_TASKS (TestTasksScript)
        bool m_testLanguages = false; // ARKEYAN_LAUNCHER_TEST_LANGUAGES=<disc> (TestLanguagesScript)
        bool m_testHdTex =
            false; // ARKEYAN_LAUNCHER_TEST_HDTEX=<game>: the HD textures switch on a built game (TestHdTexturesScript)
        bool m_testLogo =
            false; // ARKEYAN_LAUNCHER_TEST_LOGO: each game's page with its logo (from the art already read), one shot each
        bool m_testScrollEnd = false; // the uninstall screenshots: scroll the settings column to its end
        uint64_t m_testHoldAt = 0; // when the test pressed the hold button (it holds it down for the screenshots)

        // The game page's logo drop: when it began, and what was shown last frame (a new arrival starts it again).
        uint64_t m_logoDropAt = 0;
        const GameSlot* m_logoDropSlot = nullptr;
        bool m_logoDropHad = false; // the logo was there (it may arrive after the page, once the disc is read)
        Page m_lastPage = Page::Home;
        uint64_t m_pageShownAt = 0; // when the shown page arrived (its content fades in); 0: at rest
        static constexpr float PageRise = 6; // how far below its place a new page's content starts
        GameProgress m_progress; // the shown game's achievements and play time (RefreshProgress)
        const GameSlot* m_progressSlot = nullptr;
        std::string m_progressLanguage;
        uint64_t m_progressAt = 0;
        GameChests m_chests; // the shown game's chest pile and waiting chests (RefreshChests)
        std::vector<int> m_chestCounts; // the Chests page's counters, one per kind
        const GameSlot* m_chestsSlot = nullptr;
        uint64_t m_chestsAt = 0;
        std::map<std::string, ArtTexture> m_achievementIcons; // by file
        std::shared_ptr<FigureIconCache> m_figureIcons = std::make_shared<FigureIconCache>();
        std::map<std::string, ArtTexture> m_cachedArt; // CachedArt's, by "<game> <role> <width>"
        // The figures' pictures and CachedArt's, read off the UI thread; UploadPictures makes the finished ones textures.
        PictureLoader m_pictures;
        uint64_t m_pictureGeneration = 0; // collection::PictureGeneration of the figures' pictures read
        bool m_prefetched = false; // the games' backdrops and logos asked for once, after the first frame
        std::map<std::string, std::string> m_scene; // SceneOf's pick of this run, by game

        ui::Toasts m_toasts; // newest last; drawn at the bottom right, upwards
        std::vector<ImVec4> m_stars; // x, y (0..1), radius, phase

        // Screenshot test (ARKEYAN_LAUNCHER_SHOTS, ARKEYAN_LAUNCHER_TEST_DROP): drives the screens without a player.
        std::string m_shots, m_testDrop;
        bool m_testUpdate =
            false; // ARKEYAN_LAUNCHER_TEST_UPDATE: the update screens (ARKEYAN_LAUNCHER_UPDATE_URL names a fake release)
        bool m_testReal =
            false; // ARKEYAN_LAUNCHER_TEST_INSTALL=real: the real kit, a screenshot every ARKEYAN_LAUNCHER_TEST_EVERY seconds
        bool m_testInstall = false; // ARKEYAN_LAUNCHER_TEST_INSTALL: the install screens instead
        bool m_testCollection = false; // ARKEYAN_LAUNCHER_TEST_COLLECTION: the collection's screens instead
        bool m_testSeatX = false; // ARKEYAN_LAUNCHER_TEST_SEATX: the X on every seat, by mouse, keyboard and pad
        std::vector<std::string> m_testSeats; // the seats the SEATX script restores before each try
        std::string m_testBuilt; // the sidebar test's built game, put back between the states it sets by hand
        std::map<std::string, std::string>
            m_drawn; // while testing: what the sidebar, Home and the main button drew ("sidebar:ssa", "home:ssa", "button")
        bool m_testExperimental =
            false; // ARKEYAN_LAUNCHER_TEST_EXPERIMENTAL=<id> (or the older _TRAPTEAM): a later game's page and Home card
        std::string m_testExperimentalGame;
        bool m_testProfiles =
            false; // ARKEYAN_LAUNCHER_TEST_PROFILES: the profile button, its menu, the editor, a switch, the profiles dialog
        bool m_testOpenProfileMenu = false;
        void TestProfilesScript(uint64_t now);
        bool m_testSidebar =
            false; // ARKEYAN_LAUNCHER_TEST_SIDEBAR: the sidebar's line through an install and an update (fake kit)
        bool m_testCopy =
            false; // ARKEYAN_LAUNCHER_TEST_COPY: copying the game data, playing from it, the wrong-disc button
        std::string
            m_testKit; // ARKEYAN_LAUNCHER_TEST_KIT: "old", "giants", "updates" or "offline": the kit that follows the launcher, the game updates (fake release)
        bool m_testSwitch =
            false; // ARKEYAN_LAUNCHER_TEST_SWITCH: both games' slots, a switch back and forth, PLAY on each
        int m_testFailures = 0;
        uint64_t m_testBegan = 0;
        std::string m_testSha, m_testPath, m_testRuntime[2];
        bool m_testNav = false; // ARKEYAN_LAUNCHER_TEST_NAV: keyboard and pad navigation, keys sent to ImGui
        int m_testSettled = -1; // the HIDE script's step whose frames were drawn
        std::string
            m_testHide; // ARKEYAN_LAUNCHER_TEST_HIDE: the Games shown switches by tap and pad ("restart": the second start)
        bool m_testPhone = false; // ARKEYAN_LAUNCHER_TEST_PHONE: the compact layout at a phone's sizes
        void TestPhoneScript(uint64_t now);
        bool m_testControllers = false; // open the controller menu (its screenshot)
        bool m_testEditions = false; // open the edition menu
        std::optional<launcher_portal::Status>
            m_testPortal; // the portal screenshots' chip (ARKEYAN_LAUNCHER_TEST_SCREENS=portal)
        bool m_testButtons = false; // ARKEYAN_LAUNCHER_TEST_BUTTONS: the action button's states, both games
        bool m_testButtonsOff = false; // its "disabled" shot: the main button drawn disabled
        bool m_testGallery = false; // ARKEYAN_LAUNCHER_TEST_GALLERY: the component gallery (gallery.cpp)
        int m_galleryPage = 0; // the gallery's page shown
        std::string m_testShot; // the next shot's name, for scripts that name their own
        float m_testUiScale = 0; // > 0: the UI scale, whatever the display (the button test)
        ImVec2 m_testMainAt,
            m_testGearAt; // the action button's two halves' centres, last drawn (where the script points)
        int m_testStep = 0;
        uint64_t m_testAt = 0;
    };

    inline bool App::SettingSelect(
        const char* id, const char* section, const char* key, std::span<const Choice> choices, int fallback)
    {
        const int index = ChoiceIndex(choices, SettingGet(m_config, section, key), fallback);
        bool changed = false;
        if (ui::BeginSelect(id, Tr(choices[size_t(index)].label)))
        {
            for (size_t i = 0; i < choices.size(); i++)
                if (ui::SelectOption(Tr(choices[i].label), int(i) == index))
                {
                    Set(section, key, choices[i].value);
                    changed = true;
                }
            ui::EndSelect();
        }
        return changed;
    }

}
