#pragma once

// The launcher's look in one place: colours, sizes and fonts. Change these first; the screens only use names from here.
// Art direction ("ink and portal", #151): the game's sky behind (a drawn night sky before a disc is verified), night-blue
// greys for the surfaces, one sky-blue accent, each game's colour flat on its own things with one ink line under them (the
// toys' paint), the eight element colours. There is no publisher artwork: game art comes from the player's own disc.
#include <imgui.h>

namespace LauncherTheme
{
    constexpr ImU32 Rgb(unsigned rgb, unsigned alpha = 255)
    {
        return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, alpha);
    }

    // Backdrop gradient, top to bottom, and the glow behind the portal ring.
    inline constexpr unsigned SkyTop = 0x0B0F2E;
    inline constexpr unsigned SkyBottom = 0x2A1A5E;
    inline constexpr unsigned PortalGlow = 0x5B3FD0;
    // Every page but the game's (Home, Collection, Settings): the page's night grey, flat.
    inline constexpr unsigned PageFill = 0x13161D;

    // The sidebar: the surface grey, light ink. Every grey keeps the night's hue (blue above red and green).
    inline constexpr unsigned Sidebar = 0x1B1F28;
    inline constexpr unsigned SidebarInk = 0xF3F5F9; // light text on the dark sidebar
    inline constexpr unsigned Ready = 0x2EEA8F; // green dot: the disc is verified
    // On the game's art: the surface grey, lighter under the mouse, darker when pressed.
    inline constexpr unsigned BottomBar = 0x252A35; // the update page's band
    inline constexpr unsigned BottomBarRaised = 0x1B1F28, BottomBarRaisedHover = 0x2D3340,
                              BottomBarRaisedActive = 0x14171E;
    inline constexpr unsigned BottomBarBorder = 0x343A47;
    inline constexpr unsigned BadgeInk = 0x0A0C11; // initials on a coming game's badge
    // Surfaces (settings cards, fields, buttons, menus), darkest to lightest, each with its hover and pressed shade.
    inline constexpr unsigned Panel = 0x1B1F28;
    inline constexpr unsigned PanelRaised = 0x252A35, PanelRaisedHover = 0x2B3140, PanelRaisedActive = 0x323948;
    inline constexpr unsigned Field = 0x0E1117, FieldHover = 0x151922, FieldActive = 0x1C212B;
    inline constexpr unsigned Border = 0x2E333E;
    inline constexpr unsigned BorderBright = 0x6A7387;

    inline constexpr unsigned Text = 0xF3F5F9;
    inline constexpr unsigned TextSecondary = 0xC2C8D4;
    inline constexpr unsigned TextDim =
        0x9099AB; // 4.5:1 or more on every surface but a pressed one (docs/launcher_ui.md)
    // The ink line under what comes from the games (cards, Play, their tiles, the figures): 2 points round it and a flat
    // offset under it, no blur.
    inline constexpr unsigned InkLine = 0x0A0C11;

    // The launcher's accent, the sky blue (close to the Skylanders logo's): its own primary action, toggles, sliders, and
    // on its own pages the tabs, bars and focus, which wear the game's colour on a game's pages. The sidebar's selected
    // row has its game's colour, or the accent for Collection and Settings.
    inline constexpr unsigned Accent = 0x6BBAFF;
    inline constexpr unsigned AccentHover = 0x8ECBFF;
    inline constexpr unsigned AccentDark = 0x2F86E0; // a pressed accent button, lines marking a selection
    inline constexpr unsigned AccentInk = 0x0A1B33; // text on the accent
    inline constexpr unsigned SidebarBar = Accent; // the bar of a selected row that is not a game's
    inline constexpr unsigned Danger = 0xFF817A;
    inline constexpr unsigned Ok = 0x48D17A;

    // Element colours: air, earth, fire, water, magic, tech, life, undead.
    inline constexpr unsigned Elements[8] = { 0x3E9FD8, 0x9A6233, 0xE0531F, 0x1F74D1, 0x8E44C9, 0xD08A00, 0x3E9B3F,
        0x5E5A86 };

    // Sizes in points (the window scales them to the display's pixel density).
    inline constexpr float WindowW = 1080, WindowH = 800, WindowMinW = 1024, WindowMinH = 680;
    inline constexpr float MinUiScale = 0.75f, MaxUiScale = 3.0f; // [launcher] ui_scale and the Ctrl +/- zoom
    inline constexpr float SidebarW = 270;
    // The compact layout (phone_home.cpp): a window smaller than WindowMinW x WindowMinH has no sidebar. On Android the
    // scale keeps at least CompactMinW x CompactMinH (a phone's text at a readable size); CompactBarH: its Back bar.
    inline constexpr float CompactMinW = 640, CompactMinH = 480, CompactBarH = 56;
    // NoSidebar: the compact layout at any size (App::BareFlow, which sets it each frame).
    inline bool NoSidebar = false;
    inline bool CompactLayout(ImVec2 display) { return NoSidebar || display.x < WindowMinW || display.y < WindowMinH; }
    inline float PageLeft() { return CompactLayout(ImGui::GetIO().DisplaySize) ? 0 : SidebarW; } // the page's left edge
    inline constexpr float SidebarGameRowMinH = 52; // a name and its state, with air around them
    inline constexpr size_t TasksShown =
        2; // rows in the sidebar's block of work in progress; more: its heading counts them
    inline constexpr float Pad = 24;
    inline constexpr float RadiusSmall = 10, RadiusLarge = 22;

    // Fonts: Outfit for text, Bungee for titles and buttons (both SIL OFL 1.1, resources/fonts).
    inline constexpr float TextSize = 17, TitleSize = 22;

    // Each game's own colour, flat, from its logo, for what belongs to the game: Play, its tile, its Home card's fill
    // before the disc is read, its selected row's bar, its focus ring (docs/launcher_ui.md, "Each game's look").
    struct GameStyle
    {
        unsigned fill; // the logo's main colour
        unsigned ink; // the label on it: 5:1 or more
    };
    inline constexpr GameStyle SpyrosAdventureStyle = { 0x62B2F5, 0x0C2A5C }; // sky blue, navy
    inline constexpr GameStyle GiantsStyle = { 0xFBB431, 0x3A1404 }; // gold, dark brown
    inline constexpr GameStyle SwapForceStyle = { 0xA9D63D, 0x0F2E22 }; // lime, dark green
    inline constexpr GameStyle TrapTeamStyle = { 0xD4142A, 0xFFFFFF }; // the title's red, white
    inline constexpr GameStyle SuperChargersStyle = { 0xF58A0C, 0x081020 }; // the title's orange, its navy outline
    inline constexpr GameStyle ImaginatorsStyle = { 0x3FA6D4, 0x061428 }; // the title's blue, dark navy
    inline constexpr GameStyle BattlegroundsStyle = { 0xFF7A38, 0x0A1030 }; // the title's orange red, its navy outline
    inline constexpr GameStyle LostIslandsStyle = { 0x7BD88F, 0x002040 }; // the islands' green, the title's navy
    inline constexpr GameStyle CloudPatrolStyle = { 0x7FD4FF, 0x002040 }; // the sky's blue
    // The game's style by catalogue id; the launcher's own blue for a game without one.
    const GameStyle& StyleOf(const char* game);

    // The game page: how the logo arrives (once per visit, docs/launcher_ui.md).
    inline constexpr float LogoDropMs = 300, LogoDropDistance = 44;
    inline constexpr int BackdropArtW = 1024; // the painting's width as a texture (Giants' is 1600 px)
    inline constexpr float ArtDim = 0.25f; // alpha of Scrim over every game's painting (the game page, Home's cards)
    // The sidebar's game rows: the logo's box on the left (until the disc is read: the game's tile, its initials on its
    // colour), the name and status beside it.
    inline constexpr float GameLogoW = 72, GameLogoH = 38, GameTile = 40;

    // ImGui widget colours and shapes for the whole window.
    void Apply(ImGuiStyle& style);
}
