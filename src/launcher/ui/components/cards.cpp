// Home's big pieces (cards.h).
#include "launcher/ui/components/cards.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace ui
{
    namespace
    {
        constexpr float NameSize = 48; // the hero's game name, at most
        constexpr float NameMinSize = 28; // and at least, before the action moves to the right

        // A painting cropped to fill min..max, its centre kept.
        void Cover(ImDrawList* draw, ImTextureRef art, ImVec2 artSize, ImVec2 min, ImVec2 max, float rounding,
            ImDrawFlags flags, ImU32 tint)
        {
            const float w = max.x - min.x, h = max.y - min.y;
            const float scale = std::max(w / artSize.x, h / artSize.y), u = w / (artSize.x * scale),
                        v = h / (artSize.y * scale);
            draw->AddImageRounded(art, min, max, ImVec2((1 - u) / 2, (1 - v) / 2), ImVec2((1 + u) / 2, (1 + v) / 2),
                tint, rounding, flags);
        }

        // The hero's words without the height of the name, or of the logo shown instead (`logo`).
        float HeroWordsHeight(const HeroCardOptions& options, bool logo)
        {
            float h = type::Caption + space::XS;
            if (options.name != nullptr && !logo && options.series != nullptr)
                h += type::Body + space::XXS;
            if (options.detail != nullptr && options.detail[0] != 0)
                h += space::XS + type::Body;
            return h;
        }
    }

    float HeroCardMinHeight()
    {
        return std::max(
            2 * space::L + type::Caption + space::XS + type::Body + space::XXS + NameMinSize + space::XS + type::Body,
            2 * space::L + height::Main);
    }

    ImVec2 HeroCard(ImVec2 at, ImVec2 size, ImVec2 action, const HeroCardOptions& options)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 end(at.x + size.x, at.y + size.y);
        InkUnder(draw, at, end, radius::Card, ink::Offset);
        if (options.artSize.x > 0 && options.artSize.y > 0)
        {
            Cover(
                draw, options.art, options.artSize, at, end, radius::Card, ImDrawFlags_RoundCornersAll, Col(0xFFFFFF));
            draw->AddRectFilled(at, end, Col(color::Scrim, options.artDim), radius::Card);
        }
        else
            GradientRect(draw, at, end, Col(LauncherTheme::SkyTop), Col(LauncherTheme::SkyBottom), radius::Card);
        // The shade under the words: dark on the left, clear past the card's middle. Two pieces without smoothing: their
        // smoothed edges met in a light line (the outer edges are under the ink line).
        const float shadeMid = at.x + size.x * 0.32f, shadeEnd = at.x + size.x * 0.6f;
        const ImDrawListFlags smooth = draw->Flags;
        draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        GradientRect(draw, at, ImVec2(shadeMid, end.y), Col(color::Scrim, 0.92f), Col(color::Scrim, 0.78f),
            radius::Card, ImDrawFlags_RoundCornersLeft, true);
        GradientRect(draw, ImVec2(shadeMid, at.y), ImVec2(shadeEnd, end.y), Col(color::Scrim, 0.78f),
            Col(color::Scrim, 0), 0, 0, true);
        draw->Flags = smooth;

        // The action under the words when the card is tall enough for both, else at its right, centred.
        // The disc's logo on the painting's right when the action fits under the words, else in the name's place.
        // The aside (Home's figure button) beside the words, over the action's right end: their row is as high as both.
        const float inner = size.y - 2 * space::L, aside = options.aside ? options.asideSide : 0;
        const float rest = inner - space::M - action.y, beside = aside > 0 ? aside + space::S : 0;
        const bool logo = bool(options.logo);
        const float words = HeroWordsHeight(options, logo);
        const bool sentence = options.name == nullptr && !logo;
        const float least = logo ? 0 : sentence ? type::Body : NameMinSize;
        const bool under = rest - std::max(words + least, aside) >= 0;
        const float textW = std::max(1.0f, aside > 0 && under ? action.x - beside
                                           : logo && under    ? action.x + space::L
                                           : under            ? size.x - 2 * space::XL
                                                              : size.x - 2 * space::XL - action.x - space::L - beside);
        const float room = (under ? rest : inner) - words;
        float titleH = type::Body;
        if (logo)
            titleH = under ? 0 : std::min(size.y - 2 * space::M - words, textW / options.logoAspect);
        else if (!sentence)
            titleH =
                std::floor(std::min({ NameSize, room, FitSize(Ctx().fonts.title, NameSize, options.name, textW) }));
        const float blockH = words + titleH, rowH = under ? std::max(blockH, aside) : blockH;
        const float x = at.x + space::XL;
        const float top = std::round(at.y + (size.y - (under ? rowH + space::M + action.y : blockH)) / 2);
        float y = top + std::round((rowH - blockH) / 2);

        PushText(TextStyle::Caption, true);
        DrawText(draw, ImVec2(x, y), Col(color::InkSoft), Ellipsize(options.heading, textW).c_str());
        PopText();
        y += type::Caption + space::XS;
        if (logo && !under)
            options.logo(ImVec2(x, y), ImVec2(titleH * options.logoAspect, titleH));
        else if (logo)
        {
            const float left = x + action.x + space::XL;
            options.logo(ImVec2(left, at.y + space::L), ImVec2(std::max(0.0f, end.x - space::XL - left), inner));
        }
        else if (sentence)
        {
            ImGui::PushFont(Ctx().fonts.bold, FitSize(Ctx().fonts.bold, type::Body, options.sentence, textW));
            DrawText(draw, ImVec2(x, y), Col(color::Ink), options.sentence);
            ImGui::PopFont();
        }
        else
        {
            if (options.series != nullptr)
            {
                PushText(TextStyle::Body);
                DrawText(draw, ImVec2(x, y), Col(color::InkSoft), options.series);
                PopText();
                y += type::Body + space::XXS;
            }
            ImGui::PushFont(Ctx().fonts.title, titleH);
            DrawText(draw, ImVec2(x, y), Col(color::Ink), options.name);
            ImGui::PopFont();
        }
        y += titleH;
        if (options.detail != nullptr && options.detail[0] != 0)
        {
            y += space::XS;
            PushText(TextStyle::Body);
            DrawText(draw, ImVec2(x, y), Col(color::InkSoft), Ellipsize(options.detail, textW).c_str());
            PopText();
            y += type::Body;
        }
        InkEdge(draw, at, end, radius::Card);
        const ImVec2 actionAt = under
                                    ? ImVec2(x, top + rowH + space::M)
                                    : ImVec2(end.x - space::XL - action.x, std::round(at.y + (size.y - action.y) / 2));
        if (aside > 0)
            options.aside(under
                              ? ImVec2(x + action.x - aside, std::round(top + (rowH - aside) / 2))
                              : ImVec2(actionAt.x - space::S - aside, std::round(actionAt.y + (action.y - aside) / 2)),
                aside);
        return actionAt;
    }

    HomeHeights SplitHome(float flexible, size_t rows, float stripIdeal)
    {
        const float n = float(std::max<size_t>(rows, 1));
        const float hero = std::clamp(std::floor(flexible - n * stripIdeal), HeroCardMinHeight(), HeroCardMaxHeight);
        return { hero, std::clamp(std::floor((flexible - hero) / n), 0.0f, std::max(0.0f, stripIdeal)) };
    }

    float GameCardBandHeight() { return space::S + type::Body + space::XXS + icon::Small + space::S; }

    GameCardState GameCardButton(const char* id, ImVec2 at, ImVec2 size)
    {
        ImGui::SetCursorScreenPos(at);
        GameCardState state;
        state.pressed = Hit(id, size);
        state.hovered = ImGui::IsItemHovered();
        const State item = ItemState();
        state.focused = item.focused;
        state.rise = item.hover;
        if (state.hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return state;
    }

    void DrawGameCard(ImVec2 at, ImVec2 size, const GameCardState& state, const GameCardOptions& options)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        // Under the pointer it rises from its ink.
        const float lift = state.rise * (ink::Offset - ink::SmallOffset);
        const ImVec2 min(at.x, at.y - lift), max(at.x + size.x, at.y + size.y - lift);
        InkUnder(draw, min, max, radius::Card, ink::Offset + lift);
        draw->AddRectFilled(min, max, Col(color::Surface), radius::Card);
        const ImVec2 stripEnd(max.x, max.y - GameCardBandHeight());
        if (options.artSize.x > 0 && options.artSize.y > 0)
        {
            Cover(draw, options.art, options.artSize, min, stripEnd, radius::Card, ImDrawFlags_RoundCornersTop,
                Col(0xFFFFFF));
            draw->AddRectFilled(
                min, stripEnd, Col(color::Scrim, options.artDim), radius::Card, ImDrawFlags_RoundCornersTop);
        }
        else
            draw->AddRectFilled(min, stripEnd, Col(options.fill), radius::Card, ImDrawFlags_RoundCornersTop);
        draw->AddLine(ImVec2(min.x, stripEnd.y), stripEnd, Col(color::InkLine), stroke::Ink);
        // The disc's logo on its painting: 76 % of the card's width, the strip's height less S above and below.
        if (const float logoW = std::round(size.x * 0.76f), logoH = stripEnd.y - min.y - 2 * space::S;
            options.logo && logoH > 0)
            options.logo(ImVec2(min.x + std::round((size.x - logoW) / 2), min.y + space::S), ImVec2(logoW, logoH));

        // The name, then the state: its icon and its words, on the name's left edge.
        const float x = min.x + space::M, textW = size.x - 2 * space::M;
        const float nameY = stripEnd.y + space::S;
        // At Body, smaller (down to Caption) before it is cut: SuperChargers Racing beside SuperChargers. One baseline.
        const float nameSize =
            std::floor(std::max(type::Caption, FitSize(Ctx().fonts.bold, type::Body, options.name, textW)));
        ImGui::PushFont(Ctx().fonts.bold, nameSize);
        DrawText(draw,
            ImVec2(x, std::round(nameY + Baseline(TextStyle::Body, true) - Baseline(TextStyle::Body, true, nameSize))),
            Col(color::Ink), Ellipsize(options.name, textW).c_str());
        ImGui::PopFont();
        const float stateMid = std::round(nameY + type::Body + space::XXS + icon::Small / 2);
        DrawStatusIcon(draw, options.status,
            options.stateIcon != Icon::None ? options.stateIcon : IconOf(options.status),
            ImVec2(x + icon::Small / 2, stateMid), icon::Small);
        PushText(TextStyle::Caption);
        DrawText(draw, ImVec2(x + icon::Small + space::XS, std::round(stateMid - CapMiddle(TextStyle::Caption))),
            Col(color::InkSoft), Ellipsize(options.state, textW - icon::Small - space::XS).c_str());
        PopText();
        InkEdge(draw, min, max, radius::Card);
        if (state.rise > 0) // risen, the game's colour inside its ink line
        {
            const float in = stroke::Ink + stroke::Selection / 2;
            draw->AddRect(ImVec2(min.x + in, min.y + in), ImVec2(max.x - in, max.y - in), Col(options.fill, state.rise),
                radius::Card - in, 0, stroke::Selection);
        }
        if (state.focused)
            FocusRing(min, max, radius::Card);
    }
}
