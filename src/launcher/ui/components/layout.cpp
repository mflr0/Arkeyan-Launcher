// What holds and arranges (layout.h): Card, ListRow, SectionHeader, Modal, Menu, Tooltip, EmptyState.
#include "launcher/ui/components/layout.h"
#include "launcher/i18n.h"
#include "launcher/ui/components/buttons.h"
#include "launcher/ui/components/feedback.h"
#include "launcher/ui/components/navigation.h"
#include <algorithm>
#include <cmath>
#include <imgui_internal.h> // the parent's layout after a roomy child
#include <vector>

namespace ui
{
    namespace
    {
        float HeroFontSize(float width, const char* name)
        {
            float longest = 0;
            const char* word = name;
            ImGui::PushFont(Ctx().fonts.title, hero::Title);
            for (const char* p = name;; p++)
                if (*p == ' ' || *p == 0)
                {
                    longest = std::max(longest, ImGui::CalcTextSize(word, p).x);
                    word = p + 1;
                    if (*p == 0)
                        break;
                }
            ImGui::PopFont();
            return hero::Title * std::min(1.0f, (width - space::XS) / std::max(1.0f, longest));
        }
    }

    float HeroHeadingHeight(float width, const char* name)
    {
        ImGui::PushFont(Ctx().fonts.title, HeroFontSize(width, name));
        const float height = ImGui::CalcTextSize(name, nullptr, false, width).y;
        ImGui::PopFont();
        return type::Body + space::S + height;
    }

    void HeroHeading(ImDrawList* draw, ImVec2 at, ImVec2 size, const char* series, const char* name)
    {
        PushText(TextStyle::Body, true);
        DrawText(draw, at, Col(color::Dim), series);
        PopText();
        float fontSize = HeroFontSize(size.x, name);
        // Shorter than the name needs (a phone's game page): a smaller size, as many lines or fewer.
        if (const float needed = HeroHeadingHeight(size.x, name); needed > size.y)
            fontSize *= std::max(size.y - type::Body - space::S, 1.0f) / (needed - type::Body - space::S);
        ImGui::PushFont(Ctx().fonts.title, fontSize);
        draw->AddText(ImGui::GetFont(), fontSize, ImVec2(at.x, at.y + type::Body + space::S), Col(color::Ink), name,
            nullptr, size.x);
        ImGui::PopFont();
    }

    void GuideStep(int number, const char* title, const char* note, float width, bool active)
    {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float lead = height::Normal + space::S, textWidth = width - lead;
        const ImVec2 centre(at.x + height::Normal / 2, at.y + height::Normal / 2);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (active)
            draw->AddCircleFilled(centre, height::Normal / 2, Col(Ctx().accent));
        else
            draw->AddCircle(centre, height::Normal / 2, Col(color::Edge), 0, stroke::Hairline);
        const std::string value = std::to_string(number);
        PushText(TextStyle::Label, true);
        DrawText(draw,
            ImVec2(centre.x - ImGui::CalcTextSize(value.c_str()).x / 2, centre.y - CapMiddle(TextStyle::Label, true)),
            Col(active ? InkOn(Ctx().accent, color::OnAccent) : color::InkSoft), value.c_str());
        PopText();
        ImGui::SetCursorScreenPos(ImVec2(at.x + lead, at.y));
        Text(TextStyle::Label, title, color::Ink, textWidth, true);
        const float titleH = ImGui::GetItemRectSize().y;
        ImGui::SetCursorScreenPos(ImVec2(at.x + lead, at.y + titleH + space::XXS));
        Text(TextStyle::Body, note, color::InkSoft, textWidth);
        const float h = std::max(height::Normal, titleH + space::XXS + ImGui::GetItemRectSize().y);
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy(ImVec2(width, h + space::XS));
    }
    // ---- Card ------------------------------------------------------------------------------------------------------

    namespace
    {
        // A rounded rectangle's outline in dashes (the empty seat's dashed ring, as a card's edge).
        void DashedRect(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, ImU32 color, float thickness)
        {
            constexpr float Dash = 6, Gap = 5;
            draw->PathRect(min, max, rounding);
            std::vector<ImVec2> path(draw->_Path.begin(), draw->_Path.end());
            draw->PathClear();
            if (path.empty())
                return;
            path.push_back(path.front());
            float along = 0; // into the current dash and its gap
            for (size_t i = 1; i < path.size(); i++)
            {
                const ImVec2 a = path[i - 1], b = path[i];
                const float length = std::hypot(b.x - a.x, b.y - a.y);
                for (float t = 0; t < length;)
                {
                    const bool on = along < Dash;
                    const float step = std::min(length - t, (on ? Dash : Dash + Gap) - along);
                    if (on)
                    {
                        if (draw->_Path.Size == 0)
                            draw->PathLineTo(ImLerp(a, b, t / length));
                        draw->PathLineTo(ImLerp(a, b, (t + step) / length));
                    }
                    t += step;
                    along += step;
                    if (on && along >= Dash)
                        draw->PathStroke(color, 0, thickness);
                    if (along >= Dash + Gap)
                        along = 0;
                }
            }
            draw->PathStroke(color, 0, thickness);
        }
    }

    void BeginCard(const char* id, ImVec2 size, const CardOptions& options)
    {
        const Elevation& level = elevation::Card;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, options.dashed  ? IM_COL32(0, 0, 0, 0)
                                                : options.inset ? LauncherTheme::Rgb(color::Inset)
                                                                : LauncherTheme::Rgb(level.fill, level.fillAlpha));
        ImGui::PushStyleColor(ImGuiCol_Border, LauncherTheme::Rgb(options.edge != 0 ? options.edge : color::Hairline));
        const float rounding = options.panel ? radius::Panel : radius::Card;
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, rounding);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, options.inset || options.dashed ? 0.0f : level.border);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(options.padding, options.padding));
        ImGui::BeginChild(id, size,
            ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened |
                options.flags);
        ImGui::SetScrollX(0.0f);
        if (options.dashed)
        {
            // The child's clip leaves out half its padding: the edge is drawn with the whole window's.
            const ImVec2 min = ImGui::GetWindowPos(),
                         max(min.x + ImGui::GetWindowWidth(), min.y + ImGui::GetWindowHeight());
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect(min, max);
            const float half = stroke::Edge / 2;
            DashedRect(draw, ImVec2(min.x + half, min.y + half), ImVec2(max.x - half, max.y - half), rounding,
                Col(color::Edge), stroke::Edge);
            draw->PopClipRect();
        }
    }

    void EndCard()
    {
        ImGui::EndChild();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }

    // ---- Roomy child ---------------------------------------------------------------------------------------------------

    namespace
    {
        struct Roomy
        {
            float bleed;
            ImVec2 contentMin, contentMax; // where a plain child would have been (screen)
            ImVec2 parentMax, parentIdeal; // the parent's content extent before it
        };
        std::vector<Roomy> g_roomy;
    }

    void BeginRoomyChild(const char* id, ImVec2 size, ImGuiChildFlags flags, ImGuiWindowFlags windowFlags, float bleed)
    {
        const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
        const ImVec2 content(size.x > 0 ? size.x : std::max(1.0f, room.x + size.x),
            size.y > 0 ? size.y : std::max(1.0f, room.y + size.y));
        const ImGuiWindow* parent = ImGui::GetCurrentWindow();
        g_roomy.push_back(
            { bleed, at, ImVec2(at.x + content.x, at.y + content.y), parent->DC.CursorMaxPos, parent->DC.IdealMaxPos });
        ImGui::SetCursorScreenPos(ImVec2(at.x - bleed, at.y - bleed));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(bleed, bleed));
        ImGui::BeginChild(id, ImVec2(content.x + 2 * bleed, content.y + 2 * bleed),
            flags | ImGuiChildFlags_AlwaysUseWindowPadding, windowFlags);
        ImGui::PopStyleVar();
    }

    void EndRoomyChild()
    {
        ImGui::EndChild();
        const Roomy roomy = g_roomy.back();
        g_roomy.pop_back();
        // The parent lays out what follows as after a child of the content's size: SameLine beside the content, the next line
        // under it, and the parent's content no larger for the room round it.
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        window->DC.CursorPosPrevLine = ImVec2(roomy.contentMax.x, roomy.contentMin.y);
        window->DC.PrevLineSize.y = roomy.contentMax.y - roomy.contentMin.y;
        window->DC.CursorPos.y -= roomy.bleed;
        window->DC.CursorMaxPos = ImMax(roomy.parentMax, roomy.contentMax);
        window->DC.IdealMaxPos = ImMax(roomy.parentIdeal, roomy.contentMax);
    }

    // ---- ListRow ---------------------------------------------------------------------------------------------------

    bool ListRow(const char* title, const ListRowOptions& options)
    {
        const float h = options.exactHeight > 0
                            ? options.exactHeight
                            : std::max(options.minHeight, options.subtitle != nullptr ? height::Large : height::Normal);
        const float w = options.width < 0 ? ImGui::GetContentRegionAvail().x : options.width;
        const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + w, min.y + h);
        ImGui::BeginDisabled(options.disabled);
        const bool pressed = Hit(title, ImVec2(w, h));
        State state = ItemState(options.disabled);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (options.selected || state.hovered || state.pressed)
            draw->AddRectFilled(min, max,
                Col(state.pressed   ? color::RaisedPressed
                    : state.hovered ? color::RaisedHover
                                    : color::Raised),
                radius::Control);
        if (options.selected) // a hairline round it, and the bar on its left edge, away from its corners
        {
            draw->AddRect(min, max, Col(color::Hairline), radius::Control, 0, stroke::Hairline);
            const float inset = std::min(float(space::S), h / 4);
            draw->AddRectFilled(ImVec2(min.x, min.y + inset), ImVec2(min.x + stroke::Selection, max.y - inset),
                Col(options.selectedColor != 0 ? options.selectedColor : color::Selected), stroke::Selection / 2);
        }

        // The leading column (an icon, or the caller's image), centred in `leadWidth` when the list gives one: the titles of a
        // list's rows then start on one edge.
        float x = min.x + space::S, right = max.x - space::S;
        const float mid = std::round((min.y + max.y) / 2);
        if (options.icon != Icon::None)
        {
            const float slot = std::max(icon::Normal, options.leadWidth);
            DrawIcon(draw, options.icon, ImVec2(x + slot / 2, mid), icon::Normal, Col(color::InkSoft));
            x += slot + space::S;
        }
        else if (options.dot != 0)
        {
            const float slot = std::max(icon::Small, options.leadWidth);
            draw->AddCircleFilled(ImVec2(x + slot / 2, min.y + h / 2), space::XXS, Col(options.dot));
            x += slot + space::S;
        }
        else if (options.image)
        {
            const float slot = std::max(options.imageWidth, options.leadWidth);
            options.image(draw, ImVec2(x + std::round((slot - options.imageWidth) / 2), min.y + space::XXS),
                ImVec2(options.imageWidth, h - 2 * space::XXS));
            x += slot + space::S;
        }
        else if (options.leadWidth > 0)
            x += options.leadWidth + space::S;
        if (options.chevron)
        {
            DrawIcon(draw, Icon::ChevronRight, ImVec2(right - icon::Small / 2, mid), icon::Small, Col(color::Dim));
            right -= icon::Small + space::S;
        }
        // One line: the title's capitals centred on the row. Two: the title and the subtitle as one block centred on it.
        const TextStyle titleStyle = options.titleStyle;
        const TextStyle subtitleStyle = options.subtitleStyle;
        const bool titleBold = options.subtitle != nullptr;
        const float gap = space::XXS;
        const float titleTop =
            options.subtitle != nullptr
                ? std::round(
                      mid - (CapTop(titleStyle, titleBold) + SizeOf(titleStyle) + gap + Baseline(subtitleStyle)) / 2)
                : std::round(mid - CapMiddle(titleStyle, titleBold));
        const float baseline = titleTop + Baseline(titleStyle, titleBold);
        if (options.trailing != nullptr)
        {
            // On the title's baseline on a row of one line, else centred on the row.
            PushText(TextStyle::Caption);
            ImVec2 text = ImGui::CalcTextSize(options.trailing);
            const float y = options.subtitle != nullptr ? std::round(mid - CapMiddle(TextStyle::Caption))
                                                        : baseline - Baseline(TextStyle::Caption);
            DrawText(draw, ImVec2(right - text.x, y), Col(color::InkSoft), options.trailing);
            right -= text.x + space::S;
            PopText();
        }
        // The title (and subtitle) cut with "..." before the trailing part, never under it.
        const float room = right - x;
        const unsigned titleInk = options.dim ? color::Dim : color::Ink;
        // Smaller (down to Caption) before it is cut, on its baseline: SuperChargers Racing beside its logo.
        const float titleSize = std::min(SizeOf(titleStyle),
            std::floor(
                std::max(type::Caption, FitSize(FontOf(titleStyle, titleBold), SizeOf(titleStyle), title, room))));
        ImGui::PushFont(FontOf(titleStyle, titleBold), titleSize);
        const std::string shown = Ellipsize(title, room);
        DrawText(draw, ImVec2(x, std::round(baseline - Baseline(titleStyle, titleBold, titleSize))), Col(titleInk),
            shown.c_str());
        ImGui::PopFont();
        bool cut = shown != title;
        if (options.subtitle != nullptr)
        {
            // The state's icon on the subtitle's line, centred on its capitals, at the title's left edge.
            const float subTop = titleTop + SizeOf(titleStyle) + gap;
            float subX = x;
            if (options.status != nullptr)
            {
                DrawStatusIcon(draw, *options.status,
                    options.statusIcon != Icon::None ? options.statusIcon : IconOf(*options.status),
                    ImVec2(x + icon::Small / 2, std::round(subTop + CapMiddle(TextStyle::Caption))), icon::Small);
                subX += icon::Small + space::XXS;
            }
            PushText(subtitleStyle);
            const std::string subtitle = Ellipsize(options.subtitle, room - (subX - x));
            DrawText(draw, ImVec2(subX, subTop), Col(color::Dim), subtitle.c_str());
            PopText();
            cut |= subtitle != options.subtitle;
        }
        if (options.progress >= 0)
        {
            // Under the text's column, on the row's bottom edge: across the whole row it looked too long, close under
            // the subtitle it read as its underline.
            const float barLeft = x, barRight = max.x - space::S, y = max.y - stroke::Selection;
            draw->AddRectFilled(ImVec2(barLeft, y), ImVec2(barRight, y + stroke::Selection), Col(color::Hairline),
                stroke::Selection / 2);
            const float fill = std::floor(barLeft + (barRight - barLeft) * std::min(options.progress, 1.0f));
            if (fill > barLeft)
                draw->AddRectFilled(ImVec2(barLeft, y),
                    ImVec2(std::max(fill, barLeft + stroke::Selection), y + stroke::Selection),
                    Col(options.progressColor != 0 ? options.progressColor : color::AccentFill), stroke::Selection / 2);
        }
        ImGui::EndDisabled();
        FocusRingIf(state, radius::Control);
        if (options.cutTip && cut && WantsTooltip(state))
            Bubble(
                options.subtitle != nullptr ? (std::string(title) + "\n" + options.subtitle).c_str() : title, min, max);
        return pressed && !options.disabled;
    }

    // ---- Settings rows ---------------------------------------------------------------------------------------------

    bool BeginSettings(const char* id, float controlWidth, float secondWidth)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(space::XXS, space::S));
        ImGui::PushStyleColor(ImGuiCol_TableBorderLight, LauncherTheme::Rgb(color::Hairline, 110));
        // NoClip: a control at a column's edge keeps its whole focus ring (a column clips 4 points past its content, the ring
        // reaches 6).
        const bool open = ImGui::BeginTable(id, secondWidth > 0 ? 3 : 2,
            ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoClip);
        if (!open)
        {
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            return false;
        }
        // A weight of its own: with SizingStretchProp, ImGui derives it from the width measured so far, 0 / 0 on the
        // first frame (a NaN that reached the window sizes; found by the sanitizer build).
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        if (secondWidth > 0)
        {
            ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthFixed, controlWidth);
            ImGui::TableSetupColumn("second", ImGuiTableColumnFlags_WidthFixed, secondWidth);
        }
        else
            ImGui::TableSetupColumn(
                "control", ImGuiTableColumnFlags_WidthFixed, std::max(controlWidth, float(height::SettingControl)));
        return true;
    }

    namespace
    {
        // The row being drawn: its label waits until its control is drawn, to be centred on it.
        struct PendingLabel
        {
            bool open = false;
            std::string label, hint, note;
            float controlTop = 0;
            float controlX = 0; // the control column's left edge
            bool grouped = false; // AlignRight placed a group: its controls stay where they are put
            std::function<void(ImDrawList*, ImVec2)> picture;
        };
        PendingLabel g_row;

        float LabelBlockHeight(const char* hint, float width)
        {
            return SizeOf(TextStyle::Body) +
                   (hint != nullptr ? space::XXS + TextSize(TextStyle::Caption, hint, nullptr, false, width).y : 0);
        }

        // From the label's capitals to the hint's last baseline: what is centred.
        float LabelInk(const char* hint, float width)
        {
            return LabelBlockHeight(hint, width) - CapTop(TextStyle::Body) -
                   (SizeOf(TextStyle::Caption) - Baseline(TextStyle::Caption));
        }

        constexpr float PictureRoom = height::Normal + space::S;

        // The label (and its note, its hint) in the first column, centred on what the second column holds: one line's
        // capitals on its middle, a label and its hint as a block.
        void FlushSettingRow()
        {
            if (!g_row.open)
                return;
            g_row.open = false;
            const float controlBottom =
                std::max(g_row.controlTop, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y);
            const float centre = (g_row.controlTop + controlBottom) / 2;
            ImGui::TableSetColumnIndex(0);
            ImVec2 at = ImGui::GetCursorScreenPos();
            float width = ImGui::GetContentRegionAvail().x;
            if (g_row.picture)
            {
                g_row.picture(ImGui::GetWindowDrawList(), ImVec2(at.x, std::round(centre - height::Normal / 2)));
                at.x += PictureRoom;
                width -= PictureRoom;
            }
            const char* hint = g_row.hint.empty() ? nullptr : g_row.hint.c_str();
            const float top = hint != nullptr ? std::round(centre - LabelInk(hint, width) / 2 - CapTop(TextStyle::Body))
                                              : std::round(centre - CapMiddle(TextStyle::Body));
            ImDrawList* draw = ImGui::GetWindowDrawList();
            PushText(TextStyle::Body);
            const std::string label = Ellipsize(g_row.label.c_str(), width);
            DrawText(draw, ImVec2(at.x, top), Col(color::Ink), label.c_str());
            const float labelEnd = at.x + ImGui::CalcTextSize(label.c_str()).x;
            PopText();
            if (!g_row.note.empty()) // on the label's baseline
            {
                PushText(TextStyle::Caption);
                DrawText(draw,
                    ImVec2(labelEnd + space::XS, top + Baseline(TextStyle::Body) - Baseline(TextStyle::Caption)),
                    Col(color::Dim), g_row.note.c_str());
                PopText();
            }
            float bottom = top + SizeOf(TextStyle::Body);
            if (hint != nullptr) // drawn, not an item: a table lowers a row's text items to its controls' text baseline
            {
                PushText(TextStyle::Caption);
                draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(at.x, bottom + space::XXS),
                    Col(color::Dim), hint, nullptr, width);
                bottom += space::XXS + ImGui::CalcTextSize(hint, nullptr, false, width).y;
                PopText();
            }
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(0, std::max(0.0f, bottom - at.y))); // the row is as tall as the label needs
        }
    }

    void SettingRow(
        const char* label, const char* hint, const char* note, std::function<void(ImDrawList*, ImVec2 at)> picture)
    {
        FlushSettingRow();
        ImGui::TableNextRow(ImGuiTableRowFlags_None, height::Large);
        ImGui::TableSetColumnIndex(0);
        const float block = LabelBlockHeight(hint, ImGui::GetContentRegionAvail().x - (picture ? PictureRoom : 0));
        ImGui::TableSetColumnIndex(1);
        // A label taller than a control (a hint on two lines) moves the control down to its middle.
        const float lower = std::max(0.0f, std::round((block - height::Normal) / 2));
        if (lower > 0)
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + lower);
        g_row = { true, label, hint != nullptr ? hint : "", note != nullptr ? note : "", ImGui::GetCursorScreenPos().y,
            ImGui::GetCursorScreenPos().x, false, std::move(picture) };
    }

    namespace
    {
        void MoveRight(float width)
        {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width));
        }
    }

    void SettingControl(float width)
    {
        if (g_row.open && !g_row.grouped && ImGui::TableGetColumnIndex() == 1 &&
            std::abs(ImGui::GetCursorScreenPos().x - g_row.controlX) < 0.5f)
            MoveRight(width);
    }

    void AlignRight(float width)
    {
        if (g_row.open)
            g_row.grouped =
                true; // a group as wide as the column starts on its left edge: its first button must not move again
        MoveRight(width);
    }

    void EndSettings()
    {
        FlushSettingRow();
        ImGui::EndTable();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    // ---- SectionHeader ---------------------------------------------------------------------------------------------

    bool BeginDisclosure(const char* id, const char* title, bool* open, const DisclosureOptions& options)
    {
        ImGui::PushID(id);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        // As high as a settings row: its control and the table's padding above and under it.
        const float rowH = std::max(height::Large, height::Normal + 2 * space::S);
        const ImVec2 max(min.x + width, min.y + rowH);
        const float chevronX = max.x - height::Normal;
        const float actionW = options.action != nullptr ? ButtonWidth(options.action, options.actionOptions) : 0;
        const float actionX = chevronX - actionW;
        // The focus's stop ends before the action, so the pad reaches both; the chevron is the pointer's twin of the row.
        const float stopEnd = options.action != nullptr ? actionX - space::S : max.x;
        if (options.divider)
            draw->AddLine(min, ImVec2(max.x, min.y), Col(color::Hairline, 110 / 255.0f), stroke::Hairline);
        ImGui::BeginDisabled(options.disabled);
        bool toggled = Hit("##row", ImVec2(stopEnd - min.x, rowH));
        if (options.reveal)
            ImGui::ScrollToItem(ImGuiScrollFlags_AlwaysCenterY);
        State state = ItemState(options.disabled);
        if (options.action != nullptr)
        {
            ImGui::SetCursorScreenPos(ImVec2(chevronX, min.y));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            toggled |= ImGui::InvisibleButton("##chevron", ImVec2(max.x - chevronX, rowH));
            state.hovered |= ImGui::IsItemHovered();
            ImGui::PopItemFlag();
        }
        if (toggled)
            *open = !*open;
        if (state.hovered || state.pressed)
            draw->AddRectFilled(ImVec2(min.x - space::XS, min.y), ImVec2(max.x + space::XS, max.y),
                Col(state.pressed ? color::RaisedPressed : color::RaisedHover, 0.55f), radius::Control);
        const float mid = std::round((min.y + max.y) / 2), x = min.x; // a settings row's label edge
        const float room = stopEnd - space::XS - x - (options.action != nullptr ? 0 : height::Normal);
        const float block = options.summary != nullptr ? CapTop(TextStyle::Body) + SizeOf(TextStyle::Body) +
                                                             space::XXS + Baseline(TextStyle::Caption)
                                                       : 0;
        const float top =
            options.summary != nullptr ? std::round(mid - block / 2) : std::round(mid - CapMiddle(TextStyle::Body));
        PushText(TextStyle::Body); // a settings row's label: the same weight
        DrawText(draw, ImVec2(x, top), Col(color::Ink), Ellipsize(title, room).c_str());
        PopText();
        if (options.summary != nullptr)
        {
            PushText(TextStyle::Caption);
            DrawText(draw, ImVec2(x, top + SizeOf(TextStyle::Body) + space::XXS), Col(color::Dim),
                Ellipsize(options.summary, room).c_str());
            PopText();
        }
        DrawIcon(draw, *open ? Icon::ChevronDown : Icon::ChevronRight, ImVec2(chevronX + height::Normal / 2, mid),
            icon::Normal, Col(color::InkSoft));
        if (state.focused)
        {
            const float out = focus::Offset + focus::Width / 2; // the ring stays in the row: the rows touch
            FocusRing(ImVec2(min.x, min.y + out), ImVec2(stopEnd, max.y - out), radius::Control);
        }
        if (options.action != nullptr)
        {
            ImGui::SetCursorScreenPos(ImVec2(actionX, mid - height::Normal / 2));
            if (Button(options.action, options.actionOptions) && options.actionPressed != nullptr)
                *options.actionPressed = true;
        }
        ImGui::EndDisabled();
        ImGui::SetCursorScreenPos(ImVec2(min.x, max.y));
        ImGui::Dummy(ImVec2(width, 0));
        if (!*open || options.disabled)
        {
            ImGui::PopID();
            return false;
        }
        // No indent: what is unfolded lines up under the title and with the settings rows around it.
        ImGui::BeginGroup();
        return true;
    }

    void EndDisclosure()
    {
        ImGui::EndGroup();
        ImGui::Dummy(ImVec2(0, space::S));
        ImGui::PopID();
    }

    void SectionHeader(const char* title, const char* subtitle, bool divider)
    {
        if (divider)
        {
            ImGui::Dummy(ImVec2(0, space::XS));
            ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, at.y + 0.5f),
                ImVec2(at.x + ImGui::GetContentRegionAvail().x, at.y + 0.5f), Col(color::Hairline), stroke::Hairline);
            ImGui::Dummy(ImVec2(0, space::M - ImGui::GetStyle().ItemSpacing.y));
        }
        Text(TextStyle::Title, title, color::Ink, -1);
        if (subtitle != nullptr)
        {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + space::XXS);
            Text(TextStyle::Caption, subtitle, color::Dim);
        }
    }

    // ---- Modal -----------------------------------------------------------------------------------------------------

    namespace
    {
        float ModalWidth(ModalSize size)
        {
            float wanted = size == ModalSize::Small ? 480.0f : size == ModalSize::Large ? 880.0f : 680.0f;
            return std::min(wanted, ImGui::GetIO().DisplaySize.x - 2 * space::XL);
        }
        constexpr int ModalVars = 4, ModalColors = 3;
        std::vector<std::string> g_modalBack;
    }

    bool BeginModal(const char* id, const char* title, bool* open, ModalSize size)
    {
        if (!*open)
        {
            if (ImGui::IsPopupOpen(id))
            {
                // Closed from outside: the popup goes with it.
                if (ImGui::BeginPopupModal(id))
                {
                    ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
            }
            return false;
        }
        if (!ImGui::IsPopupOpen(id))
            ImGui::OpenPopup(id);
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowSize(ImVec2(ModalWidth(size), 0));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(display.x, display.y - 2 * space::XL));
        ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::L, space::L));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, radius::Panel);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, elevation::Overlay.border);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::S, space::S));
        ImGui::PushStyleColor(
            ImGuiCol_PopupBg, LauncherTheme::Rgb(elevation::Overlay.fill, elevation::Overlay.fillAlpha));
        ImGui::PushStyleColor(ImGuiCol_Border, LauncherTheme::Rgb(color::Hairline));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, LauncherTheme::Rgb(color::Scrim, elevation::ScrimAlpha));
        const bool shown = ImGui::BeginPopupModal(id, nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleColor(ModalColors);
        ImGui::PopStyleVar(ModalVars);
        if (!shown)
        {
            *open = false;
            return false;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space::S, space::S));
        g_modalBack.emplace_back(Tr("Close"));
        // The title, and the cross at the top right.
        const float cross = height::Normal, top = ImGui::GetCursorPosY();
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x - cross - space::S + ImGui::GetCursorPosX());
        Text(TextStyle::Title, title, color::Ink, -1);
        ImGui::PopTextWrapPos();
        const float below = ImGui::GetCursorPosY();
        // On the title's capitals; the pointer's only (B and Escape close a dialog): the keyboard's and the pad's first stop is
        // the dialog's content or its action, never the cross.
        ImGui::SetCursorPos(ImVec2(
            ImGui::GetWindowWidth() - space::L - cross, std::round(top + CapMiddle(TextStyle::Title) - cross / 2)));
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        const bool closed = IconButton("##close", Icon::Cross, Tr("Close"));
        ImGui::PopItemFlag();
        if (closed)
        {
            *open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetCursorPosY(std::max(below, ImGui::GetCursorPosY()));
        // B / Escape close it, unless a field or a list inside it answers first.
        if (!ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        {
            *open = false;
            ImGui::CloseCurrentPopup();
        }
        return true;
    }

    ModalResult ModalActions(bool* open, const char* confirm, const char* cancel, ModalKind kind, bool canConfirm)
    {
        g_modalBack.back() = cancel;
        ModalResult result = ModalResult::None;
        ImGui::Dummy(ImVec2(0, space::XS));
        ButtonOptions cancelOptions;
        ButtonOptions confirmOptions;
        confirmOptions.kind = kind == ModalKind::Danger ? ButtonKind::Danger : ButtonKind::Primary;
        confirmOptions.disabled = !canConfirm;
        float width = ButtonWidth(cancel, cancelOptions) +
                      (confirm != nullptr ? space::S + ButtonWidth(confirm, confirmOptions) : 0);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width));
        if (Button(cancel, cancelOptions))
            result = ModalResult::Cancel;
        if ((kind == ModalKind::Danger || confirm == nullptr || !canConfirm) && ImGui::IsWindowAppearing())
            ImGui::SetItemDefaultFocus();
        if (confirm != nullptr)
        {
            ImGui::SameLine(0, space::S);
            if (Button(confirm, confirmOptions))
                result = ModalResult::Confirm;
            if (kind != ModalKind::Danger && canConfirm && ImGui::IsWindowAppearing())
                ImGui::SetItemDefaultFocus();
        }
        if (result != ModalResult::None)
        {
            *open = false;
            ImGui::CloseCurrentPopup();
        }
        return result;
    }

    float ModalLegendHeight()
    {
        return Ctx().glyphs == Glyphs::Keyboard ? 0.0f : height::Normal + space::XS + 2 * space::S;
    } // the legend, its gap, and the two item spacings round it

    void EndModal(const char* back)
    {
        // While a pad is in use the dialog says what its buttons are (A presses the focused one, B closes it); one under a
        // question it asks (the sheet under "Move to the trash?") leaves the legend to that one.
        ImGuiContext& g = *ImGui::GetCurrentContext();
        const bool top = g.OpenPopupStack.Size == 0 || g.OpenPopupStack.back().Window == nullptr ||
                         g.OpenPopupStack.back().Window->RootWindow == ImGui::GetCurrentWindow()->RootWindow;
        if (Ctx().glyphs != Glyphs::Keyboard)
        {
            ImGui::Dummy(ImVec2(0, space::XS));
            if (top)
                PageLegend(back != nullptr ? back : g_modalBack.back().c_str());
            else
                ImGui::Dummy(
                    ImVec2(0, height::Normal)); // its room kept: the dialog doesn't change size under the question
        }
        g_modalBack.pop_back();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    ModalResult ConfirmDialog(const char* id, const char* title, const char* body, const char* confirm,
        const char* cancel, bool* open, ModalKind kind)
    {
        const bool wasOpen = *open;
        if (!BeginModal(id, title, open, ModalSize::Small))
            return wasOpen ? ModalResult::Cancel : ModalResult::None;
        Text(TextStyle::Body, body, color::InkSoft);
        ModalResult result = ModalActions(open, confirm, cancel, kind);
        if (!*open && result == ModalResult::None)
            result = ModalResult::Cancel; // the cross, B or Escape
        EndModal();
        return result;
    }

    // ---- Menu ------------------------------------------------------------------------------------------------------

    namespace
    {
        // "MENL", "MENT", "MENR", "MEND", "MENZ": the opener's rectangle and the side asked, by the menu's id
        constexpr ImGuiID AnchorLeft = 0x4D454E4C, AnchorTop = 0x4D454E54, AnchorRight = 0x4D454E52,
                          AnchorBottom = 0x4D454E44, AnchorSide = 0x4D454E5A;
        constexpr int SideRight = 1, SideAbove = 2;
        constexpr const char* MenuHasIcons = "##menuicons"; // in the menu's own storage

        // Before the menu's window begins: as wide as its opener, on the side asked or the other one when that lacks
        // room, and inside the window.
        void PlaceMenu(ImGuiID key)
        {
            ImGuiStorage* storage = ImGui::GetStateStorage();
            const ImVec2 min(storage->GetFloat(key ^ AnchorLeft), storage->GetFloat(key ^ AnchorTop)),
                max(storage->GetFloat(key ^ AnchorRight), storage->GetFloat(key ^ AnchorBottom));
            const int side = storage->GetInt(key ^ AnchorSide);
            const ImGuiViewport* view = ImGui::GetMainViewport();
            const ImVec2 from(view->WorkPos.x + space::XS, view->WorkPos.y + space::XS),
                to(view->WorkPos.x + view->WorkSize.x - space::XS, view->WorkPos.y + view->WorkSize.y - space::XS);
            const ImVec2 most(std::max(1.0f, to.x - from.x), std::max(1.0f, to.y - from.y));
            ImGui::SetNextWindowSizeConstraints(ImVec2(std::clamp(max.x - min.x, 1.0f, most.x), 0), most);
            char name[24];
            ImFormatString(name, sizeof(name), "##Popup_%08x", key);
            ImGuiWindow* window = ImGui::FindWindowByName(name);
            // Not known on the menu's first frame, which is not shown.
            const ImVec2 size =
                window != nullptr && window->WasActive ? ImGui::CalcWindowNextAutoFitSize(window) : ImVec2(0, 0);
            const float below = max.y + space::XS, above = min.y - space::XS - size.y;
            const bool fitsBelow = below + size.y <= to.y, fitsAbove = above >= from.y;
            const bool up = side & SideAbove ? fitsAbove || !fitsBelow : !fitsBelow && fitsAbove;
            const float x = side & SideRight ? max.x - size.x : min.x;
            ImGui::SetNextWindowPos(ImVec2(std::max(from.x, std::min(x, to.x - size.x)),
                std::max(from.y, std::min(up ? above : below, to.y - size.y))));
        }
    }

    void OpenMenu(const char* id, MenuAnchor anchor)
    {
        ImGuiStorage* storage = ImGui::GetStateStorage();
        const ImGuiID key = ImGui::GetID(id);
        const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        storage->SetFloat(key ^ AnchorLeft, min.x);
        storage->SetFloat(key ^ AnchorTop, min.y);
        storage->SetFloat(key ^ AnchorRight, max.x);
        storage->SetFloat(key ^ AnchorBottom, max.y);
        storage->SetInt(key ^ AnchorSide, (anchor.alignRight ? SideRight : 0) | (anchor.above ? SideAbove : 0));
        ImGui::OpenPopup(id);
    }

    bool BeginMenu(const char* id)
    {
        if (ImGui::IsPopupOpen(id))
            PlaceMenu(ImGui::GetID(id));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space::XS, space::XS));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, radius::Control);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, elevation::Raised.border);
        ImGui::PushStyleColor(
            ImGuiCol_PopupBg, LauncherTheme::Rgb(elevation::Raised.fill, elevation::Raised.fillAlpha));
        ImGui::PushStyleColor(ImGuiCol_Border, LauncherTheme::Rgb(color::Hairline));
        const bool open = ImGui::BeginPopup(id);
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        if (open)
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, space::XXS / 2));
        return open;
    }

    // A row of a Select's list: the text at the left, the check at the right, the same fill and outline.
    bool MenuItem(const char* label, const MenuItemOptions& options)
    {
        const char* end = LabelEnd(label);
        // A menu with an icon keeps its room on every row (the labels align); one without has none.
        ImGuiStorage* storage = ImGui::GetStateStorage();
        const ImGuiID iconsKey = ImGui::GetCurrentWindow()->GetID(MenuHasIcons);
        if (options.icon != Icon::None)
            storage->SetBool(iconsKey, true);
        const float lead = space::S + (storage->GetBool(iconsKey) ? icon::Small + space::XS : 0);
        const float natural = lead + TextSize(TextStyle::Body, label, end).x + space::S + icon::Small + space::S;
        const float w = std::max(ImGui::GetContentRegionAvail().x, std::ceil(natural));
        const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + w, min.y + height::Normal);
        ImGui::BeginDisabled(options.disabled);
        const bool pressed = Hit(label, ImVec2(w, height::Normal)) && !options.disabled;
        const State state = ItemState(options.disabled);
        ImGui::EndDisabled(); // a disabled row is dimmed by its ink, as in a Select
        if (options.checked && ImGui::IsWindowAppearing())
            ImGui::SetItemDefaultFocus();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (options.checked || state.hovered || state.pressed)
            draw->AddRectFilled(min, max,
                Col(state.pressed   ? color::RaisedPressed
                    : state.hovered ? color::RaisedHover
                                    : color::InsetActive),
                radius::Control);
        if (state.focused) // inside the row: the rows touch
            draw->AddRect(min, max, Col(Ctx().accent), radius::Control, 0, focus::Width);
        const unsigned ink = options.disabled ? color::Dim : options.danger ? color::Danger : color::Ink;
        const float mid = std::round((min.y + max.y) / 2);
        if (options.icon != Icon::None)
            DrawIcon(draw, options.icon, ImVec2(min.x + space::S + icon::Small / 2, mid), icon::Small, Col(ink));
        PushText(TextStyle::Body);
        DrawText(draw, ImVec2(min.x + lead, std::round(mid - CapMiddle(TextStyle::Body))), Col(ink), label, end);
        PopText();
        if (options.checked)
            DrawIcon(
                draw, Icon::Check, ImVec2(max.x - space::S - icon::Small / 2, mid), icon::Small, Col(Ctx().accent));
        if (pressed)
            ImGui::CloseCurrentPopup();
        return pressed;
    }

    void MenuSeparator()
    {
        ImVec2 at = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(w, space::XS));
        ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x + space::XS, at.y + space::XS / 2),
            ImVec2(at.x + w - space::XS, at.y + space::XS / 2), Col(color::Hairline), stroke::Hairline);
    }

    void EndMenu()
    {
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    // ---- Tooltip, EmptyState ---------------------------------------------------------------------------------------

    void Tooltip(const char* text)
    {
        if (WantsTooltip(ItemState()))
            Bubble(text, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    }

    bool EmptyState(Icon icon, const char* line, const char* action)
    {
        const float width = ImGui::GetContentRegionAvail().x, x = ImGui::GetCursorPosX();
        ImGui::Dummy(ImVec2(0, space::XL));
        ImVec2 at = ImGui::GetCursorScreenPos();
        DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(at.x + width / 2, at.y + space::XXL / 2), icon::Large,
            Col(color::Dim));
        ImGui::Dummy(ImVec2(0, space::XXL + space::XS));
        const float wrap = std::min(width, 420.0f);
        ImVec2 text = TextSize(TextStyle::Body, line, nullptr, false, wrap);
        ImGui::SetCursorPosX(x + (width - text.x) / 2);
        Text(TextStyle::Body, line, color::InkSoft, wrap);
        bool pressed = false;
        if (action != nullptr)
        {
            ImGui::Dummy(ImVec2(0, space::XS));
            ButtonOptions options;
            options.kind = ButtonKind::Primary;
            ImGui::SetCursorPosX(x + (width - ButtonWidth(action, options)) / 2);
            pressed = Button(action, options);
        }
        ImGui::Dummy(ImVec2(0, space::XL));
        return pressed;
    }
}
