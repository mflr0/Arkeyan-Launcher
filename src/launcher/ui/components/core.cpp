// The components' shared ground (core.h): context, state, text, colour, focus ring, icons.
#include "launcher/ui/components/core.h"
#include "launcher/ui/components/lucide.h"
#include "launcher/ui/components/navigation.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <imgui_internal.h> // ImGui::FocusItem

namespace ui
{
    namespace
    {
        Context g_context;
        State g_preview;
        bool g_previewOn = false;
        int g_bubbles = 0; // bubbles drawn this frame: each has its own window
        constexpr float Tau = 6.2831853f;
    }

    Context& Ctx() { return g_context; }

    void NewFrame(uint64_t now)
    {
        g_context.now = now;
        g_context.animating = false;
        g_bubbles = 0;
        NavNewFrame();
    }

    void PreviewState(const State& state)
    {
        g_preview = state;
        g_previewOn = true;
    }

    State ItemState(bool disabled, bool loading)
    {
        State state;
        state.disabled = disabled;
        state.loading = loading;
        if (!disabled && !loading)
        {
            state.hovered = ImGui::IsItemHovered();
            // Pressed: held by the keyboard or the pad, or by the mouse while still over it (leaving it cancels a click).
            state.pressed =
                ImGui::IsItemActive() && (!ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
                                             ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
        }
        state.focused = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;
        if (g_previewOn)
        {
            state.hovered = state.hovered || g_preview.hovered;
            state.focused = state.focused || g_preview.focused;
            state.pressed = state.pressed || g_preview.pressed;
            state.holdFill = g_preview.holdFill;
            state.preview = true;
            g_previewOn = false;
        }
        const ImGuiID id = ImGui::GetItemID();
        state.hover = state.preview ? float(state.hovered) : Ease(ImHashStr("hover", 0, id), float(state.hovered));
        state.press = state.preview ? float(state.pressed) : Ease(ImHashStr("press", 0, id), float(state.pressed));
        return state;
    }

    float Ease(ImGuiID id, float target, int ms)
    {
        float* value = ImGui::GetStateStorage()->GetFloatRef(id, target);
        if (g_context.reduceMotion)
            return *value = target;
        const float step = ImGui::GetIO().DeltaTime * 1000.0f / float(ms);
        *value = *value < target ? std::min(target, *value + step) : std::max(target, *value - step);
        if (*value != target)
            g_context.animating = true;
        return Smooth(*value); // stored straight, shown on the curve
    }

    // ---- Text ------------------------------------------------------------------------------------------------------

    ImFont* FontOf(TextStyle style, bool bold)
    {
        const Fonts& fonts = g_context.fonts;
        switch (style)
        {
        case TextStyle::Display: return fonts.title;
        case TextStyle::Title:
        case TextStyle::Label: return fonts.bold;
        default: return bold ? fonts.bold : fonts.text;
        }
    }

    float SizeOf(TextStyle style)
    {
        switch (style)
        {
        case TextStyle::Caption: return type::Caption;
        case TextStyle::Label: return type::Label;
        case TextStyle::Title: return type::Title;
        case TextStyle::Display: return type::Display;
        default: return type::Body;
        }
    }

    void PushText(TextStyle style, bool bold) { ImGui::PushFont(FontOf(style, bold), SizeOf(style)); }
    void PopText() { ImGui::PopFont(); }

    float CapMiddle(TextStyle style, bool bold, float size)
    {
        ImFontBaked* baked = FontOf(style, bold)->GetFontBaked(size > 0 ? size : SizeOf(style));
        const ImFontGlyph* glyph = baked->FindGlyph('H');
        return glyph != nullptr ? (glyph->Y0 + glyph->Y1) / 2 : baked->Ascent / 2;
    }

    float CapTop(TextStyle style, bool bold, float size)
    {
        ImFontBaked* baked = FontOf(style, bold)->GetFontBaked(size > 0 ? size : SizeOf(style));
        const ImFontGlyph* glyph = baked->FindGlyph('H');
        return glyph != nullptr ? glyph->Y0 : 0;
    }

    float Baseline(TextStyle style, bool bold, float size)
    {
        return FontOf(style, bold)->GetFontBaked(size > 0 ? size : SizeOf(style))->Ascent;
    }

    ImVec2 TextSize(TextStyle style, const char* text, const char* end, bool bold, float wrap)
    {
        PushText(style, bold);
        ImVec2 size = ImGui::CalcTextSize(text, end, false, wrap);
        PopText();
        return size;
    }

    void Text(TextStyle style, const char* text, unsigned rgb, float wrap, bool bold)
    {
        PushText(style, bold);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(rgb));
        if (wrap >= 0)
            ImGui::PushTextWrapPos(wrap > 0 ? ImGui::GetCursorPosX() + wrap : 0.0f);
        ImGui::TextUnformatted(text, LabelEnd(text));
        if (wrap >= 0)
            ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        PopText();
    }

    void DrawText(ImDrawList* draw, ImVec2 at, ImU32 color, const char* text, const char* end)
    {
        draw->AddText(ImVec2(Snap(at.x), Snap(at.y)), color, text, end != nullptr ? end : LabelEnd(text));
    }

    const char* LabelEnd(const char* label)
    {
        const char* end = std::strstr(label, "##");
        return end != nullptr ? end : label + std::strlen(label);
    }

    std::string Ellipsize(const char* text, float width)
    {
        const char* end = LabelEnd(text);
        if (ImGui::CalcTextSize(text, end).x <= width)
            return std::string(text, end);
        const float dots = ImGui::CalcTextSize("...").x;
        std::string shown(text, end);
        while (!shown.empty() && ImGui::CalcTextSize(shown.c_str()).x + dots > width)
        {
            shown.pop_back();
            while (
                !shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80) // a whole UTF-8 character
                shown.pop_back();
            if (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0xC0)
                shown.pop_back();
        }
        while (!shown.empty() && shown.back() == ' ')
            shown.pop_back();
        return shown + "...";
    }

    float FitSize(ImFont* font, float size, const char* text, float width)
    {
        ImGui::PushFont(font, size);
        float textW = ImGui::CalcTextSize(text, LabelEnd(text)).x;
        ImGui::PopFont();
        return textW > width ? std::floor(size * width / textW) : size;
    }

    // ---- Colour ----------------------------------------------------------------------------------------------------

    unsigned Mix(unsigned a, unsigned b, float t)
    {
        auto channel = [&](int shift) {
            float x = float(a >> shift & 0xFF), y = float(b >> shift & 0xFF);
            return unsigned(std::lround(x + (y - x) * t)) << shift;
        };
        return channel(16) | channel(8) | channel(0);
    }

    unsigned Lift(unsigned rgb, float amount)
    {
        return amount >= 0 ? Mix(rgb, 0xFFFFFF, amount) : Mix(rgb, 0x000000, -amount);
    }

    float Luminance(unsigned rgb)
    {
        auto linear = [](unsigned c) {
            float v = float(c) / 255.0f;
            return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
        };
        return 0.2126f * linear(rgb >> 16 & 0xFF) + 0.7152f * linear(rgb >> 8 & 0xFF) + 0.0722f * linear(rgb & 0xFF);
    }

    float Contrast(unsigned a, unsigned b)
    {
        float la = Luminance(a), lb = Luminance(b);
        return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
    }

    unsigned InkOn(unsigned fill, unsigned dark) { return Contrast(0xFFFFFF, fill) >= 3.0f ? 0xFFFFFF : dark; }

    unsigned BestInk(unsigned fill)
    {
        return Contrast(0xFFFFFF, fill) >= Contrast(color::OnAccent, fill) ? 0xFFFFFF : color::OnAccent;
    }

    ImU32 Col(unsigned rgb, float alpha)
    {
        return ImGui::GetColorU32(LauncherTheme::Rgb(rgb, unsigned(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f)));
    }

    float Snap(float v)
    {
        float scale = ImGui::GetIO().DisplayFramebufferScale.y;
        return scale > 0 ? std::round(v * scale) / scale : v;
    }

    // ---- Drawing ---------------------------------------------------------------------------------------------------

    void FocusRing(ImVec2 min, ImVec2 max, float rounding, ImDrawFlags flags)
    {
        // The ring's centre line sits half its width outside the gap, so the gap stays clear of it.
        const float out = focus::Offset + focus::Width / 2;
        ImGui::GetWindowDrawList()->AddRect(ImVec2(min.x - out, min.y - out), ImVec2(max.x + out, max.y + out),
            LauncherTheme::Rgb(g_context.accent), std::max(0.0f, rounding + out), flags, focus::Width);
    }

    void FocusRingIf(const State& state, float rounding, ImDrawFlags flags)
    {
        if (state.focused)
            FocusRing(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), rounding, flags);
    }

    void InkUnder(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, float offset)
    {
        draw->AddRectFilled(
            ImVec2(min.x, min.y + offset), ImVec2(max.x, max.y + offset), Col(color::InkLine), rounding);
    }

    void InkEdge(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding)
    {
        // The line inside the face, as a CSS border, one point wider out over the face's own edge (AddRect centres it half
        // a point in): drawn on that edge, the two smoothings left a rim of the face's colour outside the ink.
        draw->AddRect(min, max, Col(color::InkLine), std::max(0.0f, rounding - 0.5f), 0, stroke::Ink + 1);
    }

    void GradientRect(ImDrawList* draw, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom, float rounding,
        ImDrawFlags flags, bool across)
    {
        // ImGui draws the shape; its vertices are then coloured by height (or across), alpha included. The anti-aliased
        // fringe's vertices keep their transparency (else the edges come out hard and half a pixel wider).
        int first = draw->VtxBuffer.Size;
        draw->AddRectFilled(min, max, IM_COL32_WHITE, rounding, flags);
        ImVec4 a = ImGui::ColorConvertU32ToFloat4(top), b = ImGui::ColorConvertU32ToFloat4(bottom);
        const float from = across ? min.x : min.y, length = std::max(1.0f, across ? max.x - min.x : max.y - min.y);
        for (int i = first; i < draw->VtxBuffer.Size; i++)
        {
            ImDrawVert& vertex = draw->VtxBuffer[i];
            float t = std::clamp(((across ? vertex.pos.x : vertex.pos.y) - from) / length, 0.0f, 1.0f),
                  coverage = float(vertex.col >> IM_COL32_A_SHIFT & 0xFF) / 255;
            vertex.col = ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                a.z + (b.z - a.z) * t, (a.w + (b.w - a.w) * t) * coverage));
        }
    }

    bool Hit(const char* id, ImVec2 size)
    {
        ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);
        bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        if (Ctx().testNavigationItems != nullptr && !(ImGui::GetItemFlags() & ImGuiItemFlags_Disabled))
            Ctx().testNavigationLabels[ImGui::GetItemID()] = id;
        NavItem();
        return pressed;
    }

    void FocusLastItem(bool show)
    {
        ImGui::SetWindowFocus();
        ImGui::FocusItem();
        if (show)
            ImGui::SetNavCursorVisible(true);
    }

    // ---- Icons -----------------------------------------------------------------------------------------------------

    float Phase(int periodMs)
    {
        if (g_context.reduceMotion || periodMs <= 0)
            return 0;
        g_context.animating = true;
        return float(g_context.now % uint64_t(periodMs)) / float(periodMs);
    }

    namespace
    {
        unsigned Glyph(Icon icon)
        {
            switch (icon)
            {
            case Icon::None: break;
            case Icon::Check: return lucide::Check;
            case Icon::Cross: return lucide::X;
            case Icon::Plus: return lucide::Plus;
            case Icon::Minus: return lucide::Minus;
            case Icon::ChevronDown: return lucide::ChevronDown;
            case Icon::ChevronUp: return lucide::ChevronUp;
            case Icon::ChevronLeft: return lucide::ChevronLeft;
            case Icon::ChevronRight: return lucide::ChevronRight;
            case Icon::ArrowUp: return lucide::ArrowUp;
            case Icon::ArrowDown: return lucide::ArrowDown;
            case Icon::Search: return lucide::Search;
            case Icon::Gear: return lucide::Settings;
            case Icon::Info: return lucide::Info;
            case Icon::Warning: return lucide::TriangleAlert;
            case Icon::Error: return lucide::CircleX;
            case Icon::Download: return lucide::Download;
            case Icon::Trash: return lucide::Trash2;
            case Icon::Folder: return lucide::Folder;
            case Icon::Disc: return lucide::Disc3;
            case Icon::Play: return lucide::Play;
            case Icon::More: return lucide::Ellipsis;
            case Icon::Star: return lucide::Star;
            case Icon::Success: return lucide::CircleCheck;
            case Icon::Update: return lucide::CircleArrowDown;
            case Icon::Pause: return lucide::CirclePause;
            case Icon::Unknown: return lucide::CircleDashed;
            case Icon::Loader: return lucide::LoaderCircle;
            case Icon::Gamepad: return lucide::Gamepad2;
            case Icon::Circle: return lucide::Circle;
            case Icon::Square: return lucide::Square;
            case Icon::Triangle: return lucide::Triangle;
            case Icon::Trophy: return lucide::Trophy;
            case Icon::External: return lucide::ExternalLink;
            case Icon::Stop:
            case Icon::Monitor:
            case Icon::Chest:
            case Icon::Globe:
            case Icon::Person:
            case Icon::Flask:
            case Icon::Compass:
            case Icon::Crystal:
            case Icon::Wheel: break;
            case Icon::Sound: return lucide::Volume2;
            case Icon::Muted: return lucide::VolumeX;
            case Icon::Reset: return lucide::RotateCcw;
            }
            return 0;
        }
    }

    void DrawIcon(ImDrawList* draw, Icon icon, ImVec2 c, float size, ImU32 color)
    {
        // Action symbols on the same 24-point grid as the font's icons.
        const auto point = [&](float x, float y) {
            return ImVec2(Snap(c.x + (x - 12) * size / 24), Snap(c.y + (y - 12) * size / 24));
        };
        if (icon == Icon::Stop)
        {
            draw->AddRectFilled(point(6, 6), point(18, 18), color, size / 24);
            return;
        }
        if (icon == Icon::Monitor)
        {
            draw->AddRect(point(3, 3), point(21, 17), color, size / 12, 0, size / 12);
            draw->AddLine(point(12, 17), point(12, 21), color, size / 12);
            draw->AddLine(point(8, 21), point(16, 21), color, size / 12);
            return;
        }
        if (icon == Icon::Chest)
        {
            // One outline, its lid rounder than its foot, the seam across, the clasp on the seam. Half a point in, as AddRect
            // draws, so the strokes sit on whole pixels.
            const float unit = size / 24, line = size / 12;
            const ImVec2 min(point(3, 4).x + 0.5f, point(3, 4).y + 0.5f),
                max(point(21, 20).x - 0.5f, point(21, 20).y - 0.5f);
            draw->PathArcTo(ImVec2(min.x + 4 * unit, min.y + 4 * unit), 4 * unit, IM_PI, 1.5f * IM_PI);
            draw->PathArcTo(ImVec2(max.x - 4 * unit, min.y + 4 * unit), 4 * unit, 1.5f * IM_PI, 2 * IM_PI);
            draw->PathArcTo(ImVec2(max.x - 2 * unit, max.y - 2 * unit), 2 * unit, 0, 0.5f * IM_PI);
            draw->PathArcTo(ImVec2(min.x + 2 * unit, max.y - 2 * unit), 2 * unit, 0.5f * IM_PI, IM_PI);
            draw->PathStroke(color, ImDrawFlags_Closed, line);
            const float seam = point(0, 10).y + 0.5f;
            draw->AddLine(ImVec2(min.x, seam), ImVec2(max.x, seam), color, line);
            draw->AddRectFilled(point(10, 8), point(14, 13), color, unit);
            return;
        }
        if (icon == Icon::Globe)
        {
            // Lucide's globe: the circle, the equator, and the meridian's two arcs (radius 14.5 through the poles).
            const float unit = size / 24, line = size / 12, half = std::asin(10 / 14.5f);
            draw->AddCircle(c, 10 * unit, color, 0, line);
            draw->AddLine(ImVec2(c.x - 10 * unit, c.y), ImVec2(c.x + 10 * unit, c.y), color, line);
            draw->PathArcTo(ImVec2(c.x + 10.5f * unit, c.y), 14.5f * unit, IM_PI - half, IM_PI + half);
            draw->PathStroke(color, 0, line);
            draw->PathArcTo(ImVec2(c.x - 10.5f * unit, c.y), 14.5f * unit, -half, half);
            draw->PathStroke(color, 0, line);
            return;
        }
        // The seats' silhouettes, unsnapped: snapping their slopes would skew them.
        const float unit = size / 24, line = size / 12;
        const auto at = [&](float x, float y) { return ImVec2(c.x + (x - 12) * unit, c.y + (y - 12) * unit); };
        if (icon == Icon::Person)
        {
            draw->AddCircle(at(12, 7.5f), 4.5f * unit, color, 0, line);
            draw->PathArcTo(at(12, 21), 8 * unit, IM_PI, 2 * IM_PI);
            draw->PathStroke(color, ImDrawFlags_Closed, line);
            return;
        }
        if (icon == Icon::Flask)
        {
            constexpr float Neck = 0.43f; // half the angle the neck takes off the round body
            draw->PathLineTo(at(14.5f, 3));
            draw->PathArcTo(at(12, 15), 6.5f * unit, -IM_PI / 2 + Neck, 1.5f * IM_PI - Neck);
            draw->PathLineTo(at(9.5f, 3));
            draw->PathStroke(color, 0, line);
            draw->AddLine(at(8, 3), at(16, 3), color, line);
            draw->AddLine(at(6, 14), at(18, 14), color, line);
            return;
        }
        if (icon == Icon::Compass)
        {
            draw->AddCircle(c, 10 * unit, color, 0, line);
            draw->AddQuadFilled(at(12, 5.5f), at(14, 12), at(12, 18.5f), at(10, 12), color);
            draw->AddQuadFilled(at(5.5f, 12), at(12, 10), at(18.5f, 12), at(12, 14), color);
            return;
        }
        if (icon == Icon::Crystal)
        {
            const ImVec2 outline[] = { at(12, 2), at(18, 8), at(18, 16), at(12, 22), at(6, 16), at(6, 8) };
            draw->AddPolyline(outline, IM_ARRAYSIZE(outline), color, ImDrawFlags_Closed, line);
            const ImVec2 facet[] = { at(6, 8), at(12, 11), at(18, 8) };
            draw->AddPolyline(facet, IM_ARRAYSIZE(facet), color, 0, line);
            draw->AddLine(at(12, 11), at(12, 22), color, line);
            return;
        }
        if (icon == Icon::Wheel)
        {
            draw->AddCircle(c, 10 * unit, color, 0, line);
            draw->AddCircleFilled(c, 3 * unit, color);
            draw->AddLine(at(2, 12), at(22, 12), color, line);
            draw->AddLine(at(12, 12), at(12, 22), color, line);
            return;
        }
        const unsigned glyph = Glyph(icon);
        if (glyph == 0 || g_context.fonts.icons == nullptr)
            return;
        // The glyph's em square is Lucide's 24-point grid: its top left on whole pixels, the icon centred on `c`.
        char text[4] = { char(0xE0 | glyph >> 12), char(0x80 | (glyph >> 6 & 0x3F)), char(0x80 | (glyph & 0x3F)), 0 };
        // Binding the font makes ImGui select a bake at this window's framebuffer density, including after a display move.
        ImGui::PushFont(g_context.fonts.icons, size);
        draw->AddText(g_context.fonts.icons, size, ImVec2(Snap(c.x - size / 2), Snap(c.y - size / 2)), color, text);
        ImGui::PopFont();
    }

    void DrawSpinner(ImDrawList* draw, ImVec2 centre, float size, ImU32 color)
    {
        // Lucide's loader (a ring, three quarters drawn) as a path, not the icon font's glyph: a glyph's ink sits off its
        // quad's middle, so a rotated glyph wobbled about a point that is not the ring's centre. Its proportions on the
        // 24-unit grid: radius 9 (its stroke drawn a little heavier, as the font's). Still when motion is reduced.
        const float radius = size * 9.0f / 24.0f,
                    thickness = std::max(1.5f, size * 2.5f / 24.0f); // as thick as the icon font's strokes
        const float start = Phase(motion::Spin) * Tau;
        draw->PathArcTo(centre, radius, start, start + Tau * 0.75f, 0);
        draw->PathStroke(color, ImDrawFlags_None, thickness);
    }
}

namespace ui
{
    void Bubble(const char* text, ImVec2 min, ImVec2 max)
    {
        constexpr float MaxWidth = 360;
        const ImVec2 pad(space::S, space::XS);
        ImVec2 size = TextSize(TextStyle::Caption, text, nullptr, false, MaxWidth);
        size = ImVec2(size.x + 2 * pad.x, size.y + 2 * pad.y);
        ImVec2 display = ImGui::GetIO().DisplaySize;
        const float margin = space::XS;
        ImVec2 at(std::clamp(min.x, margin, std::max(margin, display.x - size.x - margin)), max.y + space::XS);
        if (at.y + size.y > display.y - margin)
            at.y = min.y - space::XS - size.y;
        ImGui::SetNextWindowPos(ImVec2(Snap(at.x), Snap(at.y)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, radius::Control);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, elevation::Raised.border);
        ImGui::PushStyleColor(
            ImGuiCol_WindowBg, LauncherTheme::Rgb(elevation::Raised.fill, elevation::Raised.fillAlpha));
        ImGui::PushStyleColor(ImGuiCol_Border, LauncherTheme::Rgb(color::Hairline));
        char name[24];
        std::snprintf(name, sizeof name, "##bubble%d", g_bubbles++);
        ImGui::Begin(name, nullptr,
            ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_AlwaysAutoResize);
        PushText(TextStyle::Caption);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + MaxWidth);
        ImGui::PushStyleColor(ImGuiCol_Text, LauncherTheme::Rgb(color::Ink));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        PopText();
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
    }

    bool WantsTooltip(const State& state)
    {
        return state.focused ||
               (state.hovered && (state.preview || ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)));
    }
}
