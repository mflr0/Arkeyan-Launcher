// The compact layout: a window too small for the sidebar and a page beside it (a phone; CompactLayout). No sidebar; Home
// is a grid of the games with the profile above and Settings and Collection under it, and the other pages have a Back bar
// on top. docs/launcher_ui.md, "Compact layout".
#include "launcher/ui/launcher_app.h"
#include <algorithm>
#include <cfloat>
#include <cstdio>

namespace launcher_ui
{
    // A game's Home card: its painting (else its colour), its name and its state; the caller adds the logo.
    ui::GameCardOptions App::GameCardOf(const LauncherGameEntry& entry, const SlotLine& line)
    {
        ui::GameCardOptions card;
        if (const ArtTexture* art = CachedArt(entry.id, LauncherAssets::Role::HeroBackground, 640))
        {
            card.art = Ref(art->texture);
            SDL_GetTextureSize(art->texture, &card.artSize.x, &card.artSize.y);
            card.artDim = ArtDim;
        }
        card.fill = StyleOf(entry.id).fill; // until its disc is read
        card.name = entry.name;
        card.state = line.text.c_str();
        card.status = StatusOf(line.state);
        card.stateIcon = IconOf(line.state);
        return card;
    }

    bool App::BareFlow() const
    {
#if !defined(__ANDROID__)
        if (!m_testPhone)
            return false;
#endif
        return ManagedByRecompLauncher();
    }

    // In the bare flow only a game with no menu of its own (F3) needs it.
    bool App::SettingsOnPage() const { return !BareFlow() || m_s->game.platform == GamePlatform::Android; }

    // Who plays at the top left, the games as cards (six on screen: 2 x 3 in portrait, 3 x 2 in landscape; more scroll),
    // Settings bottom left and Collection bottom right, then the pad's legend. In the bare flow the cards alone, the game
    // played last first.
    void App::DrawCompactHome()
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize, origin = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float legendH = PlayBandH();
        const float bottom = std::min(origin.y + ImGui::GetContentRegionAvail().y, display.y - legendH - ui::space::M);
        const bool bare = BareFlow();
        const float footerTop = bare ? bottom + ui::space::M : bottom - ui::height::Large;
        const std::vector<GameSlot*> tasks = bare ? std::vector<GameSlot*>{} : WorkingSlots();
        const std::vector<TaskResult*> results = bare ? std::vector<TaskResult*>{} : NewResults();
        const bool working = !tasks.empty() || !results.empty(), wide = display.x > display.y;
        // The tasks' row: over the two buttons, or between them where a phone held sideways has no height left.
        const float tasksH = working && !wide ? ui::height::Large + ui::space::S : 0;
        auto record = [&](const std::string& key) {
            if (m_testPhone)
            {
                const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                m_drawn[key] = fmt::format("{},{}", (min.x + max.x) / 2, (min.y + max.y) / 2);
            }
        };

        if (!bare)
            DrawProfileButton();

        const float gridTop = ImGui::GetCursorScreenPos().y + ui::space::S,
                    gridH = footerTop - tasksH - ui::space::M - gridTop;
        const int columns = wide ? 3 : 2, rows = 6 / columns;
        const float gap = ui::space::M;
        ImGui::SetCursorScreenPos(ImVec2(origin.x, gridTop));
        ImGui::BeginChild("##games", ImVec2(width, std::max(gridH, 1.0f)), ImGuiChildFlags_NavFlattened,
            ImGuiWindowFlags_NoBackground);
        // The width left of the scrollbar, shown when more than six games scroll.
        const ImVec2 cell(std::floor((ImGui::GetContentRegionAvail().x - gap * float(columns - 1)) / float(columns)),
            std::floor((gridH - gap * float(rows - 1)) / float(rows)));
        const ImVec2 cardSize(cell.x, std::max(cell.y - ui::ink::Offset, ui::GameCardBandHeight() + ui::height::Large));
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        std::vector<LauncherGameEntry> games = LauncherGameCatalog(m_config);
        if (bare)
            std::stable_partition(games.begin(), games.end(),
                [last = FirstEdition(m_profiles.Active().lastGame)](
                    const LauncherGameEntry& entry) { return last == FirstEdition(entry.id); });
        int i = 0;
        for (const LauncherGameEntry& entry : games)
        {
            if (!entry.enabled || FindGame(entry.id) == nullptr)
                continue;
            const ImVec2 at(
                start.x + float(i % columns) * (cell.x + gap), start.y + float(i / columns) * (cell.y + gap));
            i++;
            ImGui::PushID(entry.id);
            const ui::GameCardState state = ui::GameCardButton("##card", at, cardSize);
            if (state.pressed && !m_uninstalled)
            {
                if (std::string_view(entry.id) != m_s->game.id)
                    SelectGame(*FindGame(entry.id));
                GoTo(Page::Play);
            }
            if (std::string_view(entry.id) == m_s->game.id)
                TakeFocus(FocusTo::Page);
            record(std::string("phone:") + entry.id);
            if (m_testPhone)
                m_drawn[std::string("phone-right:") + entry.id] = fmt::format("{},0", at.x + cardSize.x);
            ImGui::PopID();
            const SlotLine line = GameLine(SlotFor(*FindGame(entry.id)));
            ui::GameCardOptions card = GameCardOf(entry, line);
            card.logo = [&](ImVec2 logoAt, ImVec2 logoSize) { DrawGameMark(draw, entry, logoAt, logoSize); };
            ui::DrawGameCard(at, cardSize, state, card);
        }
        if (m_testPhone) // where the cards must end: the scrollbar's left edge, or the grid's
            m_drawn["phone-scrollbar"] =
                fmt::format("{},0", ImGui::GetWindowPos().x + ImGui::GetWindowWidth() -
                                        (ImGui::GetScrollMaxY() > 0 ? ImGui::GetStyle().ScrollbarSize : 0));
        ImGui::EndChild();

        if (tasksH > 0)
        {
            ImGui::SetCursorScreenPos(ImVec2(origin.x, footerTop - tasksH));
            DrawPhoneTasks(tasks, results, width);
            record("phone-tasks");
        }

        if (!bare)
        {
            ui::ButtonOptions settings, collection;
            settings.size = collection.size = ui::Size::Large; // a thumb's size
            settings.icon = ui::Icon::Gear;
            collection.icon = ui::Icon::Chest;
            ImGui::SetCursorScreenPos(ImVec2(origin.x, footerTop));
            if (ui::Button(Tr("Settings"), settings))
                GoTo(Page::Settings);
            record("phone-settings");
            const float collectionX = origin.x + width - ui::ButtonWidth(Tr("Collection"), collection);
            if (working && wide)
            {
                const float left = origin.x + ui::ButtonWidth(Tr("Settings"), settings) + ui::space::M;
                ImGui::SetCursorScreenPos(ImVec2(left, footerTop));
                DrawPhoneTasks(tasks, results, collectionX - ui::space::M - left);
                record("phone-tasks");
            }
            ImGui::SetCursorScreenPos(ImVec2(collectionX, footerTop));
            if (ui::Button(Tr("Collection"), collection))
                GoTo(Page::Collection);
            record("phone-collection");
        }

        if (legendH > 0)
        {
            // Over the page's padding, edge to edge, as on the desktop's Home.
            const ImVec2 window = ImGui::GetWindowPos();
            ImGui::PushClipRect(window, ImVec2(window.x + ImGui::GetWindowWidth(), display.y), false);
            ImGui::SetCursorScreenPos(ImVec2(window.x, display.y - legendH));
            ui::PageLegend(Tr("Back"), ImGui::GetWindowWidth(), true);
            ImGui::PopClipRect();
        }
    }

    // Over every page but Home, in the sidebar's grey: Back, as B / Escape (a game's settings to its page, a page to Home).
    void App::DrawCompactBar()
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0, m_bannerH));
        ImGui::SetNextWindowSize(ImVec2(display.x, CompactBarH));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Rgb(Sidebar));
        ImGui::PushStyleVar(
            ImGuiStyleVar_WindowPadding, ImVec2(ui::space::S, std::round((CompactBarH - ui::height::Normal) / 2)));
        ImGui::Begin("##compactbar", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoScrollWithMouse);
        ui::ButtonOptions back;
        back.kind = ui::ButtonKind::Ghost;
        back.icon = ui::Icon::ChevronLeft;
        if (ui::Button(Tr("Back"), back))
            Back();
        if (m_testPhone)
        {
            const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
            m_drawn["compact-back"] = fmt::format("{},{}", (min.x + max.x) / 2, (min.y + max.y) / 2);
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    // A phone's window (ARKEYAN_LAUNCHER_TEST_PHONE), with the pad's glyphs: Home in portrait, a game opened by a tap,
    // Back, the game under it opened with the pad, B, Settings by a tap, Android's Back; then landscape: three columns, the game beside, Back,
    // Collection, an SD card chosen for the games; then the desktop's size with its sidebar. With RECOMPLAUNCHER=1, the bare
    // flow instead. Shots "phone-<step>-<name>".
    void App::TestPhoneScript(uint64_t now)
    {
        ImGuiIO& io = ImGui::GetIO();
        auto expect = [&](bool ok, const std::string& what) {
            if (!ok)
            {
                fprintf(stderr, "FAIL phone step %d: %s\n", m_testStep, what.c_str());
                m_testFailures++;
            }
        };
        auto resize = [&](int w, int h) {
            m_testUiScale = m_uiScale = 1;
            SDL_SetWindowMinimumSize(m_window, 0, 0); // a phone's window is under the desktop's minimum
            SDL_SetWindowSize(m_window, w, h);
            m_drawn.clear();
        };
        auto at = [&](const std::string& key) {
            ImVec2 p(-1, -1);
            if (auto it = m_drawn.find(key); it != m_drawn.end())
                std::sscanf(it->second.c_str(), "%f,%f", &p.x, &p.y);
            return p;
        };
        auto tap = [&](const std::string& key) {
            const ImVec2 p = at(key);
            expect(p.x >= 0 && p.x < io.DisplaySize.x && p.y >= 0 && p.y < io.DisplaySize.y, "on screen: " + key);
            io.AddMousePosEvent(p.x, p.y);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        };
        auto press = [&](ImGuiKey key) {
            io.AddKeyEvent(key, true);
            io.AddKeyEvent(key, false);
        };
        auto shoot = [&](const char* name) {
            m_testShot = fmt::format("phone-{:02}-{}", m_testStep, name);
            m_testAt = now + 800;
        };
        std::vector<std::string> games; // the grid's order
        for (const LauncherGameEntry& entry : LauncherGameCatalog(m_config))
            if (entry.enabled && FindGame(entry.id) != nullptr)
                games.push_back(entry.id);
        if (games.size() < 4)
        {
            expect(false, "four games or more");
            m_running = false;
            return;
        }
        if (ManagedByRecompLauncher()) // the bare flow: a big screen first, then the phone's
        {
            const std::string last = games[2];
            auto none = [&](const char* when) {
                for (const char* key : { "phone-settings", "phone-collection", "phone-tasks" })
                    expect(m_drawn.count(key) == 0, std::string(key) + " hidden " + when);
            };
            switch (m_testStep)
            {
            case 0:
                m_testPadInput = true;
                RememberProfileGame(last);
                NoSidebar = false; // the whole launcher, open on its settings when RecompLauncher's Play comes
                m_page = Page::Settings;
                resize(int(WindowW), int(WindowH));
                shoot("bare-home");
                break;
            case 1:
                expect(m_page == Page::Home && m_drawn.count("phone:" + last) != 0, "the games, whatever was open");
                expect(std::ranges::none_of(m_drawn, [](const auto& kv) { return kv.first.starts_with("sidebar:"); }),
                    "no sidebar on a big screen");
                none("on a big screen");
                expect(at("phone:" + last).y <= at("phone:" + games[0]).y &&
                           at("phone:" + last).x < at("phone:" + games[0]).x,
                    "the game played last comes first");
                resize(1106, 497);
                shoot("bare-landscape");
                break;
            case 2:
                none("on a phone");
                tap("phone:" + last);
                shoot("bare-game");
                break;
            case 3:
                expect(m_page == Page::Play && m_s->game.id == last, "a tap opens the game's page");
                expect(m_testGearAt.x < 0, "no settings button: the game has its own menu");
                press(ImGuiKey_GamepadFaceUp);
                shoot("bare-no-settings");
                break;
            case 4:
                expect(m_page == Page::Play, "Y opens nothing there");
                SelectGame(*FindGame("battlegrounds"));
                shoot("bare-phone-game");
                break;
            case 5:
                expect(m_testGearAt.x > 0, "a phone game has its settings button");
                press(ImGuiKey_GamepadFaceUp);
                shoot("bare-settings");
                break;
            case 6:
                expect(m_page == Page::GameSettings, "Y opens its settings");
                tap("compact-back");
                shoot("bare-settings-back");
                break;
            case 7:
                expect(m_page == Page::Play, "Back to its page");
                for (size_t i = 0; i < games.size() + 2; i++)
                    StepMainPage(1);
                expect(m_page == Page::Play, "RB stops at the last game");
                m_running = false;
                break;
            default: break;
            }
            return;
        }
        const bool sidebar = std::any_of(
            m_drawn.begin(), m_drawn.end(), [](const auto& kv) { return kv.first.rfind("sidebar:", 0) == 0; });
        const bool grid = m_drawn.count("phone:" + games[0]) != 0;
        auto clear = [&] { // no card under the grid's scrollbar
            for (const std::string& id : games)
                expect(at("phone-right:" + id).x <= at("phone-scrollbar").x, "the scrollbar is clear of " + id);
        };
        const std::string shown = m_s->game.id;
        switch (m_testStep)
        {
        case 0:
            m_testPadInput = true; // the pad's glyphs and its legend, as on a handheld
            resize(480, 854);
            m_page = Page::Home;
            shoot("portrait-home");
            break;
        case 1:
            expect(!sidebar && grid, "the grid, no sidebar, on a phone");
            clear();
            expect(at("phone:" + games[0]).y == at("phone:" + games[1]).y &&
                       at("phone:" + games[2]).y > at("phone:" + games[0]).y,
                "two columns in portrait");
            expect(
                at("phone-settings").x < at("phone-collection").x && at("phone-settings").y > at("phone:" + games[0]).y,
                "Settings bottom left, Collection bottom right");
            tap("phone:" + games[1]);
            shoot("portrait-tap-game");
            break;
        case 2:
            expect(m_page == Page::Play && shown == games[1], "a tap opens the game's page");
            tap("compact-back");
            shoot("portrait-back");
            break;
        case 3:
            expect(m_page == Page::Home, "Back goes Home");
            press(ImGuiKey_GamepadDpadDown);
            press(ImGuiKey_GamepadFaceDown);
            shoot("portrait-pad-game");
            break;
        case 4:
            expect(m_page == Page::Play && shown == games[3], "the pad: down, A opens the game under the shown one");
            press(ImGuiKey_GamepadFaceRight);
            shoot("portrait-pad-back");
            break;
        case 5:
            expect(m_page == Page::Home, "B goes Home");
            tap("phone-settings");
            shoot("portrait-settings");
            break;
        case 6:
            expect(m_page == Page::Settings, "a tap on Settings opens it");
            for (const bool down : { true, false }) // Android's Back, the button or the gesture
            {
                SDL_Event back{};
                back.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                back.key.key = SDLK_AC_BACK;
                back.key.scancode = SDL_SCANCODE_AC_BACK;
                back.key.down = down;
                back.key.windowID = SDL_GetWindowID(m_window);
                SDL_PushEvent(&back);
            }
            shoot("portrait-system-back");
            break;
        case 7:
            expect(m_page == Page::Home, "Android's Back goes Home");
            resize(1106, 497); // a 2400 x 1080 phone in landscape
            m_page = Page::Home;
            shoot("landscape-home");
            break;
        case 8:
            expect(!sidebar && grid, "the grid, no sidebar, in landscape");
            clear();
            expect(at("phone:" + games[0]).y == at("phone:" + games[2]).y &&
                       at("phone:" + games[3]).y > at("phone:" + games[0]).y,
                "three columns in landscape");
            tap("phone:" + games[5]); // beside the shown game (the grid keeps its row in view); a name on two lines
            shoot("landscape-game");
            break;
        case 9:
            expect(m_page == Page::Play && shown == games[5], "a tap opens the game's page");
            expect(at("play-title").y >= 0, "the game's name under the Back bar");
            tap("compact-back");
            shoot("landscape-back");
            break;
        case 10:
            expect(m_page == Page::Home, "Back goes Home");
            tap("phone-collection");
            shoot("landscape-collection");
            break;
        case 11:
            expect(m_page == Page::Collection, "a tap on Collection opens it");
            GoTo(Page::Settings);
            m_tab = SettingsTab::General;
            m_gamesVolumesOpen = true;
            shoot("landscape-volumes");
            break;
        case 12:
            tap("volume:SD card");
            shoot("landscape-volume-chosen");
            break;
        case 13:
            expect(!m_gamesVolumesOpen && ChosenGamesFolder(m_config).filename() == "Arkeyan",
                "a tap on the SD card makes it the games folder");
            m_gamesVolumesOpen = true;
            press(ImGuiKey_GamepadDpadUp); // from Cancel to the card, then to the device
            press(ImGuiKey_GamepadDpadUp);
            shoot("landscape-volume-pad");
            break;
        case 14:
            press(ImGuiKey_GamepadFaceRight);
            resize(int(WindowW), int(WindowH));
            m_page = Page::Home;
            shoot("desktop-home");
            break;
        default:
            expect(sidebar && !grid, "the desktop keeps its sidebar");
            m_running = false;
            break;
        }
    }
}
