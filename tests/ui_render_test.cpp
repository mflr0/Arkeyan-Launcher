// Synthetic UI checks: requirement labels fit in every language; icon glyphs use the framebuffer's pixel density.
#include "launcher/i18n.h"
#include "launcher/game_names.h"
#include "launcher/ui/collection_page.h"
#include "launcher/ui/components/buttons.h"
#include "launcher/ui/components/cards.h"
#include "launcher/ui/components/feedback.h"
#include "launcher/ui/components/inputs.h"
#include "launcher/ui/components/layout.h"
#include "launcher/ui/launcher_ui.h"
#include "launcher/ui/theme/launcher_theme.h"
#include "launcher/ui/components/lucide.h"
#include "shared/embedded_fonts.h"
#include <SDL3/SDL.h>
#include <imgui_impl_sdlrenderer3.h>
#include <stb_image_write.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

int UiRenderChecks(const std::filesystem::path& scratch)
{
    int failures = 0;
    auto expect = [&](bool ok, const char* what) {
        if (!ok)
        {
            fprintf(stderr, "FAIL UI rendering: %s\n", what);
            ++failures;
        }
    };
    std::filesystem::create_directories(scratch);
    SDL_Surface* surface = SDL_CreateSurface(1024, 256, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer* renderer = surface != nullptr ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    expect(renderer != nullptr, "software renderer created");
    if (renderer == nullptr)
    {
        SDL_DestroySurface(surface);
        return failures;
    }
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(512, 128);
    const ui::Fonts savedFonts = ui::Ctx().fonts;
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    config.OversampleH = config.OversampleV = 1;
    config.PixelSnapH = true;
    ImFont* text = io.Fonts->AddFontFromMemoryTTF(
        const_cast<unsigned char*>(g_embeddedOutfit), int(g_embeddedOutfitSize), ui::type::Body, &config);
    ImFont* icons = io.Fonts->AddFontFromMemoryTTF(
        const_cast<unsigned char*>(g_embeddedLucide), int(g_embeddedLucideSize), ui::icon::Normal, &config);
    ui::Ctx().fonts = { text, text, text, text, icons };
    ImGui_ImplSDLRenderer3_Init(renderer);
    const std::string language = i18n::Current();
    const auto& catalogue = collection::Catalogue::Get();
    // Reuse the font across density changes, including a return from 2x to 1x.
    int frame = 0;
    float segmentLeft[2] = {}; // the chosen segment's left edge, before and just after a new choice
    for (float density : { 1.0f, 1.5f, 2.0f, 1.0f })
    {
        io.DisplayFramebufferScale = ImVec2(density, density);
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("UI rendering", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        if (frame == 0) // hover and press ease towards their target; at once with reduced motion
        {
            const bool saved = ui::Ctx().reduceMotion;
            ui::Ctx().reduceMotion = false;
            const float first = ui::Ease(42, 0.0f), a = ui::Ease(42, 1.0f), b = ui::Ease(42, 1.0f);
            expect(first == 0 && a > 0 && a < b && b < 1, "a hover eases in over several frames");
            expect(ui::Ctx().animating, "an easing value asks for the next frame");
            ui::Ctx().reduceMotion = true;
            expect(ui::Ease(42, 0.0f) == 0 && ui::Ease(42, 1.0f) == 1, "reduced motion: no easing");
            ui::Ctx().reduceMotion = false;
            ui::Ease(43, 0.0f);
            expect(ui::Ease(43, 1.0f, ui::motion::Normal) < a, "a longer motion eases more slowly");
            // A curve, not a line: slow out of the start, half way at half the time.
            const float delta = io.DeltaTime;
            ui::Ease(44, 0.0f);
            io.DeltaTime = ui::motion::Normal / 4000.0f;
            const float quarter = ui::Ease(44, 1.0f, ui::motion::Normal);
            io.DeltaTime = ui::motion::Normal / 4000.0f;
            const float half = ui::Ease(44, 1.0f, ui::motion::Normal);
            io.DeltaTime = delta;
            expect(quarter > 0 && quarter < 0.25f, "an eased value starts slowly");
            expect(std::abs(half - 0.5f) < 0.001f, "an eased value is half way at half its time");
            ui::Ctx().reduceMotion = saved;
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (frame <= 1) // 30 then 60: the chosen segment's highlight slides over, it does not jump
        {
            static const char* const Fps[] = { "30", "60" };
            int chosen = frame;
            const bool saved = ui::Ctx().reduceMotion;
            ui::Ctx().reduceMotion = false;
            const int first = draw->VtxBuffer.Size;
            ImGui::SetCursorScreenPos(ImVec2(8, 90));
            ui::Segmented("##fps", Fps, &chosen, 120);
            ui::Ctx().reduceMotion = saved;
            segmentLeft[frame] = 1e9f;
            for (int v = first; v < draw->VtxBuffer.Size; v++)
                if (draw->VtxBuffer[v].col == ui::Col(ui::Ctx().accent))
                    segmentLeft[frame] = std::min(segmentLeft[frame], draw->VtxBuffer[v].pos.x);
            if (frame == 1)
                expect(segmentLeft[1] > segmentLeft[0] && segmentLeft[1] < segmentLeft[0] + 30,
                    "a segmented choice's highlight slides to the new choice");
        }
        const ImFont* current = ImGui::GetFont();
        const float currentSize = ImGui::GetFontSize();
        int row = 0;
        for (float size : { ui::icon::Small, ui::icon::Normal, ui::icon::Large })
        {
            int column = 0;
            for (ui::Icon icon : { ui::Icon::Search, ui::Icon::Gear, ui::Icon::Folder, ui::Icon::Plus, ui::Icon::Check,
                     ui::Icon::Cross })
            {
                ui::DrawIcon(draw, icon, ImVec2(32.0f + column * 64, 24.0f + row * 40), size, IM_COL32_WHITE);
                ++column;
            }
            ImFontBaked* baked = icons->GetFontBaked(size);
            expect(baked->RasterizerDensity == density, "icons rasterized at the current display density");
            const ImFontGlyph* glyph = baked->FindGlyph(ui::lucide::Search);
            expect(glyph != nullptr && glyph->Visible, "icon glyph exists");
            if (glyph != nullptr)
            {
                const float pixels = (glyph->V1 - glyph->V0) * baked->OwnerFont->OwnerAtlas->TexData->Height;
                expect(pixels >= size * density / 2, "glyph bitmap has enough physical pixels");
            }
            expect(ImGui::GetFont() == current && ImGui::GetFontSize() == currentSize,
                "drawing an icon preserves the surrounding text font");
            ++row;
        }
        // A small empty seat (SuperChargers' seven rows) keeps its plus at half the circle, as at full size.
        {
            const int first = draw->VtxBuffer.Size;
            const float seat = 24;
            ui::DrawEmptySeat(draw, ImVec2(400, 40), seat);
            float top = 1e9f, bottom = -1e9f;
            for (int v = first; v < draw->VtxBuffer.Size; v++)
                if (draw->VtxBuffer[v].col == ui::Col(ui::color::Ink))
                {
                    top = std::min(top, draw->VtxBuffer[v].pos.y);
                    bottom = std::max(bottom, draw->VtxBuffer[v].pos.y);
                }
            expect(bottom > top && bottom - top <= seat / 2 + 1, "an empty seat's plus scales with its circle");
        }
        for (const auto& lang : i18n::Languages())
        {
            i18n::SetLanguage(lang.code);
            const float room = launcher_ui::AddToyMinCell() - 2 * ui::space::XS;
            ui::PushText(ui::TextStyle::Caption);
            for (const auto& game : catalogue.Games())
            {
                bool found = false;
                for (const auto& toy : catalogue.Toys())
                {
                    if (toy.game != game.id)
                        continue;
                    found = true;
                    const std::string label = launcher_ui::AddToyRequirement(toy);
                    expect(label == i18n::Tf("needs {}", GameName(game.id, GameNameForm::Short)),
                        "every game's figures and categories keep the requirement wording");
                    expect(
                        ImGui::CalcTextSize(label.c_str()).x <= room, "the full translated requirement fits the card");
                }
                // A game that only reads other games' toys (SuperChargers Racing, Battlegrounds) has none of its own.
                expect(found || !game.acceptsGames.empty() || !game.accepts.empty(),
                    "each catalogue game has figures checked");
            }
            ui::PopText();
        }
        i18n::SetLanguage(language);
        ImGui::End();
        ImGui::Render();
        SDL_SetRenderScale(renderer, density, density);
        SDL_SetRenderDrawColor(renderer, 28, 28, 33, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        const std::string name = "icons-" + std::to_string(frame++) + ".png";
        expect(stbi_write_png((scratch / name).string().c_str(), int(512 * density), int(128 * density), 4,
                   surface->pixels, surface->pitch) != 0,
            "icon screenshot written");
    }
    // The tab bar at the smallest window, with a pad: the caps name the buttons that change tab, and the row fits in every
    // language, the right cap included.
    {
        constexpr float ColumnW = 672; // a settings page's content at 1024 wide, beside the sidebar and the scrollbar
        const ui::Glyphs savedGlyphs = ui::Ctx().glyphs;
        io.DisplayFramebufferScale = ImVec2(1, 1);
        io.DisplaySize = ImVec2(1024, 256);
        auto drawTabs = [&](std::span<const char* const> labels, ui::Glyphs glyphs, auto&& check) {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui::NewFrame();
            ui::Ctx().glyphs = glyphs;
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(ColumnW, 128));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::Begin("Tabs", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const int first = draw->VtxBuffer.Size;
            int current = 0;
            ui::Tabs("##testtabs", labels, &current);
            check(draw, first);
            ImGui::End();
            ImGui::PopStyleVar();
            ImGui::Render();
        };
        const char* const plain[] = { "One", "Six" }; // no B and no T: those glyphs come from the caps alone
        drawTabs(plain, ui::Glyphs::Xbox, [&](ImDrawList* draw, int first) {
            ImFontBaked* baked = text->GetFontBaked(ui::type::Caption);
            auto count = [&](ImWchar c) {
                const ImFontGlyph* glyph = baked->FindGlyph(c);
                int found = 0;
                for (int v = first; v < draw->VtxBuffer.Size; v++)
                    found += draw->VtxBuffer[v].uv.x == glyph->U0 && draw->VtxBuffer[v].uv.y == glyph->V0;
                return found;
            };
            expect(count('T') == 2 && count('B') == 0, "the tab caps name LT and RT, the buttons that change tab");
        });
        const char* const game[] = { "Picture", "Controls", "Sound and language", "Manage" };
        const char* const launcher[] = { "General", "Controls", "Portal", "Help" };
        for (const auto& lang : i18n::Languages())
        {
            i18n::SetLanguage(lang.code);
            for (std::span<const char* const> source :
                { std::span<const char* const>(game), std::span<const char* const>(launcher) })
            {
                std::vector<const char*> labels;
                for (const char* label : source)
                    labels.push_back(i18n::Tr(label));
                for (ui::Glyphs glyphs : { ui::Glyphs::Xbox, ui::Glyphs::PlayStation, ui::Glyphs::Nintendo })
                    drawTabs(labels, glyphs, [&](ImDrawList* draw, int first) {
                        float right = 0;
                        for (int v = first; v < draw->VtxBuffer.Size; v++)
                            right = std::max(right, draw->VtxBuffer[v].pos.x);
                        if (right > ColumnW)
                            fprintf(stderr, "tabs %s (%d labels): %.0f of %.0f points\n", lang.code.c_str(),
                                int(labels.size()), right, ColumnW);
                        expect(right <= ColumnW, "the tabs and both caps fit the smallest window");
                    });
            }
        }
        i18n::SetLanguage(language);
        // A game's pages wear its colour: the tab's line, the step in progress and the bar.
        const unsigned savedAccent = ui::Ctx().accent;
        constexpr unsigned GameColour = 0x12B456;
        ui::Ctx().accent = GameColour;
        auto coloured = [&](ImDrawList* draw, int first) {
            for (int v = first; v < draw->VtxBuffer.Size; v++)
                if (draw->VtxBuffer[v].col == ui::Col(GameColour))
                    return true;
            return false;
        };
        drawTabs(plain, ui::Glyphs::Keyboard, [&](ImDrawList* draw, int first) {
            expect(coloured(draw, first), "the selected tab's line wears the game's colour");
            int from = draw->VtxBuffer.Size;
            ui::GuideStep(1, "One", "Six", 300, true);
            expect(coloured(draw, from), "the step in progress wears the game's colour");
            from = draw->VtxBuffer.Size;
            ui::ProgressBar(0.5f, 300, false);
            expect(coloured(draw, from), "a progress bar wears the game's colour");
            from = draw->VtxBuffer.Size;
            int choice = 1;
            ui::Segmented("##testsegmented", plain, &choice);
            expect(coloured(draw, from), "a two-choice button's chosen side wears the game's colour");
        });
        // A sidebar row's install bar spans the text's column, not the logo's: across the whole row it looked too long.
        drawTabs(plain, ui::Glyphs::Keyboard, [&](ImDrawList* draw, int) {
            ui::ListRowOptions row;
            row.subtitle = "Six";
            row.leadWidth = LauncherTheme::GameLogoW;
            row.width = LauncherTheme::SidebarW - 2 * ui::space::S;
            row.progress = 1;
            row.progressColor = GameColour;
            const float left = ImGui::GetCursorScreenPos().x;
            const int from = draw->VtxBuffer.Size;
            ui::ListRow("One", row);
            float barLeft = 1e9f, barRight = -1e9f;
            for (int v = from; v < draw->VtxBuffer.Size; v++)
                if (draw->VtxBuffer[v].col == ui::Col(GameColour))
                {
                    barLeft = std::min(barLeft, draw->VtxBuffer[v].pos.x);
                    barRight = std::max(barRight, draw->VtxBuffer[v].pos.x);
                }
            expect(barLeft < barRight && barLeft >= left + ui::space::S + row.leadWidth + ui::space::S &&
                       barRight <= left + row.width - ui::space::S,
                "a list row's install bar spans the text's column");
        });
        ui::Ctx().accent = savedAccent;
        // The one fold: what it holds shows only open, lined up under the title; a summary or an action keeps the row's height.
        drawTabs(plain, ui::Glyphs::Keyboard, [&](ImDrawList*, int) {
            bool closed = false, opened = true;
            const float left = ImGui::GetCursorScreenPos().x;
            float at = ImGui::GetCursorScreenPos().y;
            expect(!ui::BeginDisclosure("##closed", "One", &closed), "a closed disclosure draws nothing under it");
            const float bare = ImGui::GetCursorScreenPos().y - at;
            ui::DisclosureOptions full;
            full.summary = "Six";
            full.action = "One";
            at = ImGui::GetCursorScreenPos().y;
            expect(!ui::BeginDisclosure("##full", "One", &closed, full), "a closed row with an action stays closed");
            expect(ImGui::GetCursorScreenPos().y - at == bare, "every disclosure row is as tall");
            if (ui::BeginDisclosure("##open", "One", &opened))
            {
                expect(ImGui::GetCursorScreenPos().x == left, "what is unfolded lines up under the title");
                ui::EndDisclosure();
            }
            else
                expect(false, "an open disclosure draws what is under it");
        });
        // A hold button is its words alone: the same timer on four buttons in a row said nothing and read as one action.
        drawTabs(plain, ui::Glyphs::Keyboard, [&](ImDrawList*, int) {
            ui::ButtonOptions hold;
            hold.hold = true;
            expect(ui::ButtonWidth("One", hold) == ui::ButtonWidth("One", {}), "a hold button has no icon of its own");
        });
        // The sidebar's tiles are their games' colours; their initials, and each game's ink on its main action, read.
        for (const LauncherGameEntry& entry : LauncherGameCatalog({}))
        {
            if (!entry.enabled)
                continue;
            const LauncherTheme::GameStyle& style = LauncherTheme::StyleOf(entry.id);
            expect(entry.accent == style.fill, "a game's tile has the game's colour");
            expect(ui::Contrast(entry.accent, ui::InkOn(entry.accent, LauncherTheme::BadgeInk)) >= 4.5f,
                "a tile's initials read on its colour");
            expect(ui::Contrast(style.fill, style.ink) >= 5.0f, "a game's ink reads on its colour (5:1)");
            for (const unsigned accent : { style.fill, ui::Mix(style.fill, 0xFFFFFF, 0.5f) }) // its page's, lightened
                expect(ui::Contrast(ui::OnGroove(accent, false), ui::color::Ink) >= 3.5f &&
                           ui::Contrast(ui::OnGroove(accent, true), ui::color::Ink) >= 3.0f,
                    "a toggle's light knob stands out on the game's colour, under the pointer too");
            for (const unsigned accent : { style.fill, ui::Mix(style.fill, 0xFFFFFF, 0.5f) })
                for (const float lift : { 0.0f, 0.12f, -0.15f }) // a chosen segment, under the pointer, pressed
                {
                    const unsigned fill = ui::Lift(accent, lift);
                    expect(ui::Contrast(fill, ui::BestInk(fill)) >= 4.5f,
                        "a two-choice button's label reads on the game's colour");
                }
        }
        expect(ui::Contrast(ui::OnGroove(LauncherTheme::Accent, true), ui::color::Ink) >= 3.0f,
            "a toggle's light knob stands out on the launcher's blue");
        // Home's heights: the hero keeps its least height before the strips do (1024x680, two rows, an update's banner,
        // a wrapped footer left 202 points), and takes no more than its greatest.
        for (const float flexible : { 100.0f, 202.0f, 330.0f, 600.0f })
        {
            const ui::HomeHeights split = ui::SplitHome(flexible, 2, 78);
            expect(split.hero >= ui::HeroCardMinHeight() && split.hero <= ui::HeroCardMaxHeight,
                "Home's hero stays between its least and greatest height");
            expect(split.strip >= 0 && split.strip <= 78, "Home's strips stay between none and half a card");
            expect(flexible < ui::HeroCardMinHeight() || split.hero + 2 * split.strip <= flexible,
                "Home's hero and strips fit the room they share");
        }
        expect(ui::SplitHome(600, 2, 78).strip == 78 && ui::SplitHome(600, 2, 78).hero == ui::HeroCardMaxHeight,
            "with room, Home's strips are half a card and its hero its greatest");
        // Home's hero, at 1x and on a scaled display: its shade grows lighter to the right with no light line where its
        // two parts meet (their smoothed edges did); the disc's logo goes on the right, past the action, when the action
        // fits under the words, and in the name's place, clear of the action, when the card is at its least.
        for (const float density : { 1.0f, 1.25f })
        {
            io.DisplayFramebufferScale = ImVec2(density, density);
            io.DisplaySize = ImVec2(1024 / density, 256 / density);
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(io.DisplaySize);
            ImGui::Begin("Hero", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            const ImVec2 at(8, 8), size(640, 180), action(240, ui::height::Main);
            ui::HeroCardOptions hero;
            hero.heading = "One";
            hero.series = "Six";
            hero.name = "One";
            hero.logoAspect = 2;
            ImVec2 logoAt(-1, -1), logoSize;
            hero.logo = [&](ImVec2 where, ImVec2 box) {
                logoAt = where;
                logoSize = box;
                ImGui::GetWindowDrawList()->AddRect(
                    where, ImVec2(where.x + box.x, where.y + box.y), ui::Col(GameColour));
            };
            const ImVec2 least =
                ui::HeroCard(ImVec2(at.x, 1000), ImVec2(size.x, ui::HeroCardMinHeight()), action, hero); // out of sight
            expect(logoAt.x > at.x && logoAt.x + logoSize.x < least.x && logoAt.y > 1000 && logoSize.y > 28 &&
                       logoAt.y + logoSize.y < 1000 + ui::HeroCardMinHeight(),
                "a hero at its least shows the logo at its action's left");
            const ImVec2 actionAt = ui::HeroCard(at, size, action, hero);
            expect(logoAt.x >= actionAt.x + action.x, "the hero's logo is on the right, past its action");
            // Home's figure button: over the action's right end, clear of it; at its left when the action is at the right.
            ImVec2 asideAt(-1, -1);
            hero.asideSide = ui::height::Normal;
            hero.aside = [&](ImVec2 where, float) { asideAt = where; };
            const ImVec2 under = ui::HeroCard(ImVec2(at.x, 1000), size, action, hero);
            expect(asideAt.x + hero.asideSide == under.x + action.x && asideAt.y + hero.asideSide <= under.y,
                "the figure button is over the action's right end");
            const ImVec2 beside =
                ui::HeroCard(ImVec2(at.x, 1000), ImVec2(size.x, ui::HeroCardMinHeight()), action, hero);
            expect(asideAt.x + hero.asideSide < beside.x && asideAt.y >= beside.y &&
                       asideAt.y + hero.asideSide <= beside.y + action.y,
                "the figure button is at the action's left when the action is at the right");
            hero.aside = nullptr;
            ImGui::End();
            ImGui::Render();
            SDL_SetRenderScale(renderer, density, density);
            SDL_SetRenderDrawColor(renderer, 28, 28, 33, 255);
            SDL_RenderClear(renderer);
            ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
            SDL_RenderPresent(renderer);
            const int y = int((at.y + size.y / 2) * density), seam = int((at.x + size.x * 0.32f) * density);
            int last = -1;
            bool steady = true;
            for (int x = seam - 6; x <= seam + 6; x++)
            {
                const Uint8* pixel = static_cast<const Uint8*>(surface->pixels) + y * surface->pitch + x * 4;
                const int light = pixel[0] + pixel[1] + pixel[2];
                steady = steady && light + 2 >= last;
                last = light;
            }
            expect(steady, "the hero's shade has no line where its two parts meet");
            stbi_write_png((scratch / ("hero-" + std::to_string(int(density * 100)) + ".png")).string().c_str(), 1024,
                256, 4, surface->pixels, surface->pitch);
        }
        io.DisplayFramebufferScale = ImVec2(1, 1);
        io.DisplaySize = ImVec2(1024, 256);
        // A game's card: risen under the pointer, the game's colour inside its ink line; at rest, its ink alone. And the
        // Online button's globe, drawn (the icon font has none).
        drawTabs(plain, ui::Glyphs::Keyboard, [&](ImDrawList* draw, int) {
            ui::GameCardOptions card;
            card.art = ImGui::GetIO().Fonts->TexRef; // any picture: without one the strip is the game's colour
            card.artSize = ImVec2(64, 64);
            card.fill = GameColour;
            card.name = "One";
            card.state = "Six";
            int from = draw->VtxBuffer.Size;
            ui::DrawGameCard(ImVec2(8, 8), ImVec2(200, 100), {}, card);
            expect(!coloured(draw, from), "a game's card at rest keeps its ink edge alone");
            from = draw->VtxBuffer.Size;
            ui::DrawGameCard(ImVec2(8, 8), ImVec2(200, 100), { .hovered = true, .rise = 1 }, card);
            expect(coloured(draw, from), "a game's card under the pointer wears its colour inside its ink");
            from = draw->VtxBuffer.Size;
            ui::DrawIcon(draw, ui::Icon::Globe, ImVec2(300, 40), ui::icon::Normal, ui::Col(GameColour));
            expect(coloured(draw, from), "the globe is drawn");
        });
        ui::Ctx().glyphs = savedGlyphs;
    }
    ui::Ctx().fonts = savedFonts;
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui::DestroyContext();
    ImGui::SetCurrentContext(previous);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    printf("UI rendering: all games, categories and languages; icons at 1x, 1.5x, 2x and back to 1x checked\n");
    return failures;
}
