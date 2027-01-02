// A game's own settings (the Settings button on its Play page), in four tabs: Picture, Controls (Keyboard or Controller),
// Sound and language, and Manage (difficulty, disc, saves, shortcut, portable copy, folders, repair or uninstall). Arkeyan
// Launcher's own settings and what all games share (the controller, the global keys) are in the gear's Settings
// (launcher_ui.cpp, controls_page.cpp). The video keys are the game's own copy in [<game>.video] (game_settings.h); the
// keyboard and controller pages are in controls_page.cpp (game_keys.h).
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/window_size.h"
#include "launcher/android_app.h"
#include "launcher/env.h"
#include "launcher/shortcut.h"
#include "shared/cheats.h"
#include "shared/collection/datadir.h"
#include <ctime>
#include <fmt/format.h>
#include <fstream>
#include <algorithm>
#include <iterator>
#include <mutex>
#include <utility>
#include <imgui_internal.h>

namespace launcher_ui
{
    namespace
    {
        // "HUD position"'s picture: a 16:9 frame and the four players' panels, from their own place (0) to the corners
        // (100). The panels' sizes and margins are the game's, as shares of its 16:9 frame.
        void DrawHudEdgePreview(int edge)
        {
            constexpr float Width = 112, Height = 63, PanelW = 0.23f, PanelH = 0.21f, MarginX = 0.11f, MarginY = 0.09f;
            ui::SettingControl(Width);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(Width, Height));
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRect(
                at, ImVec2(at.x + Width, at.y + Height), ui::Col(ui::color::InkSoft), 2.0f, ImDrawFlags_None, 1.0f);
            const float keep = 1 - float(edge) / 100, mx = MarginX * Width * keep, my = MarginY * Height * keep;
            const float pw = PanelW * Width, ph = PanelH * Height;
            for (int panel = 0; panel < 4; panel++)
            {
                const float x = panel % 2 == 0 ? at.x + mx : at.x + Width - mx - pw;
                const float y = panel < 2 ? at.y + Height - my - ph : at.y + my;
                draw->AddRectFilled(ImVec2(x, y), ImVec2(x + pw, y + ph), ui::Col(ui::color::AccentFill), 1.5f);
            }
        }

        namespace strings
        {
            constexpr const char* GameText = N_("Game text");
            constexpr const char* GameTextHint = N_("Menus, subtitles and on-screen text.");
            constexpr const char* GameVoices = N_("Game voices");
            constexpr const char* GameVoicesHint = N_("Spoken lines and cutscenes.");
            constexpr const char* GameLanguage = N_("Game language");
            constexpr const char* GameLanguageHint = N_("Menus, subtitles, spoken lines and cutscenes.");
            constexpr const char* RestoreSaves = N_("Restore");
            constexpr const char* RestoreSavesHint = N_("Hold to restore; your current saves are kept first.");
            constexpr const char* ImportSavesHint = N_("Hold to import; your current saves are kept first.");
            constexpr const char* Reinstall = N_("Reinstall");
            constexpr const char* ReinstallHint = N_("Hold to rebuild the game.");
            constexpr const char* ClearCachesHint = N_("Hold to clear the caches.");
            constexpr const char* DeleteData = N_("Delete saves and data");
            constexpr const char* DeleteDataHint = N_("Hold to delete saves, backups and caches.");
            constexpr const char* Uninstall = N_("Remove game");
            constexpr const char* UninstallHint = N_("Hold to delete the built game. Saves are kept.");
            constexpr const char* OpenFigures = N_("Figures");
        }

        std::string DiscFileName(const std::string& path)
        {
            return LauncherMiddleEllipsis(datadir::Text(datadir::FromText(path).filename()), 60);
        }

        // "12.3 GB" for what a button would free, nothing for less than a megabyte of noise.
        std::string Freed(uint64_t bytes)
        {
            return bytes == 0 ? std::string(Tr("nothing yet")) : ui::FormatSize(bytes);
        }

        // A save backup's folder name ("YYYYMMDD-HHMMSS", local time) as the time it was made.
        std::time_t StampTime(const std::string& stamp)
        {
            std::tm when{};
            int year = 0, month = 0, day = 0, hour = 0, minute = 0;
            if (std::sscanf(stamp.c_str(), "%4d%2d%2d-%2d%2d", &year, &month, &day, &hour, &minute) != 5)
                return 0;
            when.tm_year = year - 1900, when.tm_mon = month - 1, when.tm_mday = day, when.tm_hour = hour,
            when.tm_min = minute;
            when.tm_isdst = -1;
            return std::mktime(&when);
        }

        // "Today 09:30", "Yesterday 09:30", else the date and the time (backups come several a day).
        std::string BackupWhen(const std::string& stamp)
        {
            const std::time_t when = StampTime(stamp);
            const std::string text = ui::FormatWhen(when, std::time(nullptr));
            return text.find(':') != std::string::npos ? text : fmt::format("{}, {}", text, ui::FormatTime(when));
        }
    }

    // ---- The page ----------------------------------------------------------------------------------------------------

    void App::DrawGameSettings()
    {
        // A centred column, like the launcher's settings.
        BeginSettingsPage("##gamesettingscolumn", Tr("Game settings"), GameTitle(m_s->game).c_str(), true);

        static const char* const Tabs[] = { N_("Picture"), N_("Controls"), N_("Sound and language"), N_("Manage"),
            N_("Extras"), N_("Online") };
        const int tabs = GameTabCount(m_s->game);
        const bool single = tabs == 0;
        if (single)
            m_gameTab = GameTab::Manage;
        else
        {
            int tab = std::min(int(m_gameTab), tabs - 1);
            DrawTabBar(Tabs, tabs, &tab);
            m_gameTab = GameTab(tab);
        }
        BeginCard("##gamesettings", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
        switch (m_gameTab)
        {
        case GameTab::Picture: DrawGameVideo(); break;
        case GameTab::Controls: DrawGameControls(); break;
        case GameTab::Sound:
            ui::SectionHeader(Tr("Sound"), nullptr, false);
            DrawGameSound();
            ui::SectionHeader(Tr("Language"));
            DrawGameLanguage();
            DrawAddedLanguages();
            break;
        case GameTab::Manage:
            if (single)
            {
                const bool phone = m_s->game.platform == GamePlatform::Android;
                if (phone)
                {
                    ui::SectionHeader(Tr("Display"), nullptr, false);
                    if (ui::BeginSettings("##display"))
                    {
                        const std::string video = GameVideoSection(m_s->game.id);
                        bool full = ParseBool(SettingGet(m_config, video.c_str(), "fullscreen", "0"));
                        ui::SettingRow(Tr("Fullscreen"), Tr("F11 in the game too."));
                        if (ui::Toggle("##fullscreen", &full))
                            Set(video.c_str(), "fullscreen", full ? "1" : "0");
                        if (FrameRateOffered(m_s->game.id))
                            DrawFrameRate(video.c_str());
                        ui::EndSettings();
                    }
                }
                ui::SectionHeader(Tr("Sound"), nullptr, phone);
                DrawGameSound();
                ui::SectionHeader(Tr("Language"));
                DrawGameLanguage();
                ui::SectionHeader(Tr("Manage"));
            }
            DrawGameManage();
            break;
        case GameTab::Extras: DrawGameExtras(); break;
        case GameTab::Online: DrawGameOnline(); break;
        }
        EndCard();
        if (m_testHdTex)
            ImGui::SetScrollHereY(1.0f); // the texture pack screenshots show the bottom of the Picture tab
        EndSettingsPage();
    }

    // Where a link lands: the tab, with its section selected or unfolded.
    void App::ShowGameTab(GameTab tab, GameSection section)
    {
        m_gameTab = tab;
        if (tab == GameTab::Controls && section != GameSection::None)
            m_gameControls = section;
        if (tab == GameTab::Manage)
        {
            m_gameManage = section;
            m_gameSectionScroll = section == GameSection::None ? 0 : 2;
        }
        m_testFocusView = -1; // two links can share a tab
    }

    void App::DrawGameControls()
    {
        const char* const pages[] = { Tr("Keyboard"), Tr("Controller") };
        int page = m_gameControls == GameSection::Controller ? 1 : 0;
        if (ui::Segmented("##controlspage", pages, &page))
        {
            m_gameControls = page == 1 ? GameSection::Controller : GameSection::Keyboard;
            m_capturing = nullptr; // a key waited for on the page that is left
        }
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        if (page == 1)
            DrawGameController();
        else
            DrawGameKeyboard();
    }

    // ---- Picture, sound and language --------------------------------------------------------------------------------------

    namespace
    {
        constexpr std::pair<int, int> WindowSizePresets[] = { { 1280, 720 }, { 1600, 900 }, { 1920, 1080 },
            { 2560, 1440 } };

        // App's own flag is shared by every game; this one knows which game Custom was picked for.
        WindowSizeCustom g_windowSizeCustom;
    }

    bool IsPresetWindowSize(std::string_view value)
    {
        for (const auto& [w, h] : WindowSizePresets)
            if (value == fmt::format("{}x{}", w, h))
                return true;
        return false;
    }

    bool ShowsCustomWindowSize(WindowSizeCustom& state, std::string_view game, std::string_view value)
    {
        if (state.game != game)
            state = WindowSizeCustom{ std::string(game), false };
        int width = 0, height = 0;
        return WindowSizeOf(value, width, height) && (state.chosen || !IsPresetWindowSize(value));
    }

    // window_size (game_settings.h): Last used (no key), four sizes, or Custom's own width and height.
    void App::DrawWindowSize(const char* video)
    {
        const auto& Presets = WindowSizePresets;
        if (g_windowSizeCustom.game != m_s->game.id)
            m_windowSizeShown.clear(); // the fields are filled again from this game's value, not the last game's typing
        const std::string value = SettingGet(m_config, video, "window_size");
        int width = 0, height = 0;
        const bool sized = WindowSizeOf(value, width, height);
        int preset = -1;
        for (size_t i = 0; i < std::size(Presets); i++)
            if (value == fmt::format("{}x{}", Presets[i].first, Presets[i].second))
                preset = int(i);
        const bool custom = ShowsCustomWindowSize(g_windowSizeCustom, m_s->game.id, value);
        auto sizeText = [](int w, int h) { return Tf("{} x {}", w, h); };
        auto setSize = [&](int w, int h) { Set(video, "window_size", fmt::format("{}x{}", w, h)); };

        ui::SettingRow(Tr("Window size"), Tr("Last used: as it was when the game closed."));
        const std::string label = custom        ? std::string(Tr("Custom"))
                                  : preset >= 0 ? sizeText(Presets[preset].first, Presets[preset].second)
                                                : std::string(Tr("Last used"));
        if (ui::BeginSelect("##windowsize", label.c_str()))
        {
            if (ui::SelectOption(Tr("Last used"), !sized))
            {
                g_windowSizeCustom.chosen = false;
                m_config[video].erase("window_size");
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
            for (size_t i = 0; i < std::size(Presets); i++)
                if (ui::SelectOption(
                        fmt::format("{}##size{}", sizeText(Presets[i].first, Presets[i].second), i).c_str(),
                        !custom && preset == int(i)))
                {
                    g_windowSizeCustom.chosen = false;
                    setSize(Presets[i].first, Presets[i].second);
                }
            if (ui::SelectOption(Tr("Custom"), custom))
            {
                g_windowSizeCustom.chosen = true;
                if (!sized)
                    setSize(Presets[0].first, Presets[0].second);
            }
            ui::EndSelect();
        }
        if (!custom)
            return;

        // Typed digits are saved once the number reaches the minimum; until then the field keeps what is typed.
        const std::string now = SettingGet(m_config, video, "window_size");
        if (now != m_windowSizeShown && WindowSizeOf(now, width, height))
        {
            m_windowSizeShown = now;
            snprintf(m_windowSizeText[0], sizeof m_windowSizeText[0], "%d", width);
            snprintf(m_windowSizeText[1], sizeof m_windowSizeText[1], "%d", height);
        }
        ui::TextFieldOptions digits;
        digits.flags = ImGuiInputTextFlags_CallbackCharFilter;
        digits.callback = [](ImGuiInputTextCallbackData* data) {
            return data->EventChar >= '0' && data->EventChar <= '9' ? 0 : 1;
        };
        const std::string widthHint = Tf("{} or more", MinWindowWidth), heightHint = Tf("{} or more", MinWindowHeight);
        ui::SettingRow(Tr("Width"), widthHint.c_str());
        if (ui::TextField("##windowwidth", m_windowSizeText[0], sizeof m_windowSizeText[0], digits))
            if (int typed = std::atoi(m_windowSizeText[0]); typed >= MinWindowWidth)
                setSize(typed, height);
        ui::SettingRow(Tr("Height"), heightHint.c_str());
        if (ui::TextField("##windowheight", m_windowSizeText[1], sizeof m_windowSizeText[1], digits))
            if (int typed = std::atoi(m_windowSizeText[1]); typed >= MinWindowHeight)
                setSize(width, typed);
    }

    bool App::DrawFrameRate(const char* video)
    {
        ui::SettingRow(Tr("Frame rate limit"), MadeForSixty(m_s->game.id)
                                                   ? Tr("Made for 60 FPS; 30 is for a slower device.")
                                                   : Tr("Made for 30 FPS; 60 is experimental."));
        const std::span<const Choice> fpsChoices = FrameRateChoices(m_s->game.id);
        int fpsDefault = 0;
        for (size_t i = 0; i < fpsChoices.size(); i++)
            if (std::string_view(fpsChoices[i].value) == DefaultFrameRate(m_s->game.id))
                fpsDefault = int(i);
        // The rates side by side ("30 FPS", "60 FPS"); a rate's aliases (older values) still show as it.
        int fps = ChoiceIndex(fpsChoices, SettingGet(m_config, video, "fps_limit"), fpsDefault);
        std::vector<std::string> rates;
        std::vector<const char*> rateLabels;
        for (const Choice& choice : fpsChoices)
            rates.push_back(Tf("{} FPS", choice.value));
        for (const std::string& rate : rates)
            rateLabels.push_back(rate.c_str());
        if (ui::Segmented("##fps", rateLabels, &fps))
            Set(video, "fps_limit", fpsChoices[size_t(fps)].value);
        return std::string_view(fpsChoices[size_t(fps)].value) == "60";
    }

    // The console's second screen: the game changes the first row too (Change screens, its F3 menu).
    void App::DrawSecondScreen(const char* video, bool gamePad)
    {
        ui::SectionHeader(gamePad ? Tr("GamePad screen") : Tr("Bottom screen"));
        if (!ui::BeginSettings("##secondscreen"))
            return;
        ui::SettingRow(Tr("Show it"), gamePad ? Tr("In a corner, it hides when it shows the same as the TV.")
                                              : Tr("In the game, Change screens switches it."));
        const std::span<const Choice> choices =
            gamePad ? std::span<const Choice>(GamePadScreenChoices) : std::span<const Choice>(CtrScreensChoices);
        SettingSelect("##screens", video, "screens", choices, 0);
        const std::string shown =
            choices[size_t(ChoiceIndex(choices, SettingGet(m_config, video, "screens"), 0))].value;
        if (shown == "inset" || shown == "swapped")
        {
            ui::SettingRow(Tr("Position"), Tr("The corner of the small screen."));
            SettingSelect("##insetcorner", video, "inset_corner", CtrCornerChoices, 0);
            ui::SettingRow(Tr("Size"), Tr("The small screen's height, in % of the window's."));
            int size = std::clamp(SettingInt(m_config, video, "inset_size", CtrInsetDefault), CtrInsetMin, CtrInsetMax);
            if (ui::Slider("##insetsize", &size, CtrInsetMin, CtrInsetMax, { .step = 5 }))
                Set(video, "inset_size", std::to_string(size));
        }
        ui::EndSettings();
    }

    void App::DrawGameVideo()
    {
        const bool ctr = m_s->game.platform == GamePlatform::N3DS;
        const std::string videoSection = GameVideoSection(m_s->game.id);
        const char* video = videoSection.c_str();
        auto toggle = [&](const char* id, const char* key, const char* fallback) {
            bool value = ParseBool(SettingGet(m_config, video, key, fallback));
            if (ui::Toggle(id, &value))
                Set(video, key, value ? "1" : "0");
        };

        // The window and the pace.
        ui::SectionHeader(Tr("Display"), nullptr, false);
        if (ui::BeginSettings("##display"))
        {
            ui::SettingRow(Tr("Fullscreen"), nullptr);
            toggle("##fullscreen", "fullscreen", "0");
            if (!ParseBool(SettingGet(m_config, video, "fullscreen", "0")))
                DrawWindowSize(video);

            ui::SettingRow(
                Tr("Widescreen"), ctr ? Tr("Auto shows more when the window is wide.")
                                      : Tr("Auto shows more when wide; Fill covers a taller screen; 16:9 adds bars."));
            SettingSelect("##aspect", video, "aspect",
                ctr ? std::span<const Choice>(CtrAspectChoices) : std::span<const Choice>(AspectChoices), 0);

            if (FrameRateOffered(m_s->game.id) && DrawFrameRate(video) && m_s->game.platform != GamePlatform::WiiU)
            {
                ui::SettingRow(
                    Tr("Drop to 30 FPS when needed"), Tr("Off: your rate stays, even if the picture stutters."));
                // Unset, the game chooses from its GPU at its next start and writes it (on for integrated and Apple
                // GPUs, off for discrete ones); until then the page shows the likelier choice.
#if defined(__APPLE__)
                constexpr const char* GpuDefault = "1";
#else
                constexpr const char* GpuDefault = "0";
#endif
                const std::string fallbackDefault = SettingGet(m_config, "video", "fps_auto_fallback", GpuDefault);
                toggle("##fpsautofallback", "fps_auto_fallback", fallbackDefault.c_str());
                // Offscreen page check: feed the switch through ImGui, then capture the rendered page.
                if (!m_shots.empty() && LauncherEnv("ARKEYAN_LAUNCHER_TEST_FPS_FALLBACK") != nullptr)
                {
                    static int stage = 0;
                    static uint64_t captureAt = 0;
                    m_testAt = SDL_GetTicks() + 60000;
                    if (stage == 0)
                    {
                        ImGui::ActivateItemByID(ImGui::GetItemID());
                        captureAt = SDL_GetTicks() + 300;
                        stage++;
                    }
                    else if (SDL_GetTicks() >= captureAt)
                    {
                        Screenshot(("fps-fallback-" + std::string(m_s->game.id)).c_str());
                        m_running = false;
                    }
                }
            }

            ui::SettingRow(Tr("VSync"), Tr("No tearing, a little more latency."));
            toggle("##vsync", "vsync", "1");

            ui::SettingRow(Tr("FPS counter"),
                Tf("The frame rate in a corner of the game ({} in game).", ui::Ctx().gameMenu).c_str());
            toggle("##showfps", "show_fps", "0");

            if (GpuBackendShown)
            {
                // gpu_backend_note: the game switched itself to Vulkan when Direct3D 12 showed nothing (docs/settings.md).
                const bool switched = SettingGet(m_config, video, "gpu_backend") == "vulkan" &&
                                      !SettingGet(m_config, video, "gpu_backend_note").empty();
                ui::SettingRow(Tr("Graphics API"),
                    switched ? Tr("Vulkan, since Direct3D 12 showed nothing on this PC.")
                             : Tr("Direct3D 12 by default; the game uses the other if it cannot start."));
                if (SettingSelect("##gpubackend", video, "gpu_backend", GpuBackendChoices, 0) &&
                    SettingGet(m_config, video, "gpu_backend") != "vulkan")
                {
                    m_config[video].erase("gpu_backend_note");
                    if (!SaveConfig())
                        Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                }
            }
            // Offscreen page check (ARKEYAN_LAUNCHER_TEST_GPU_BACKEND=<value>): the row's write where it is shown, then the page.
            if (!m_shots.empty())
                if (const char* chosen = LauncherEnv("ARKEYAN_LAUNCHER_TEST_GPU_BACKEND"))
                {
                    static uint64_t captureAt = 0;
                    if (captureAt == 0)
                    {
                        if (GpuBackendShown)
                            Set(video, "gpu_backend", chosen);
                        captureAt = SDL_GetTicks() + 300;
                        m_testAt = SDL_GetTicks() + 60000;
                    }
                    else if (SDL_GetTicks() >= captureAt)
                    {
                        Screenshot(("gpu-backend-" + std::string(m_s->game.id)).c_str());
                        m_running = false;
                    }
                }
            ui::EndSettings();
        }

        if (ctr || m_s->game.platform == GamePlatform::WiiU)
            DrawSecondScreen(video, !ctr);

        // What the 3D scene is drawn at, and how it is smoothed.
        ui::SectionHeader(Tr("Image quality"));
        if (ui::BeginSettings("##imagequality"))
        {
            std::string scaleHint = Tr("Higher scales need a dedicated graphics card.");
            if (int scale = ResolutionScaleOf(SettingGet(m_config, video, "resolution_scale"));
                scale >= 1 && m_s->game.platform == GamePlatform::Xbox360)
                scaleHint += "\n" + Tf("{} x {} for the 3D scene", 1120 * scale, 704 * scale);
            ui::SettingRow(Tr("Resolution scale"), scaleHint.c_str());
            SettingSelect("##scale", video, "resolution_scale", ScaleChoices, 0);

            // The upscaler (none, FSR 1, FSR 3) and its preset, shown while one is on; the game's F3 menu changes both too.
            std::string upscaler = "off";
            if (m_s->game.platform == GamePlatform::Xbox360) // the Wii U host has no upscaler
            {
                ui::SettingRow(Tr("Upscaling"),
                    Tf("AMD upscaling: faster, nearly as sharp ({} in game).", ui::Ctx().gameMenu).c_str());
                SettingSelect("##upscaler", video, "upscaler", UpscalerChoices, 0);
                upscaler =
                    UpscalerChoices[size_t(ChoiceIndex(UpscalerChoices, SettingGet(m_config, video, "upscaler"), 0))]
                        .value;
            }
            if (upscaler != "off")
            {
                ui::SettingRow(Tr("FSR quality"),
                    upscaler == "fsr1" ? Tr("Quality is the sharpest, Ultra Performance the fastest.")
                                       : Tr("Native AA is the sharpest, Ultra Performance the fastest."));
                SettingSelect(
                    "##fsrquality", video, "fsr_quality", FsrQualityChoicesOf(upscaler), FsrQualityDefault(upscaler));
            }
            if (upscaler == "fsr3")
            {
                // FSR 3 frame generation: needs the upscaler, so shown with it, where the game can run it. Greyed and off until
                // it renders as it should (0.9.4): the game ignores fsr_frame_generation meanwhile, its F3 row says the same.
                if (FrameGenerationOffered(m_s->game.id))
                {
                    const std::string hint =
                        Tf("Doubles the frames shown; a little more input delay ({} in game).", ui::Ctx().gameMenu) +
                        "\n" + Tr("Coming later");
                    ui::SettingRow(Tr("Frame generation"), hint.c_str());
                    bool frameGeneration = false;
                    ui::Toggle("##framegen", &frameGeneration, true);
                }
            }

            if (m_s->game.id == std::string_view("swapforce"))
            {
                ui::SettingRow(Tr("Original resolution"), Tr("The 3D scene at the console's size."));
                toggle("##originalresolution", "original_resolution", "0");
            }

            ui::SettingRow(Tr("Texture filtering"), Tr("Keeps textures sharp at an angle."));
            SettingSelect("##filter", video, "anisotropy", FilterChoices, 0);

            // The games whose FXAA pass the runtime knows. Not chosen, the runtime picks Gentle from resolution scale 2 (the automatic
            // scale is 2 on Apple silicon and discrete GPUs, 1 on integrated ones: the page shows Gentle, the runtime may use Game there).
            if (const std::string_view id = m_s->game.id;
                m_s->game.platform == GamePlatform::WiiU || id == "swapforce" || id == "trapteam")
            {
                ui::SettingRow(Tr("Edge smoothing"), Tr("FXAA also softens texture detail; Gentle keeps more of it."));
                SettingSelect("##edgesmoothing", video, "edge_smoothing", EdgeSmoothingChoices,
                    ResolutionScaleOf(SettingGet(m_config, video, "resolution_scale")) == 1 ? 0 : 1);
            }

            ui::EndSettings();
        }

        // The game's HD textures (made from the disc). PLAY still passes texture_packs=0 and texture_dump=0 (ApplyGameVideo).
        if (!HdTexturesOffered())
            return; // no header without its rows
        ui::SectionHeader(Tr("Textures"));
        if (ui::BeginSettings("##textures"))
        {
            DrawHdTextures();
            ui::EndSettings();
        }
        DrawHdStatus();
    }

    // The game's sound: [<game>.audio], which the game reads after [audio].
    void App::DrawGameSound()
    {
        if (!ui::BeginSettings("##sound"))
            return;
        const std::string audioSection = std::string(m_s->game.id) + ".audio";
        const bool single = GameTabCount(m_s->game) == 0;
        // Their hosts have no F3 menu.
        const std::string volumeHint = Tf("The game's volume ({} in game).", ui::Ctx().gameMenu);
        ui::SettingRow(Tr("Volume"), single ? nullptr : volumeHint.c_str());
        int volume = std::clamp(int(SettingInt(m_config, audioSection.c_str(), "volume", 100)), 0, 100);
        if (ui::Slider("##volume", &volume, 0, 100, { .step = 10 }))
            Set(audioSection.c_str(), "volume", std::to_string(volume));
        if (single) // its sound is stereo: no speakers to choose
        {
            ui::EndSettings();
            return;
        }

        ui::SettingRow(Tr("Speakers"), Tr("Auto: 5.1 when the device has six channels."));
        SettingSelect("##speakers", audioSection.c_str(), "speakers", SpeakerChoices, 0);

        // Trap Team's portal has a speaker for the traps' voices; the game reads the switch from [trapteam.audio].
        if (m_s->game.id == std::string_view("trapteam") || m_s->game.id == std::string_view("trapteam_wiiu"))
        {
            // The Wii U edition never sends them to a real portal (the forge's runtime/host/local_portal.cpp).
            const std::string& menu = ui::Ctx().gameMenu;
            ui::SettingRow(Tr("Portal sound"),
                (m_s->game.platform == GamePlatform::WiiU
                        ? Tf("The traps' voices, played by the device ({} in game).", menu)
                        : Tf("The traps' voices: a Traptanium portal plays them, else the device ({} in game).", menu))
                    .c_str());
            bool portalSound = ParseBool(SettingGet(m_config, audioSection.c_str(), "portal_sound", "1"));
            if (ui::Toggle("##portalsound", &portalSound))
                Set(audioSection.c_str(), "portal_sound", portalSound ? "1" : "0");
            // Where the device plays them ([trapteam.audio] portal_sound_device): the game's sound, or an output by its
            // name, such as a controller's speaker. The outputs are listed only while the list is open.
            if (portalSound)
            {
                ui::SettingRow(Tr("Portal sound output"),
                    Tr("Where the device plays the traps' voices, such as a controller's speaker."));
                const std::string saved = SettingGet(m_config, audioSection.c_str(), "portal_sound_device");
                if (ui::BeginSelect("##portalsounddevice", saved.empty() ? Tr("Game sound") : saved.c_str()))
                {
                    if (ui::SelectOption(Tr("Game sound"), saved.empty()))
                        Set(audioSection.c_str(), "portal_sound_device", "");
                    for (const auto& [name, connected] :
                        gamemusic::PortalSoundOutputs(saved, gamemusic::PlaybackOutputNames()))
                    {
                        const std::string label = connected ? name : Tf("{} (not connected)", name);
                        if (ui::SelectOption(label.c_str(), name == saved))
                            Set(audioSection.c_str(), "portal_sound_device", name);
                    }
                    ui::EndSelect();
                }
            }
        }
        ui::EndSettings();
    }

    void App::DrawGameLanguage()
    {
        if (!ui::BeginSettings("##language"))
            return;
        // Trap Team's voices come with the text (its language packs hold both), a Wii or 3DS game's with the console's, a phone game's with its:
        // one choice for the two.
        const bool together = FirstEdition(m_s->game) == std::string_view("trapteam") || GameTabCount(m_s->game) == 0 ||
                              m_s->game.platform == GamePlatform::N3DS;
        ui::SettingRow(Tr(together ? strings::GameLanguage : strings::GameText),
            Tr(together ? strings::GameLanguageHint : strings::GameTextHint));
        // Nothing chosen: the launcher's own language when the disc holds it, as the game is then started in it (game_run.cpp).
        auto fallback = [](const std::vector<Choice>& choices) {
            return std::max(0, ChoiceIndex(choices, i18n::Current(), 0));
        };
        const std::vector<Choice> text = GameLanguageChoices(m_config, m_s->game.id, false);
        SettingSelect("##text", m_s->game.id, "language", text, fallback(text));
        if (!together)
        {
            ui::SettingRow(Tr(strings::GameVoices), Tr(strings::GameVoicesHint));
            const std::vector<Choice> voice = GameLanguageChoices(m_config, m_s->game.id, true);
            SettingSelect("##voice", m_s->game.id, "voice_language", voice, 0);
        }
        ui::EndSettings();
    }

    // ---- Disc --------------------------------------------------------------------------------------------------------

    // The game forgets its disc image: PLAY asks for one again. The file, the built game and the saves are not touched.
    void App::ForgetDisc()
    {
        m_s->verify.Join();
        m_s->chosen.clear();
        m_s->disc = DiscState::None;
        m_s->discPath.clear();
        m_s->discSize = 0;
        m_s->check = {};
        m_s->discChecked.reset();
        m_s->discCheckWanted = false;
        m_s->installView = m_s->kitUsed = false;
        m_config[m_s->game.id].erase("iso");
        m_config[m_s->game.id].erase("update");
        StoreDiscLanguages(m_config, m_s->game.id, {});
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        RefreshInstall();
    }

    void App::DrawGameDisc()
    {
        if (m_s->fromCopy)
        {
            // The game plays from its copied game data: the image is not used, so its buttons are not offered.
            const std::string iso = SettingGet(m_config, m_s->game.id, "iso");
            ui::Text(ui::TextStyle::Body, iso.empty() ? Tr("None chosen.") : DiscFileName(iso).c_str());
            ui::Text(ui::TextStyle::Caption, Tr("Not needed: the game plays from its copied data."), ui::color::Dim);
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            DrawDiscCheck(); // of the copy
            DrawCheckAgain();
        }
        else
        {
            ui::Text(ui::TextStyle::Body,
                m_s->discPath.empty() ? Tr("None chosen yet.") : DiscFileName(m_s->discPath).c_str());
            const GameInfo* other = nullptr;
            switch (m_s->disc)
            {
            case DiscState::Ready: DrawDiscCheck(); break;
            case DiscState::Verifying: ui::StatusPill(ui::Status::Busy, (m_s->verify.Stage() + "...").c_str()); break;
            case DiscState::Failed:
                ui::StatusPill(ui::Status::Error, SlotStatus(m_s).text.c_str());
                ui::Text(ui::TextStyle::Body, m_s->check.message.c_str(), ui::color::InkSoft);
                if (m_s->check.status == GameSourceStatus::WrongGame)
                    other = FindEnabledGame(m_s->check.otherGame, m_config);
                break;
            case DiscState::None: break;
            }
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            const bool busy = Installing() || m_s->disc == DiscState::Verifying || m_s->copyJob.Running();
            if (other != nullptr)
            {
                ui::ButtonOptions use;
                use.kind = ui::ButtonKind::Primary;
                use.disabled = busy;
                if (ui::Button(Tf("Use it for {}", other->name).c_str(), use))
                    UseDiscForOtherGame();
                ImGui::SameLine(0, ui::space::S);
            }
            ui::ButtonOptions remove;
            remove.disabled = busy || m_s->discPath.empty();
            if (ui::Button(Tr("Remove"), remove))
                ForgetDisc();
            ImGui::SameLine(0, ui::space::S);
            ui::ButtonOptions folder;
            folder.icon = ui::Icon::Folder;
            folder.disabled = busy || m_s->discPath.empty();
            if (ui::Button(Tr("Show in folder"), folder))
            {
                std::filesystem::path parent =
                    std::filesystem::path(std::u8string(m_s->discPath.begin(), m_s->discPath.end())).parent_path();
                if (!OpenFolder(parent))
                    Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
            }
            ui::Text(ui::TextStyle::Caption,
                SourceText(m_s->game, N_("The file stays where it is."), N_("The file stays where it is.")),
                ui::color::Dim);
            DrawCheckAgain();
            DrawGameUpdate();
        }
        if (m_s->game.platform == GamePlatform::Xbox360)
            DrawGameData();
    }

    // The game plays without its update: the player adds the one they have, and can remove it. Either way the game is
    // installed again for its new version, and the saves stay.
    void App::DrawGameUpdate()
    {
        if (!HasUpdate(m_s->game) || m_s->discPath.empty())
            return;
        const std::string update = UpdateFolder(), beside = m_s->check.updateBeside;
        ui::SectionHeader(Tr("Update (optional)"));
        if (UpdateInside())
        {
            ui::Text(ui::TextStyle::Body, Tr("Included in the game's .wua."));
            return;
        }
        if (update.empty())
            ui::Text(ui::TextStyle::Body,
                beside.empty() ? UpdateAddsLevels(m_s->game)
                                     ? Tr("None. The game works without it, but the update adds two levels.")
                                     : Tr("None (the game works without it)")
                               : Tf("Found beside the game: {}", DiscFileName(beside)).c_str());
        else
            ui::Text(ui::TextStyle::Body, DiscFileName(update).c_str());
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        const bool ready = m_s->disc == DiscState::Ready,
                   busy = Installing() || m_s->disc == DiscState::Verifying || m_session.Running() == m_s->game.id;
        if (update.empty() && !beside.empty())
        {
            if (ui::Button(Tr("Use this update"), { .kind = ui::ButtonKind::Primary, .disabled = busy || !ready }))
                SetUpdateFolder(beside);
            ImGui::SameLine(0, ui::space::S);
        }
        if (ui::Button(update.empty() ? Tr("Add the update...") : Tr("Change the update"),
                { .disabled = busy || (update.empty() && !ready) }))
            BrowseUpdate();
        if (!update.empty())
        {
            ImGui::SameLine(0, ui::space::S);
            if (ui::Button(Tr("Remove the update"), { .disabled = busy }))
                SetUpdateFolder({});
        }
        // Each version has its own saves (<saves>/v<version>): the game without the update cannot read the update's.
        ui::Text(ui::TextStyle::Caption,
            update.empty() ? Tr("You'll have to install the game again. The update starts from a copy of your saves, "
                                "then keeps its own.")
                           : Tr("You'll have to install the game again. It goes back to the saves made without the "
                                "update, and the others come back if you add it again."),
            ui::color::Dim);
        if (ready && NeedsInstall())
        {
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            if (ui::Button(Tr("Install the game"), { .kind = ui::ButtonKind::Primary, .disabled = busy }))
            {
                GoTo(Page::Play);
                StartInstall();
            }
        }
    }

    // Reads the verified disc again (its kept result forgotten): after the drive had trouble, or a copy was repaired.
    void App::DrawCheckAgain()
    {
        if (m_s->disc != DiscState::Ready || m_s->game.platform == GamePlatform::WiiU ||
            m_s->game.platform == GamePlatform::N3DS)
            return;
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        ui::ButtonOptions again;
        again.disabled = DiscChecking(*m_s) || Installing() || m_s->copyJob.Running();
        if (ui::Button(Tr("Check again"), again))
            WantDiscCheck(true);
    }

    // ---- Saves -------------------------------------------------------------------------------------------------------

    // The game's save backups (save_backup.h): one row per backup (date, time, size) and the button that puts it back.
    // The game keeps them itself before it overwrites a save; restoring one first keeps the saves the player has now.
    void App::RefreshSaveBackups()
    {
        m_s->saveBackups = savebackup::List(savebackup::Root(m_s->game.id));
        m_s->saveBackupsLoaded = true;
    }

    void App::RestoreSaveBackup(const std::string& stamp)
    {
        const savebackup::Restore restore =
            savebackup::RestoreBackup(savebackup::Root(m_s->game.id), stamp, savetransfer::Of(m_s->game.id).progress);
        m_s->saveBackupsLoaded = false; // the restore made a backup of its own
        if (restore.ok)
            Toast(Tf("Saves restored from {}", BackupWhen(stamp)), ui::ToastKind::Success);
        else if (restore.error == "the game is running")
            Toast(Tr("Quit the game before restoring a backup"), ui::ToastKind::Error);
        else
            Toast(Tf("Couldn't restore the backup: {}", restore.error), ui::ToastKind::Error);
    }

    void App::DrawSaveBackups()
    {
        if (!m_s->saveBackupsLoaded)
            RefreshSaveBackups();
        const bool running =
            savebackup::GameRunning(savebackup::Root(m_s->game.id)) || m_session.Running() == m_s->game.id;
        ui::Text(ui::TextStyle::Caption,
            running ? Tr("The game is running: quit it to restore a backup.") : Tr("Earlier versions of your saves."),
            ui::color::Dim);
        ui::ButtonOptions folder;
        folder.icon = ui::Icon::Folder;
        if (ui::Button(Tr("Show in folder"), folder))
        {
            std::filesystem::path saves = savebackup::Root(m_s->game.id);
            std::error_code error;
            std::filesystem::create_directories(saves, error);
            if (!OpenFolder(saves))
                Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
        }
        ImGui::SameLine(0, ui::space::S);
        if (ui::Button(Tr("Export..."), { .disabled = running }))
            ExportSaves(
                { savetransfer::Of(m_s->game.id) }, Tf("{} saves", GameName(m_s->game.id, GameNameForm::Short)));
        ImGui::SameLine(0, ui::space::S);
        if (ui::Button(Tr("Import..."), { .kind = ui::ButtonKind::Danger,
                                            .disabled = running,
                                            .hold = true,
                                            .tooltip = Tr(strings::ImportSavesHint) }))
            ImportSaves({ savetransfer::Of(m_s->game.id) });
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        if (m_s->saveBackups.empty())
        {
            ui::EmptyState(ui::Icon::Folder, Tr("No backups yet."));
            return;
        }

        // Five rows at a time; the newest first. Each: when, how many files, the size, and the hold button that puts it back.
        ui::ButtonOptions restore;
        restore.kind = ui::ButtonKind::Danger;
        restore.hold = true;
        restore.disabled = running;
        restore.tooltip = Tr(strings::RestoreSavesHint);
        const float rowHeight =
            ui::height::Large + ui::space::XXS + ImGui::GetStyle().ItemSpacing.y; // a row and the gap after it
        ui::BeginRoomyChild("##savebackuplist",
            ImVec2(0, std::min(5 * rowHeight, rowHeight * float(m_s->saveBackups.size()))),
            ImGuiChildFlags_NavFlattened);
        const float buttonWidth = ui::ButtonWidth(Tr(strings::RestoreSaves), restore);
        for (const savebackup::Entry& backup : m_s->saveBackups)
        {
            ImGui::PushID(backup.stamp.c_str());
            const float top = ImGui::GetCursorPosY();
            const std::string when = BackupWhen(backup.stamp), size = ui::FormatSize(backup.bytes);
            const std::string files =
                backup.files == 1 ? std::string(Tr("One file")) : Tf("{} files", ui::FormatNumber(backup.files));
            ui::ListRowOptions row;
            row.subtitle = files.c_str();
            row.trailing = size.c_str();
            row.width = ImGui::GetContentRegionAvail().x - buttonWidth - ui::space::S;
            ui::ListRow(when.c_str(), row);
            ImGui::SameLine(0, ui::space::S);
            ImGui::SetCursorPosY(top + (ui::height::Large - ui::height::Normal) / 2);
            if (ui::Button(Tr(strings::RestoreSaves), restore))
                RestoreSaveBackup(backup.stamp);
            ImGui::SetCursorPosY(top + ui::height::Large);
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            ImGui::PopID();
        }
        ui::EndRoomyChild();
    }

    // A file a player keeps or takes to another computer: one game's saves, or every game's (the Profiles dialog).
    void App::ExportSaves(const std::vector<savetransfer::GameSaves>& games, const std::string& name)
    {
        if (std::none_of(games.begin(), games.end(), savetransfer::HasSaves))
            return Toast(Tr("No saves to export yet"));
        const std::string stamp = savebackup::Now(); // YYYYMMDD-HHMMSS
        std::string file =
            name + " " + stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2) + ".zip";
        std::replace_if( // what a file name cannot hold on Windows
            file.begin(), file.end(),
            [](char c) { return std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos; }, ' ');
        const std::string start = datadir::Text(DesktopFolder() / datadir::FromText(file));
        const SDL_DialogFileFilter filters[] = { { Tr("Saves file"), "zip" } };
        const std::vector<std::string> chosen =
            ChooseFiles(m_window, SDL_FILEDIALOG_SAVEFILE, Tr("Export the saves"), filters, false, start.c_str());
        if (chosen.empty())
            return;
        std::filesystem::path zip = datadir::FromText(chosen.front());
        if (zip.extension().empty())
            zip += ".zip";
        const std::string error = savetransfer::Export(games, zip, m_profiles.Active().xuid);
        Toast(error.empty() ? std::string(Tr("Saves exported")) : error,
            error.empty() ? ui::ToastKind::Success : ui::ToastKind::Error);
    }

    // The file's saves of `games` replace theirs; each game's own are kept first as a backup (savebackup::ImportSaves).
    void App::ImportSaves(const std::vector<savetransfer::GameSaves>& games)
    {
        const SDL_DialogFileFilter filters[] = { { Tr("Saves file"), "zip" } };
        const std::vector<std::string> chosen =
            ChooseFiles(m_window, SDL_FILEDIALOG_OPENFILE, Tr("Import saves"), filters, false);
        if (chosen.empty())
            return;
        const std::filesystem::path scratch = LauncherDataFolder() / "saves-import";
        const savetransfer::Opened opened = savetransfer::Open(datadir::FromText(chosen.front()), scratch);
        std::vector<std::string> done;
        const std::string error = opened.error.empty() ? savetransfer::Import(opened, games, done) : opened.error;
        std::error_code removed;
        datadir::RemoveTree(scratch, removed);
        for (const std::unique_ptr<GameSlot>& slot : m_slots)
            slot->saveBackupsLoaded = slot->dataSizesLoaded = false;
        if (m_s != nullptr)
            RefreshProgress(true);
        if (!error.empty())
            return Toast(error, ui::ToastKind::Error);
        std::string names;
        for (const std::string& id : done)
            names += (names.empty() ? "" : ", ") + std::string(GameName(id, GameNameForm::Short));
        if (opened.xuid != m_profiles.Active().xuid)
            Toast(Tr("Saves imported from another profile: if a game doesn't open them, restore the latest backup"),
                ui::ToastKind::Warning);
        else
            Toast(games.size() == 1 ? std::string(Tr("Saves imported")) : Tf("Saves imported: {}", names),
                ui::ToastKind::Success);
    }

    // ---- Game: shortcut, folders, reinstall, delete data, uninstall -----------------------------------------------------

    void App::RefreshDataSizes()
    {
        m_s->dataSizes = MeasureGameData(FoldersOf(m_s->game.id));
        m_s->dataSizesLoaded = true;
    }

    void App::RunDataAction(const DataResult& result, const char* done) // `done`: an English string, translated here
    {
        m_s->saveBackupsLoaded = m_s->dataSizesLoaded = false;
        Toast(result.ok ? Tf("{}: {} freed", Tr(done), ui::FormatSize(result.freed)) : result.error,
            result.ok ? ui::ToastKind::Success : ui::ToastKind::Error);
    }

    void App::RunUninstall(const DataResult& result)
    {
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        m_s->installed = {};
        RefreshInstall();
        RunDataAction(result, N_("Game uninstalled"));
    }

    namespace
    {
        FolderAnswer g_portableFolder; // the portable copy's folder

        constexpr const char* SystemName()
        {
#if defined(_WIN32)
            return "Windows";
#elif defined(__APPLE__)
            return "macOS";
#else
            return "Linux";
#endif
        }
    }

    // The game in one file for this system (portable_export.h): the player reads what it is and chooses a folder, then it is
    // written in the background.
    void App::DrawPortableExport()
    {
        if (m_s->game.platform != GamePlatform::Xbox360)
            return;
        if (const std::string folder = g_portableFolder.Take(); !folder.empty())
            StartPortableExport(datadir::FromText(folder));
        const bool built = !m_s->installed.runtime.empty(), ready = built && m_s->disc == DiscState::Ready;
        const bool running = m_s->portableJob.Running();
        std::string hint = !built   ? Tr("Install the game first.")
                           : !ready ? Tr("Choose the disc image first.")
#if defined(_WIN32)
                                    : Tr("The game in one folder: it plays without the launcher or the disc image.");
#else
                                    : Tr("The game in one file: it plays without the launcher or the disc image.");
#endif
        if (running)
        {
            const uint64_t total = m_s->portableJob.Total();
            hint = total == 0
                       ? std::string(Tr("Exporting..."))
                       : Tf("Exporting: {} of {}", ui::FormatSize(m_s->portableJob.Bytes()), ui::FormatSize(total));
        }
        else if (!m_s->portableMessage.empty())
            hint = m_s->portableMessage;
        ui::SettingRow(Tr("Portable copy"), hint.c_str());
        if (running)
        {
            ui::ProgressBar(m_s->portableJob.Fraction(), -1, true);
            ui::ButtonOptions stop;
            stop.icon = ui::Icon::Stop;
            ui::AlignRight(ui::ButtonWidth(Tr("Stop"), stop));
            if (ui::Button(Tr("Stop"), stop))
                m_s->portableJob.Cancel();
            return;
        }
        ui::ButtonOptions exportOptions;
        exportOptions.icon = ui::Icon::ArrowUp; // out of the launcher, as every export
        exportOptions.disabled = !ready || Installing();
        const std::string label = Tf("Export for {}", SystemName());
        const bool saved = !m_s->portablePath.empty();
        ui::AlignRight(ui::ButtonWidth(label.c_str(), exportOptions) + (saved ? ui::space::S + ui::height::Normal : 0));
        if (ui::Button(label.c_str(), exportOptions))
        {
            m_portableAsk = true;
            OpenPortableExport();
        }
        if (saved)
        {
            ImGui::SameLine(0, ui::space::S);
            if (ui::IconButton("##portablefolder", ui::Icon::Folder, Tr("Show in folder")) &&
                !OpenFolder(m_s->portablePath.parent_path()))
                Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
        }
    }

    void App::DrawPortableDialog()
    {
        const bool ready = !m_s->installed.runtime.empty() && m_s->disc == DiscState::Ready;
        if (m_s->portableJob.Running())
            return;

        // What the copy is, before anything is written: only for a game that is installed and has its disc (not "Up to 0 bytes").
        if (!ready)
            m_portableAsk = false;
        if (m_portableAsk &&
            ui::BeginModal("##portable", Tr("Export a portable copy"), &m_portableAsk, ui::ModalSize::Medium))
        {
            ui::Text(ui::TextStyle::Body,
                Tr("This copy holds your game. It is for your personal use only: do not share it."), ui::color::Ink);
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            const uint64_t size = m_s->fromCopy ? m_s->copy.total : m_s->discSize;
            const uint64_t hdBytes = m_s->portableHdBytes;
            ui::Text(ui::TextStyle::Caption,
                Tf("It plays on {} without the launcher or the disc image, with the same saves and settings as the "
                   "installed game. "
                   "It never updates: to update it, export it again. Up to {}.",
                    SystemName(), ui::FormatSize(size + (m_s->portableHd ? hdBytes : 0)))
                    .c_str(),
                ui::color::Dim);
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            ui::Text(ui::TextStyle::Caption, m_s->portableSettings.c_str(), ui::color::Dim);
            // Only once they are made: the copy holds them as they are (off, it is the smaller file).
            if (hdBytes != 0 && ui::BeginSettings("##portablehd"))
            {
                const std::string hint =
                    Tf("{} with them, {} without.", ui::FormatSize(size + hdBytes), ui::FormatSize(size));
                ui::SettingRow(Tr("Include HD textures"), hint.c_str());
                ui::Toggle("##portablehdtoggle", &m_s->portableHd);
                ui::EndSettings();
            }
            if (ui::ModalActions(&m_portableAsk, Tr("Choose a folder..."), Tr("Cancel")) == ui::ModalResult::Confirm)
            {
                m_portableAsk = false;
                if (const char* folder = LauncherEnv("ARKEYAN_LAUNCHER_TEST_PORTABLE_DIR")) // tests: no dialog
                    StartPortableExport(datadir::FromText(folder));
                else
                {
                    const std::string desktop = datadir::Text(DesktopFolder());
                    SDL_ShowOpenFolderDialog(FolderAnswer::Chosen, &g_portableFolder, m_window, desktop.c_str(), false);
                }
            }
            ui::EndModal();
        }
    }

    // What the dialog shows: the HD textures when they are made (the switch off), and the settings the copy carries.
    void App::OpenPortableExport()
    {
        m_s->portableHd = false;
        m_s->portableHdBytes = HdTexturesOffered() && HdTexturesWanted(*m_s) && !m_s->hdJob.Running()
                                   ? PortableHdTexturesBytes(HdTexturesFolder())
                                   : 0;
        const portable::IniSections settings = portable::ParseIni(PortableSettings(m_config, m_s->game.id, false));
        auto get = [&](const std::string& section, const char* key) {
            auto lines = settings.find(section);
            if (lines == settings.end())
                return std::string();
            auto value = lines->second.find(key);
            return value != lines->second.end() ? value->second : std::string();
        };
        const std::string scale = get(GameVideoSection(m_s->game.id), "resolution_scale");
        LauncherConfig language;
        if (std::string code = get(m_s->game.id, "language"); !code.empty())
            language[m_s->game.id]["language"] = code;
        m_s->portableSettings = Tf("Settings: {} FPS · Resolution scale {} · {}",
            get(GameVideoSection(m_s->game.id), "fps_limit"),
            scale.empty() || scale == "auto" ? Tr("Auto") : "x" + scale, LauncherLanguageLabel(language, m_s->game));
    }

    void App::StartPortableExport(const std::filesystem::path& folder)
    {
        if (m_s->installed.runtime.empty() || m_s->disc != DiscState::Ready || Installing() ||
            m_s->portableJob.Running())
            return;
        PortableSpec spec;
        spec.gameId = m_s->game.id;
        spec.runtime = datadir::FromText(m_s->installed.runtime);
        spec.source = m_s->discPath;
        spec.collection = datadir::FromText(m_s->collection->Folder());
        spec.keys = PortableKeys(m_config, m_s->game.id);
        const bool hd = m_s->portableHd && m_s->portableHdBytes != 0;
        spec.settings = PortableSettings(m_config, m_s->game.id, hd);
        if (hd)
            spec.hdTextures = HdTexturesFolder();
        spec.info = { m_s->game.id, m_s->installed.gameVersion, m_s->installed.kitVersion, m_s->check.xexSha256,
            PortableStamp() };
        spec.folder = folder;
        spec.name = PortableName(m_s->game.id);
        if (const char* free =
                LauncherEnv("ARKEYAN_LAUNCHER_COPY_FREE_BYTES")) // tests: the room to assume, as for the copy
            spec.freeBytes = std::strtoll(free, nullptr, 10);
        m_s->portablePath.clear();
        m_s->portableMessage.clear();
        m_s->portableJob.Start(spec);
    }

    void App::FinishPortableExport()
    {
        PortableResult result = m_s->portableJob.Collect();
        if (result.outcome == PortableResult::Outcome::Done)
        {
            m_s->portablePath = result.path;
            TaskEnded(TaskKind::Export, Tf("Portable copy saved: {}", datadir::Text(result.path.filename())), false);
        }
        else if (result.outcome == PortableResult::Outcome::Cancelled)
            TaskStopped(Tr("Export stopped"));
        else
        {
            m_s->portableMessage = PortableFailureText(result);
            TaskEnded(TaskKind::Export, m_s->portableMessage, true);
        }
    }

    // A shortcut on the Desktop that opens Arkeyan Launcher on this game and starts it, with the game's icon from its disc.
    void App::CreateShortcut()
    {
        ShortcutSpec spec;
        spec.gameId = m_s->game.id;
        spec.gameName = m_s->game.name;
        spec.launcher = SelfExecutable();
        // The built game's own icon (game_icon.png in its folder: the disc's logo, made by Arkeyan-Builder), else the disc's title icon.
        spec.iconFolder = GameInstallFolder({});
        if (std::ifstream file(spec.iconFolder / "game_icon.png", std::ios::binary); file)
            spec.iconPng.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        if (spec.iconPng.empty())
            spec.iconPng = m_s->meta.iconPng;
        spec.folder = DesktopFolder();
        ShortcutResult result = CreateDesktopShortcut(spec);
        Toast(result.ok ? Tr("Shortcut added to the Desktop") : result.error,
            result.ok ? ui::ToastKind::Success : ui::ToastKind::Error);
    }

    // The games whose Nightmare the game locks until the story is beaten: offered at once, the save is not changed
    // ([<game>] nightmare_from_start).
    void App::DrawNightmareRow()
    {
        ui::SettingRow(
            Tr("Nightmare from the start"), Tr("Before you beat the game. Your save is untouched."), Tr("Difficulty"));
        bool value = ParseBool(SettingGet(m_config, m_s->game.id, "nightmare_from_start", "0"));
        if (ui::Toggle("##nightmarefromstart", &value))
            Set(m_s->game.id, "nightmare_from_start", value ? "1" : "0");
    }

    // The cheats the game's hooks know ([<game>] cheats): they change what the game reads while on, never the save, but
    // Infinite gold, which really fills the gold.
    void App::DrawCheatRows(uint32_t offered)
    {
        const uint32_t on = cheats::Parse(SettingGet(m_config, m_s->game.id, "cheats", "none"));
        for (const cheats::Name& cheat : cheats::Names)
        {
            if ((offered & cheat.cheat) == 0)
                continue;
            const char* label = cheat.cheat == cheats::Gold         ? Tr("Infinite gold")
                                : cheat.cheat == cheats::Invincible ? Tr("Invincible")
                                : cheat.cheat == cheats::Levels     ? Tr("Every level open")
                                : cheat.cheat == cheats::Revive     ? Tr("Revive on the portal")
                                                                    : Tr("Every gate open");
            ui::SettingRow(label,
                cheat.cheat == cheats::Gold ? Tr("Your gold stays full. The gold is kept by your figures.")
                : cheat.cheat == cheats::Revive
                    ? Tr("A Skylander out of health: take it off the portal and put it back.")
                    : Tr("Only while it is on. Your save is untouched."),
                Tr("Cheats"));
            bool value = (on & cheat.cheat) != 0;
            if (ui::Toggle(("##cheat" + std::string(cheat.key)).c_str(), &value))
                Set(m_s->game.id, "cheats", cheats::Format(value ? on | cheat.cheat : on & ~cheat.cheat));
        }
        // Local only, the game turns them off online.
        if ((offered & cheats::Multiplier) == 0)
            return;
        const auto multiplier = [&](const char* label, const char* help, const char* id, const char* key) {
            ui::SettingRow(label, help, Tr("Cheats"));
            const uint32_t factor = CheatFactor(m_config, m_s->game.id, key);
            int at = int(std::find(std::begin(cheats::Multipliers), std::end(cheats::Multipliers), factor) -
                         std::begin(cheats::Multipliers));
            const std::vector<const char*> labels = { "x0", "x1", "x2", "x5", "x10" };
            if (ui::Segmented(id, labels, &at))
                Set(m_s->game.id, key, std::to_string(cheats::Multipliers[size_t(at)]));
        };
        multiplier(Tr("XP multiplier"),
            Tr("Every gain of XP is multiplied. x0: no XP, the level stays. Your figures keep it. Off in online "
               "games."),
            "##cheatxp", "cheat_xp");
        multiplier(Tr("Gold multiplier"),
            Tr("Every gain of gold is multiplied. x0: no gold. Your figures keep it. Off in online games."),
            "##cheatgold", "cheat_gold");
    }

    // Mods (change how the game plays, give nothing) apart from the cheats (change what the game gives or its rules).
    void App::DrawGameExtras()
    {
        ui::SectionHeader(Tr("Mods"), nullptr, false);
        if (ui::BeginSettings("##qol"))
        {
            if (FourPlayersOffered(m_s->game.id))
            {
                ui::SettingRow(Tr("Players 3 and 4"), Tr("Two more players, each with their own controller."));
                bool four = ParseBool(SettingGet(m_config, m_s->game.id, "four_players", "0"));
                if (ui::Toggle("##fourplayers", &four))
                    Set(m_s->game.id, "four_players", four ? "1" : "0");
            }
            if (HudEdgeOffered(m_s->game.id))
            {
                ui::SettingRow(Tr("HUD position"), Tr("Moves the players' panels toward the corners of the screen."));
                int edge = std::clamp(int(SettingInt(m_config, m_s->game.id, "hud_edge", 0)), 0, 100);
                if (ui::Slider("##hudedge", &edge, 0, 100, { .step = 10 }))
                    Set(m_s->game.id, "hud_edge", std::to_string(edge));
                DrawHudEdgePreview(edge);
            }
            // Gold, experience and food for every player, as the later games give them.
            if (SharePickupsOffered(m_s->game.id))
            {
                ui::SettingRow(Tr("Shared pickups"), Tr("Gold, experience and food go to every player."));
                bool share = ParseBool(SettingGet(m_config, m_s->game.id, "share_pickups", "1"));
                if (ui::Toggle("##sharepickups", &share))
                    Set(m_s->game.id, "share_pickups", share ? "1" : "0");
            }
            const std::string video = GameVideoSection(m_s->game.id);
            ui::SettingRow(Tr("Skip intro movies"), nullptr);
            bool skip = ParseBool(SettingGet(m_config, video, "skip_intro_movies", "0"));
            if (ui::Toggle("##skipintromovies", &skip))
                Set(video.c_str(), "skip_intro_movies", skip ? "1" : "0");
            if (NightmareFromStartOffered(m_s->game.id))
                DrawNightmareRow();
            ui::EndSettings();
        }
        ui::SectionHeader(Tr("Cheats"));
        if (const uint32_t offered = CheatsOffered(m_s->game.id); offered == 0)
            ui::Text(ui::TextStyle::Body, Tr("No cheats for this game yet"), ui::color::InkSoft);
        else if (ui::BeginSettings("##cheats"))
        {
            DrawCheatRows(offered);
            ui::EndSettings();
        }
    }

    void App::DrawGameManage()
    {
        if (!m_s->saveBackupsLoaded)
            RefreshSaveBackups();
        const GameFolders folders = FoldersOf(m_s->game.id);
        ui::ButtonOptions folder;
        folder.icon = ui::Icon::Folder;
        const char* const files = Tr("Game files");
        const char* const figures = Tr(strings::OpenFigures);
        const bool hasFigures = collection::Catalogue::Get().FindGame(m_s->game.id) != nullptr;
        const float foldersWidth =
            ui::ButtonWidth(files, folder) + (hasFigures ? ui::space::S + ui::ButtonWidth(figures, folder) : 0);
        const float column = std::max(float(ui::height::SettingControl), foldersWidth);

        // The rows share their edges: a disclosure's title and the hairlines start where a settings row's label does.
        bool first = true;
        auto hairline = [&] {
            if (std::exchange(first, false))
                return;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, at.y + 0.5f),
                ImVec2(at.x + ImGui::GetContentRegionAvail().x, at.y + 0.5f),
                ui::Col(ui::color::Hairline, 110 / 255.0f), ui::stroke::Hairline);
        };
        auto settings = [&](const char* id, auto&& draw) {
            hairline();
            if (ui::BeginSettings(id, column))
            {
                draw();
                ui::EndSettings();
            }
        };
        // One unfolded at a time; a link's section is scrolled into view.
        auto disclosure = [&](const char* id, const char* title, GameSection section, ui::DisclosureOptions options,
                              auto&& draw) {
            hairline();
            options.divider = false;
            options.reveal = m_gameManage == section && m_gameSectionScroll > 0;
            if (options.reveal)
                m_gameSectionScroll--;
            const bool wasOpen = m_gameManage == section;
            bool open = wasOpen;
            const bool shown = ui::BeginDisclosure(id, title, &open, options);
            if (open != wasOpen)
            {
                m_gameManage = open ? section : GameSection::None;
                m_gameSectionScroll = 0;
            }
            if (shown)
            {
                draw();
                ui::EndDisclosure();
            }
        };

        // A Wii game has no Extras tab: its Nightmare and cheats stay here.
        if (m_s->game.platform == GamePlatform::Wii)
        {
            if (NightmareFromStartOffered(m_s->game.id))
                settings("##manage", [&] { DrawNightmareRow(); });
            if (const uint32_t offered = CheatsOffered(m_s->game.id); offered != 0)
                settings("##cheats", [&] { DrawCheatRows(offered); });
        }

        {
            std::string state;
            switch (m_s->disc)
            {
            case DiscState::None: state = Tr("None chosen yet."); break;
            case DiscState::Verifying: state = m_s->verify.Stage() + "..."; break;
            case DiscState::Failed: state = SlotStatus(m_s).text; break;
            case DiscState::Ready:
                state = m_s->game.platform == GamePlatform::WiiU ? VersionText(m_s->game, m_s->check)
                        : DiscDamaged(*m_s)                      ? std::string(Tr("Damaged copy"))
                        : m_s->fromCopy                          ? std::string(Tr("No disc image needed."))
                                                                 : DiscFileName(m_s->discPath);
                break;
            }
            ui::DisclosureOptions disc;
            disc.summary = state.c_str();
            bool change = false;
            if (!m_s->fromCopy) // the image is not used then
            {
                disc.action = m_s->discPath.empty() ? Tr("Choose...") : Tr("Change...");
                disc.actionPressed = &change;
                // Primary: the disc to choose (again).
                disc.actionOptions.kind =
                    m_s->discPath.empty() || DiscDamaged(*m_s) ? ui::ButtonKind::Primary : ui::ButtonKind::Secondary;
                disc.actionOptions.disabled =
                    Installing() || m_s->disc == DiscState::Verifying || m_s->copyJob.Running();
            }
            disclosure("##disc", SourceText(m_s->game, N_("Disc"), N_("Game file")), GameSection::Disc, disc,
                [&] { DrawGameDisc(); });
            if (change)
                Browse();
        }

        {
            const size_t count = m_s->saveBackups.size();
            std::string backups = count == 0   ? std::string(Tr("No backups yet."))
                                  : count == 1 ? Tf("{} backup", count)
                                               : Tf("{} backups", count);
            if (count > 0) // newest first
                backups += " · " + Tf("Latest: {}", BackupWhen(m_s->saveBackups.front().stamp));
            ui::DisclosureOptions saves;
            saves.summary = backups.c_str();
            disclosure("##saves", Tr("Saves"), GameSection::Saves, saves, [&] { DrawSaveBackups(); });
        }

        settings("##manageactions", [&] {
#if !defined(__ANDROID__)
            const bool disc = m_s->disc == DiscState::Ready;
            // RecompLauncher makes the shortcuts for the games it installs.
            ui::SettingRow(Tr("Desktop shortcut"), ManagedByRecompLauncher() ? Tr("RecompLauncher makes the shortcuts.")
                                                   : disc ? nullptr
                                                          : SourceText(m_s->game, N_("Choose the disc image first."),
                                                                N_("Choose the game's file first.")));
            ui::ButtonOptions shortcut;
            shortcut.disabled = !disc || ManagedByRecompLauncher();
            if (ui::Button(Tr("Create"), shortcut))
                CreateShortcut();

            DrawPortableExport();
#endif

            ui::SettingRow(Tr("Folders"));
            ui::AlignRight(foldersWidth);
            if (ui::Button(files, folder))
            {
                std::error_code error;
                std::filesystem::create_directories(folders.game, error);
                if (!OpenFolder(folders.game))
                    Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
            }
            if (hasFigures)
                ImGui::SameLine(0, ui::space::S);
            if (hasFigures && ui::Button(figures, folder))
            {
                SDL_CreateDirectory(m_s->collection->Folder().c_str());
                if (!OpenFolder(datadir::FromText(m_s->collection->Folder())))
                    Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
            }
        });
        disclosure("##repair", Tr("Repair or uninstall"), GameSection::Repair, {}, [&] { DrawGameRepair(); });
#if !defined(__ANDROID__)
        DrawPortableDialog();
#endif
    }

    void App::DrawGameRepair()
    {
        if (!m_s->dataSizesLoaded)
            RefreshDataSizes();
        const GameFolders folders = FoldersOf(m_s->game.id);
        const bool busy = Installing() || m_s->hdJob.Running() || m_s->languagesJob.Running() ||
                          m_s->portableJob.Running(),
                   running = GameIsRunning(folders) || m_session.Running() == m_s->game.id;
        // Red only where saves or the game are lost.
        auto hold = [](ui::ButtonKind kind, const char* tooltip, bool disabled) {
            ui::ButtonOptions options;
            options.kind = kind;
            options.hold = true;
            options.tooltip = tooltip;
            options.disabled = disabled;
            return options;
        };

        // Settings rows, as the rest of the tab: what it is and what it frees on the left, one column of buttons on the right.
        const bool built = !m_s->installed.runtime.empty();
        const uint64_t caches = m_s->dataSizes.caches, saves = m_s->dataSizes.saves;
        auto freeable = [&](uint64_t bytes) {
            return running     ? std::string(Tr("The game is running: quit it first."))
                   : bytes > 0 ? Tf("Frees {}.", Freed(bytes))
                               : std::string();
        };
        const std::string cachesHint = freeable(caches), savesHint = freeable(saves),
                          gameHint = Tf("Frees {}. Saves and settings are kept.", Freed(m_s->dataSizes.installed));
        float width = 0;
        for (const char* label :
            { Tr(strings::Reinstall), Tr("Clear caches"), Tr(strings::DeleteData), Tr(strings::Uninstall) })
            width = std::max(width, ui::ButtonWidth(label));
        if (!ui::BeginSettings("##repair", std::max(width, float(ui::height::SettingControl))))
            return;
        auto action = [&](const char* label, ui::ButtonKind kind, const char* tooltip, bool disabled) {
            ui::ButtonOptions options = hold(kind, tooltip, disabled);
            options.width = width;
            ui::AlignRight(width);
            return ui::Button(label, options);
        };
        ui::SettingRow(Tr("Game"), built
                                       ? SourceText(m_s->game, N_("Built for this disc."), N_("Built from this file."))
                                       : Tr("Not built yet."));
        if (action(Tr(strings::Reinstall), ui::ButtonKind::Secondary, Tr(strings::ReinstallHint),
                busy || running || !built) &&
            !Installing())
            StartInstall();
        ui::SettingRow(Tr("Caches"), cachesHint.empty() ? nullptr : cachesHint.c_str());
        if (action(Tr("Clear caches"), ui::ButtonKind::Secondary, Tr(strings::ClearCachesHint),
                busy || running || !built || caches == 0))
            RunDataAction(ClearGameCaches(folders), N_("Caches cleared"));
        ui::SettingRow(Tr("Saves and data"), savesHint.empty() ? nullptr : savesHint.c_str());
        if (action(Tr(strings::DeleteData), ui::ButtonKind::Danger, Tr(strings::DeleteDataHint),
                busy || running || !built || saves == 0))
            RunDataAction(DeleteGameData(folders), N_("Saves and data deleted"));
        ui::SettingRow(Tr("Uninstall"), gameHint.c_str());
        if (action(
                Tr(strings::Uninstall), ui::ButtonKind::Danger, Tr(strings::UninstallHint), busy || running || !built))
        {
            RunUninstall(UninstallGame(folders, m_config));
            if (JapaneseOnly(m_s->game))
                RefreshAddedLanguages();
#if defined(__ANDROID__)
            // Its app too, or its icon stays: Android asks the player first.
            if (const std::string app = std::string("org.arkeyan.game.") + m_s->game.id;
                androidapp::InstalledVersion(app) >= 0)
                androidapp::UninstallGame(app);
#endif
        }
        ui::EndSettings();
    }
}
