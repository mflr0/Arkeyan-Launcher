// Controls that choose or enter a value (inputs.h).
#include "launcher/ui/components/inputs.h"
#include "launcher/i18n.h"
#include "launcher/ui/components/buttons.h"
#include "launcher/ui/components/feedback.h"
#include "launcher/ui/components/navigation.h"
#include <algorithm>
#include <cmath>
#include <fmt/format.h>
#include <imgui_internal.h> // the focused ID, for a tab the page selected

namespace ui
{
    namespace
    {
        // The frame of a field or a select: height::Normal, the inset grey, its edge; ImGui's own focus cursor off (ours).
        constexpr int FieldVars = 4, FieldColors = 6;
        void PushField(float padLeft = space::M)
        {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padLeft, (height::Normal - type::Body) / 2));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius::Control);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, stroke::Hairline);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::Control);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, LauncherTheme::Rgb(color::Inset));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, LauncherTheme::Rgb(color::InsetHover));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, LauncherTheme::Rgb(color::InsetActive));
            ImGui::PushStyleColor(ImGuiCol_Border, LauncherTheme::Rgb(color::Hairline));
            ImGui::PushStyleColor(ImGuiCol_TextDisabled, LauncherTheme::Rgb(color::Dim)); // the hint
            ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);
            PushText(TextStyle::Body);
        }
        void PopField()
        {
            PopText();
            ImGui::PopStyleColor(FieldColors);
            ImGui::PopStyleVar(FieldVars);
        }

        // A mark (checkbox, radio) and its label after it, as one item height::Small high.
        struct Marked
        {
            ImVec2 min, max, mark; // the item, the mark's top left
            bool pressed = false;
            State state;
        };
        Marked MarkItem(const char* label, bool disabled)
        {
            Marked item;
            const char* end = LabelEnd(label);
            float text = end != label ? TextSize(TextStyle::Body, label, end).x + space::S : 0;
            SettingControl(height::Mark + text);
            item.min = ImGui::GetCursorScreenPos();
            item.max = ImVec2(item.min.x + height::Mark + text, item.min.y + height::Small);
            item.mark = ImVec2(item.min.x, std::round(item.min.y + (height::Small - height::Mark) / 2));
            item.pressed = Hit(label, ImVec2(item.max.x - item.min.x, height::Small));
            item.state = ItemState(disabled);
            if (end != label)
            {
                PushText(TextStyle::Body);
                DrawText(ImGui::GetWindowDrawList(),
                    ImVec2(
                        item.min.x + height::Mark + space::S, item.min.y + (height::Small - ImGui::GetFontSize()) / 2),
                    Col(color::Ink), label, end);
                PopText();
            }
            return item;
        }
    }

    TabChange Tabs(const char* id, std::span<const char* const> labels, int* current, const TabsOptions& options)
    {
        TabChange change = TabChange::None;
        const int count = int(labels.size());
        if (count == 0)
            return change;
        if (options.bumpers && count > 1)
        {
            // LT / RT change tab; LB / RB stay the main pages' (launcher_ui.cpp).
            const bool before = PadAction(PadButton::LeftTrigger, Tr("Tabs"));
            const bool after = PadAction(PadButton::RightTrigger, Tr("Tabs"));
            const int step = before ? -1 : after ? 1 : 0;
            if (step != 0 && std::clamp(*current + step, 0, count - 1) != *current)
            {
                *current = std::clamp(*current + step, 0, count - 1);
                change = TabChange::Bumper;
            }
        }
        ImGui::PushID(id);
        // The selection moved (a bumper, or the page set it): the focus goes to the selected tab, never left on the tab the
        // page just left. (Matching the focus against the tabs' IDs missed labels that carry a count, "Trash · 2".)
        ImGuiStorage* memory = ImGui::GetStateStorage();
        const ImGuiID lastId = ImGui::GetID("##selected");
        const int last = memory->GetInt(lastId, *current);
        memory->SetInt(lastId, *current);
        const bool followFocus = last != *current;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const bool caps = options.bumpers && count > 1 && Ctx().glyphs != Glyphs::Keyboard;
        const float rowH = height::Normal;
        ImVec2 start = ImGui::GetCursorScreenPos();
        if (caps)
        {
            ImVec2 cap = DrawKeyCap(
                draw, ImVec2(start.x, start.y + (rowH - stroke::Selection) / 2), PadButton::LeftTrigger, Ctx().glyphs);
            ImGui::SetCursorScreenPos(ImVec2(start.x + cap.x + space::M, start.y));
        }
        // A row too long for its room first narrows its gaps, down to M (room for a focus ring), then sets its labels smaller.
        const float room = ImGui::GetContentRegionAvail().x -
                           (caps ? space::M + KeyCapWidth(PadButton::RightTrigger, Ctx().glyphs) + stroke::Hairline
                                 : 0.0f); // the hairline: the cap's smoothed edge
        float gap = space::XL, size = SizeOf(TextStyle::Label);
        auto wordsWidth = [&](float at) {
            ImGui::PushFont(FontOf(TextStyle::Label), at);
            float words = 0;
            for (const char* label : labels)
                words += ImGui::CalcTextSize(label, LabelEnd(label)).x;
            ImGui::PopFont();
            return words;
        };
        if (count > 1)
        {
            float words = wordsWidth(size);
            while (size > type::Caption && words + float(count - 1) * space::M > room)
                words = wordsWidth(--size);
            gap = std::floor(std::clamp((room - words) / float(count - 1), space::M, space::XL));
        }
        ImGui::PushFont(FontOf(TextStyle::Label), size);
        for (int i = 0; i < count; i++)
        {
            const char* label = labels[i];
            const bool active = *current == i;
            ImVec2 at = ImGui::GetCursorScreenPos(), text = ImGui::CalcTextSize(label, LabelEnd(label));
            if (Hit(label, ImVec2(text.x, rowH)) && *current != i)
            {
                *current = i;
                change = TabChange::Click;
            }
            State state = ItemState();
            if (active && (options.focusSelected || followFocus))
            {
                FocusLastItem(options.showFocus || followFocus);
                state.focused = state.focused || options.showFocus || followFocus;
            }
            unsigned ink = active || state.hovered || state.pressed ? color::Ink : color::Dim;
            ImVec2 textAt(at.x, at.y + (rowH - stroke::Selection - text.y) / 2);
            DrawText(draw, textAt, Col(ink), label);
            if (active)
                draw->AddRectFilled(ImVec2(at.x, at.y + rowH - stroke::Selection), ImVec2(at.x + text.x, at.y + rowH),
                    Col(Ctx().accent));
            else if (state.hovered)
                draw->AddRectFilled(
                    ImVec2(at.x, at.y + rowH - 1), ImVec2(at.x + text.x, at.y + rowH), Col(color::Hairline));
            if (state.focused) // the label's row with S of air at its sides: the ring is not drawn on the letters
                FocusRing(
                    ImVec2(at.x - space::S, at.y), ImVec2(at.x + text.x + space::S, at.y + rowH), radius::Control);
            ImGui::SameLine(0, gap);
        }
        PopText();
        if (caps)
        {
            ImVec2 at = ImGui::GetCursorScreenPos();
            DrawKeyCap(draw, ImVec2(at.x - gap + space::M, at.y + (rowH - stroke::Selection) / 2),
                PadButton::RightTrigger, Ctx().glyphs);
        }
        ImGui::NewLine();
        ImGui::PopID();
        return change;
    }

    bool Segmented(const char* id, std::span<const char* const> labels, int* current, float width, bool disabled)
    {
        const int count = int(labels.size());
        if (count == 0)
            return false;
        float widest = 0;
        for (const char* label : labels)
            widest = std::max(widest, TextSize(TextStyle::Body, label, nullptr, true).x);
        const float h = height::Normal, inset = space::XXS;
        float segment = width > 0 ? std::floor((width - 2 * inset) / float(count)) : std::ceil(widest + 2 * space::M);
        SettingControl(segment * float(count) + 2 * inset);
        ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + segment * float(count) + 2 * inset, min.y + h);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImGui::PushID(id);
        ImGui::BeginDisabled(disabled);
        draw->AddRectFilled(min, max, Col(color::Inset), radius::Control);
        draw->AddRect(ImVec2(min.x + 0.5f, min.y + 0.5f), ImVec2(max.x - 0.5f, max.y - 0.5f), Col(color::Hairline),
            radius::Control);
        bool changed = false;
        std::vector<State> states(size_t(count), State{});
        for (int i = 0; i < count; i++)
        {
            ImGui::SetCursorScreenPos(ImVec2(min.x + inset + segment * float(i), min.y + inset));
            if (Hit(labels[i], ImVec2(segment, h - 2 * inset)) && *current != i)
            {
                *current = i;
                changed = true;
            }
            states[size_t(i)] = ItemState(disabled);
            if (*current != i && (states[size_t(i)].hover > 0 || states[size_t(i)].pressed))
                draw->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                    Col(states[size_t(i)].pressed ? color::InsetActive : color::InsetHover,
                        std::max(states[size_t(i)].hover, float(states[size_t(i)].pressed))),
                    radius::Control - inset);
        }
        // The chosen segment, in the shown game's colour (Context::accent) as a toggle's groove and the tabs' line, slides
        // from where it was to the new choice.
        ImGuiStorage* storage = ImGui::GetStateStorage();
        const ImGuiID toKey = ImGui::GetID("##to"), fromKey = ImGui::GetID("##from"),
                      slideKey = ImGui::GetID("##slide");
        // By value: a storage insert (the next key, Ease) can move the pairs and free what a GetFloatRef pointed to.
        float to = storage->GetFloat(toKey, float(*current));
        float from = storage->GetFloat(fromKey, float(*current));
        if (to != float(*current))
        {
            from += (to - from) * Smooth(storage->GetFloat(slideKey, 1)); // from where it is drawn
            to = float(*current);
            storage->SetFloat(slideKey, 0);
        }
        storage->SetFloat(toKey, to);
        storage->SetFloat(fromKey, from);
        const float at = from + (to - from) * Ease(slideKey, 1, motion::Normal);
        const State& chosen = states[size_t(std::clamp(*current, 0, count - 1))];
        const unsigned fill = Lift(Ctx().accent, chosen.pressed ? -0.15f : 0.12f * chosen.hover);
        const ImVec2 slideMin(min.x + inset + segment * at, min.y + inset);
        if (*current >= 0 && *current < count)
            draw->AddRectFilled(
                slideMin, ImVec2(slideMin.x + segment, max.y - inset), Col(fill), radius::Control - inset);
        PushText(TextStyle::Body, true);
        for (int i = 0; i < count; i++)
        {
            ImVec2 a(min.x + inset + segment * float(i), min.y + inset), b(a.x + segment, max.y - inset);
            const std::string shown = Ellipsize(labels[i], segment - 2 * space::XS);
            ImVec2 text = ImGui::CalcTextSize(shown.c_str());
            // Its label turns to the fill's ink as the highlight covers it.
            const float covered = std::clamp(1 - std::abs(at - float(i)), 0.0f, 1.0f);
            DrawText(draw, ImVec2(std::round((a.x + b.x - text.x) / 2), std::round((a.y + b.y - text.y) / 2)),
                Col(Mix(color::InkSoft, BestInk(fill), covered)), shown.c_str());
            if (states[size_t(i)].focused)
                FocusRing(a, b, radius::Control - inset);
        }
        PopText();
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::SetCursorScreenPos(ImVec2(min.x, max.y));
        ImGui::Dummy(ImVec2(max.x - min.x, 0));
        return changed;
    }

    // ---- Select ----------------------------------------------------------------------------------------------------

    namespace
    {
        constexpr int SelectVars = 2, SelectColors = 1; // pushed for the list while it is open
        constexpr int SelectRows = 10;                  // seen at once, the others scrolled to
        constexpr float SelectGap = space::XXS / 2;     // between two rows, as in a menu

        // The list's height: at most SelectRows, and no more than fits on the larger side of the box.
        float SelectHeight(const ImVec2& min, const ImVec2& max)
        {
            const ImGuiViewport* view = ImGui::GetMainViewport();
            const float safe = ImGui::GetStyle().DisplaySafeAreaPadding.y;
            const float room = std::max(min.y - (view->Pos.y + safe), view->Pos.y + view->Size.y - safe - max.y);
            const float rows = SelectRows * height::Normal + (SelectRows - 1) * SelectGap + 2 * space::XS;
            return std::max(height::Normal + 2 * space::XS, std::min(rows, std::floor(room) - 1));
        }
    }

    float SelectWidth(const char* longest)
    {
        // A row of the list is what needs most: its margins and the check beside the text.
        return std::ceil(
            TextSize(TextStyle::Body, longest).x + 2 * (space::XS + space::S) + space::XS + icon::Small + 1);
    }

    bool BeginSelect(const char* id, const char* preview, const SelectOptions& options)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList(); // the box's window, not the list's
        // ImGui truncates the box's width: the list gets that same width.
        const float width =
            std::max(1.0f, std::floor(options.width < 0 ? ImGui::GetContentRegionAvail().x : options.width));
        PushField(space::XS); // BeginCombo pads the list's sides with the box's padding, so the value is drawn here
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::XS, space::XS));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, elevation::Raised.border);
        ImGui::PushStyleColor(
            ImGuiCol_PopupBg, LauncherTheme::Rgb(elevation::Raised.fill, elevation::Raised.fillAlpha));
        const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + width, min.y + height::Normal);
        const float mid = std::round((min.y + max.y) / 2);
        const bool pictured = options.picture.GetTexID() != ImTextureID_Invalid;
        const float side = std::round(height::Small - 2 * space::XS);
        // The value cut with "..." before the chevron, never under it.
        const std::string shown = Ellipsize(
            preview, width - space::M - space::XS - icon::Small - space::S - (pictured ? side + space::XS : 0));
        ImGui::SetNextItemWidth(width);
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, SelectHeight(min, max)));
        if (options.disabled) // not BeginDisabled(false): an open list is a window begun inside it
            ImGui::BeginDisabled();
        const bool open = ImGui::BeginCombo(id, nullptr, ImGuiComboFlags_NoArrowButton);
        if (options.disabled)
            ImGui::EndDisabled();
        const State state = open ? State{} : ItemState(options.disabled);
        if (!open)
            NavItem(); // open, its list is the stops (ImGui's own moves)
        ImGui::BeginDisabled(options.disabled);
        float textX = min.x + space::M;
        if (pictured)
        {
            draw->AddImage(options.picture, ImVec2(textX, std::round(mid - side / 2)),
                ImVec2(textX + side, std::round(mid + side / 2)));
            textX += side + space::XS;
        }
        DrawText(draw, ImVec2(textX, std::round(mid - CapMiddle(TextStyle::Body))), Col(color::Ink), shown.c_str());
        DrawIcon(draw, open ? Icon::ChevronUp : Icon::ChevronDown,
            ImVec2(std::round(max.x - space::S - icon::Small / 2), mid), icon::Small, Col(color::InkSoft));
        ImGui::EndDisabled();
        if (!open)
        {
            FocusRingIf(state, radius::Control);
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            PopField();
            return false;
        }
        draw->AddRect(ImVec2(min.x + 0.5f, min.y + 0.5f), ImVec2(max.x - 0.5f, max.y - 0.5f), Col(Ctx().accent),
            radius::Control, 0, stroke::Edge);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, SelectGap));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(space::S, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, LauncherTheme::Rgb(color::Ink));
        return true;
    }

    bool SelectOption(const char* label, bool selected, bool disabled, ImTextureRef picture)
    {
        // ImGui's highlight is square and left out: drawn rounded, as a menu's, with a check at the right of the chosen row.
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImGui::PushStyleColor(ImGuiCol_Header, 0);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, 0);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, 0);
        const std::string id = std::string("##") + label; // the text is drawn below, inside the highlight's margin
        // No padding by half the spacing: a row is exactly height::Normal and inside the list's padding.
        int flags = ImGuiSelectableFlags_NoPadWithHalfSpacing;
        if (disabled)
            flags |= ImGuiSelectableFlags_Disabled;
        const bool pressed = ImGui::Selectable(id.c_str(), selected, flags, ImVec2(0, height::Normal));
        ImGui::PopStyleColor(3);
        if (selected && ImGui::IsWindowAppearing())
            ImGui::SetItemDefaultFocus();
        const State state = ItemState(disabled);
        const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        if (!disabled && (state.hovered || state.pressed || state.focused))
            draw->AddRectFilled(
                min, max, Col(state.pressed ? color::RaisedPressed : color::RaisedHover), radius::Control);
        const float mid = std::round((min.y + max.y) / 2);
        float textX = min.x + space::S;
        if (picture.GetTexID() != ImTextureID_Invalid)
        {
            const float side = std::round(height::Small - 2 * space::XS);
            draw->AddImage(
                picture, ImVec2(textX, std::round(mid - side / 2)), ImVec2(textX + side, std::round(mid + side / 2)));
            textX += side + space::XS;
        }
        const float room =
            max.x - textX - space::S - (selected ? icon::Small + space::XS : 0); // the check's, when there is one
        const std::string text = Ellipsize(std::string(label, LabelEnd(label)).c_str(), room);
        DrawText(draw, ImVec2(textX, std::round(mid - CapMiddle(TextStyle::Body))),
            Col(disabled ? color::Dim : color::Ink), text.c_str());
        if (selected)
            DrawIcon(draw, Icon::Check, ImVec2(std::round(max.x - space::S - icon::Small / 2), mid), icon::Small,
                Col(Ctx().accent));
        return pressed;
    }

    void EndSelect()
    {
        ImGui::PopStyleColor(SelectColors);
        ImGui::PopStyleVar(SelectVars);
        ImGui::EndCombo();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        PopField();
    }

    // ---- Toggle, Checkbox, Radio, Slider ---------------------------------------------------------------------------

    namespace
    {
        // The knob of a toggle and a slider: one light piece, flat (an offset under it read as a dark crescent), the same in
        // both states. Pressed, it widens a little, as squeezed.
        void Knob(ImDrawList* draw, ImVec2 centre, float side, bool pressed)
        {
            const float r = side / 2, grow = pressed ? space::XXS / 2 : 0;
            const ImVec2 at(std::round(centre.x), std::round(centre.y));
            draw->AddRectFilled(
                ImVec2(at.x - r - grow, at.y - r), ImVec2(at.x + r + grow, at.y + r), Col(color::Ink), r);
        }

        // A toggle's and a slider's groove: no edge; grey, and the shown game's colour (Context::accent, deepened) where
        // it is on. Lighter under the pointer, both.
        unsigned Groove(bool on, bool lit)
        {
            return on ? OnGroove(Ctx().accent, lit) : Lift(color::RaisedPressed, lit ? 0.12f : 0);
        }
    }

    unsigned OnGroove(unsigned accent, bool lit)
    {
        unsigned groove = accent;
        for (float t = 0.05f; Contrast(groove, color::Ink) < 3.5f && t <= 1.0f; t += 0.05f)
            groove = Lift(accent, -t);
        return lit ? Lift(groove, 0.08f) : groove;
    }

    bool Toggle(const char* label, bool* value, bool disabled)
    {
        const float h = height::Small, w = std::round(h * 1.75f);
        const char* end = LabelEnd(label);
        const float text = end != label ? TextSize(TextStyle::Body, label, end).x + space::S : 0;
        SettingControl(w + text);
        const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + w, min.y + h);
        ImGui::BeginDisabled(disabled);
        const bool pressed = Hit(label, ImVec2(w + text, h));
        if (pressed)
            *value = !*value;
        State state = ItemState(disabled);
        const float t = Ease(ImGui::GetItemID(), *value ? 1.0f : 0.0f);
        const bool on = *value, lit = state.hovered || state.pressed;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(min, max, Col(Mix(Groove(false, lit), Groove(true, lit), t)), h / 2); // as the knob slides
        const float left = min.x + h / 2, right = max.x - h / 2;
        Knob(draw, ImVec2(left + (right - left) * t, min.y + h / 2), h - 2 * space::XXS, state.pressed);
        if (end != label)
        {
            PushText(TextStyle::Body);
            DrawText(
                draw, ImVec2(max.x + space::S, min.y + (h - ImGui::GetFontSize()) / 2), Col(color::Ink), label, end);
            PopText();
        }
        ImGui::EndDisabled();
        if (state.focused)
            FocusRing(min, max, h / 2);
        return pressed;
    }

    bool Checkbox(const char* label, bool* value, bool disabled)
    {
        ImGui::BeginDisabled(disabled);
        Marked item = MarkItem(label, disabled);
        if (item.pressed)
            *value = !*value;
        const ImVec2 a = item.mark, b(a.x + height::Mark, a.y + height::Mark);
        const float r = radius::Control * 0.6f;
        const bool lit = item.state.hovered || item.state.pressed;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        // Ticked or not, it fades from one to the other.
        const float on = Ease(ImHashStr("on", 0, ImGui::GetItemID()), *value ? 1.0f : 0.0f);
        if (on < 1)
        {
            draw->AddRectFilled(a, b, Col(lit ? color::InsetHover : color::Inset), r);
            draw->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f),
                Col(lit ? color::Ink : color::Edge), r, 0, stroke::Edge);
        }
        if (on > 0)
        {
            draw->AddRectFilled(a, b, Col(lit ? color::AccentFillHover : color::AccentFill, on), r);
            DrawIcon(
                draw, Icon::Check, ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2), icon::Small, Col(color::OnAccent, on));
        }
        ImGui::EndDisabled();
        if (item.state.focused)
            FocusRing(a, b, r);
        return item.pressed;
    }

    bool Radio(const char* label, bool selected, bool disabled)
    {
        ImGui::BeginDisabled(disabled);
        Marked item = MarkItem(label, disabled);
        const float r = height::Mark / 2;
        const ImVec2 centre(item.mark.x + r, item.mark.y + r);
        const bool lit = item.state.hovered || item.state.pressed;
        const float on = Ease(ImHashStr("on", 0, ImGui::GetItemID()), selected ? 1.0f : 0.0f); // its dot grows in
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddCircleFilled(centre, r, Col(lit ? color::InsetHover : color::Inset), 24);
        draw->AddCircle(centre, r - 0.75f,
            Col(selected ? (lit ? color::AccentFillHover : color::AccentFill)
                : lit    ? color::Ink
                         : color::Edge),
            24, selected ? 2 * stroke::Edge : stroke::Edge);
        if (on > 0)
            draw->AddCircleFilled(centre, r * 0.45f * on, Col(lit ? color::AccentFillHover : color::AccentFill), 20);
        ImGui::EndDisabled();
        if (item.state.focused)
            FocusRing(item.mark, ImVec2(item.mark.x + height::Mark, item.mark.y + height::Mark), r);
        return item.pressed && !disabled;
    }

    bool Slider(const char* id, int* value, int min, int max, const SliderOptions& options)
    {
        PushText(TextStyle::Body);
        const std::string widest = fmt::format("{}", std::abs(max) > std::abs(min) ? max : min);
        const float valueW = options.showValue ? ImGui::CalcTextSize(widest.c_str()).x + space::S : 0;
        const float width = (options.width < 0 ? ImGui::GetContentRegionAvail().x : options.width) - valueW;
        const float h = height::Normal, knob = height::Mark / 2, track = space::XS;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::BeginDisabled(options.disabled);
        Hit(id, ImVec2(width, h));
        State state = ItemState(options.disabled);
        bool changed = false;
        const float left = at.x + knob + 2, right = at.x + width - knob - 2;
        if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            int next =
                min + int(std::lround(std::clamp((ImGui::GetIO().MousePos.x - left) / (right - left), 0.0f, 1.0f) *
                                      float(max - min)));
            changed = next != *value;
            *value = next;
        }
        else if (ImGui::IsItemFocused() && !options.disabled)
        {
            int step =
                ((ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) ? 1 : 0) -
                    (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) ? 1
                                                                                                              : 0)) *
                options.step;
            if (step != 0 && std::clamp(*value + step, min, max) != *value)
            {
                *value = std::clamp(*value + step, min, max);
                changed = true;
            }
        }
        const float t = max > min ? float(*value - min) / float(max - min) : 0.0f, x = left + (right - left) * t,
                    mid = at.y + h / 2;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const bool lit = state.hovered || state.pressed;
        draw->AddRectFilled(
            ImVec2(at.x, mid - track / 2), ImVec2(at.x + width, mid + track / 2), Col(Groove(false, lit)), track / 2);
        draw->AddRectFilled(
            ImVec2(at.x, mid - track / 2), ImVec2(x, mid + track / 2), Col(Groove(true, lit)), track / 2);
        Knob(draw, ImVec2(x, mid), 2 * knob, state.pressed);
        if (options.showValue)
        {
            const std::string shown = fmt::format("{}", *value);
            DrawText(draw, ImVec2(at.x + width + space::S, mid - ImGui::GetFontSize() / 2), Col(color::InkSoft),
                shown.c_str());
        }
        ImGui::EndDisabled();
        PopText();
        FocusRingIf(state, h / 2);
        if (options.showValue)
        {
            ImGui::SameLine(0, 0);
            ImGui::Dummy(ImVec2(valueW, h));
        }
        return changed;
    }

    // ---- Text fields -----------------------------------------------------------------------------------------------

    namespace
    {
        // The field's look around ImGui's input: its edge in the accent while it is being edited, the ring with the focus.
        bool Field(const char* id, char* buffer, size_t size, const TextFieldOptions& options, float padLeft,
            ImVec2& min, ImVec2& max)
        {
            const float width = options.width < 0 ? ImGui::GetContentRegionAvail().x : options.width;
            PushField(padLeft);
            min = ImGui::GetCursorScreenPos();
            max = ImVec2(min.x + width, min.y + height::Normal);
            ImGui::SetNextItemWidth(width);
            ImGui::BeginDisabled(options.disabled);
            bool changed =
                options.hint != nullptr
                    ? ImGui::InputTextWithHint(id, options.hint, buffer, size, options.flags, options.callback)
                    : ImGui::InputText(id, buffer, size, options.flags, options.callback);
            NavItem();
            State state = ItemState(options.disabled);
            if (ImGui::IsItemActive() || state.pressed) // being edited (the gallery shows it as pressed)
                ImGui::GetWindowDrawList()->AddRect(ImVec2(min.x + 0.5f, min.y + 0.5f),
                    ImVec2(max.x - 0.5f, max.y - 0.5f), Col(Ctx().accent), radius::Control, 0, stroke::Edge);
            ImGui::EndDisabled();
            PopField();
            if (!ImGui::IsItemActive() && !state.pressed)
                FocusRingIf(state, radius::Control);
            return changed;
        }
    }

    bool TextField(const char* id, char* buffer, size_t size, const TextFieldOptions& options)
    {
        ImVec2 min, max;
        return Field(id, buffer, size, options, space::M, min, max);
    }

    bool SearchField(const char* id, char* buffer, size_t size, const char* hint, float width)
    {
        constexpr float Glass = icon::Small;
        TextFieldOptions options;
        options.hint = hint;
        options.width = width;
        options.flags = ImGuiInputTextFlags_EscapeClearsAll;
        const bool clearable = buffer[0] != 0;
        if (clearable)
            ImGui::SetNextItemAllowOverlap(); // the cross over it takes the pointer
        ImVec2 min, max;
        bool changed = Field(id, buffer, size, options, space::M + Glass + space::XS, min, max);
        ImVec2 after = ImGui::GetCursorScreenPos();
        DrawIcon(ImGui::GetWindowDrawList(), Icon::Search, ImVec2(min.x + space::M + Glass / 2, (min.y + max.y) / 2),
            Glass, Col(color::Dim));
        if (clearable)
        {
            ImGui::SetCursorScreenPos(
                ImVec2(max.x - height::Small - space::XXS, min.y + (height::Normal - height::Small) / 2));
            ImGui::PushID(id);
            if (IconButton("##clear", Icon::Cross, nullptr, { ButtonKind::Ghost, Size::Small }))
            {
                buffer[0] = 0;
                changed = true;
            }
            ImGui::PopID();
            ImGui::SetCursorScreenPos(after);
        }
        return changed;
    }
}
