#pragma once

// Home's big pieces: HeroCard (what to do next) and GameCard (a game, its art, its name and its state), both on the ink
// line (tokens.h, "ink").
#include "launcher/ui/components/buttons.h"
#include "launcher/ui/components/feedback.h"
#include <functional>

namespace ui
{
    // ---- HeroCard: the top of Home. Over the game's painting (else the night sky), shaded on its left: a heading, the
    // game's name (or its disc's logo, or a sentence), a line of detail, and room for the action under them, or at the
    // right when the card is too low for it there. The caller draws the action where HeroCard says. ----
    struct HeroCardOptions
    {
        ImTextureRef art; // the painting, cropped to the card (artSize: its pixels); none: the night sky
        ImVec2 artSize;
        float artDim = 0;
        const char* heading = ""; // Continue, Ready to play, Get started
        const char* series = nullptr; // a small word above the name ("Skylanders")
        const char* name = nullptr; // the game's name, in the display face; none: `sentence`
        const char* sentence = "";
        std::function<void(ImVec2 at, ImVec2 size)> logo; // the disc's logo, in place of the series and the name
        float logoAspect = 1; // its width over its height
        const char* detail = "";
        // A square `asideSide` across, drawn by the caller (Home's figure button): beside the words, over the action's
        // right end; at the action's left when the action is at the card's right.
        std::function<void(ImVec2 at, float side)> aside;
        float asideSide = 0;
    };
    inline constexpr float HeroCardMaxHeight = 248;
    float HeroCardMinHeight();
    // Draws the card; returns the action's top left for an action `action` big.
    ImVec2 HeroCard(ImVec2 at, ImVec2 size, ImVec2 action, const HeroCardOptions& options);
    // Its action's width: at most this share of the card's (and height::MainWidth).
    inline constexpr float HeroActionShare = 0.42f;

    // ---- Home's heights: `flexible` points shared between the hero and `rows` rows of game cards' painting strips. The
    // strips are `stripIdeal` high (half a card's width) while the hero keeps HeroCardMinHeight, lower past that; the
    // hero takes the rest, up to HeroCardMaxHeight. ----
    inline constexpr size_t GameCardColumns = 4; // Home's cards a row
    struct HomeHeights
    {
        float hero = 0, strip = 0;
    };
    HomeHeights SplitHome(float flexible, size_t rows, float stripIdeal);

    // ---- GameCard: GameCardButton is the item (act on it, or focus it, right after), DrawGameCard what is seen: the
    // game's painting in a strip (else its colour), its name and its state under it. Under the pointer it rises from
    // its ink. ----
    struct GameCardState
    {
        bool pressed = false;
        bool hovered = false;
        bool focused = false;
        float rise = 0; // under the pointer: eased 0 to 1
    };
    struct GameCardOptions
    {
        ImTextureRef art; // the painting, cropped to the strip (artSize: its pixels); none: `fill`
        ImVec2 artSize;
        float artDim = 0;
        unsigned fill = 0; // the game's colour
        std::function<void(ImVec2 at, ImVec2 size)> logo; // the disc's logo, on the painting
        const char* name = "";
        const char* state = "";
        Status status = Status::Neutral;
        Icon stateIcon = Icon::None;
    };
    float GameCardBandHeight(); // the name and the state, under the strip
    GameCardState GameCardButton(const char* id, ImVec2 at, ImVec2 size);
    void DrawGameCard(ImVec2 at, ImVec2 size, const GameCardState& state, const GameCardOptions& options);
}
