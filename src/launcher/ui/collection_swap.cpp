// Swap halves: the carousel that mixes a swapper's halves, from its sheet or from Add a figure (docs/collection_ui.md,
// "Swappers"). Nothing is written until Confirm.
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/launcher_ui.h"
#include <imgui_internal.h> // SetKeyOwner
#include <algorithm>

namespace launcher_ui
{
    using collection::Figure;
    using collection::Toy;

    std::string ApplySwap(const std::string& top, const std::string& bottom, const SwapHalf& newTop,
        const SwapHalf& newBottom, std::string* error)
    {
        const bool topChanged = newTop.path.empty() || newTop.path != top;
        const bool bottomChanged = newBottom.path.empty() || newBottom.path != bottom;
        if (!topChanged && !bottomChanged)
            return top;
        const auto fail = [&](const char* why) {
            if (error != nullptr)
                *error = why;
            return std::string();
        };
        if (newTop.path.empty() && newBottom.path.empty())
        {
            std::string made =
                collection::CreateSwapper(newTop.type, newBottom.type, newTop.variant, newBottom.variant).top;
            return made.empty() ? fail("the figure can't be created") : made;
        }
        std::vector<std::string> made;
        const auto take = [&](const SwapHalf& half) {
            if (!half.path.empty())
                return half.path;
            const Toy* toy = collection::Catalogue::Get().Find(half.type);
            std::string path = toy == nullptr
                                   ? std::string()
                                   : collection::Create(half.type,
                                         half.variant != 0 ? half.variant : collection::StandardVariant(*toy));
            if (!path.empty())
                made.push_back(path);
            return path;
        };
        const std::string t = topChanged ? take(newTop) : top, b = bottomChanged ? take(newBottom) : bottom;
        bool done = false;
        if (t.empty() || b.empty())
            fail("the figure can't be created");
        else if (topChanged && bottomChanged)
            done = collection::Pair(t, b, error);
        else
            done = collection::ChangeHalf(topChanged ? b : t, topChanged ? t : b, error);
        if (done)
            return t;
        for (const std::string& path : made)
            collection::Delete(path);
        return {};
    }

    namespace
    {
        // The 16 tops (side 0) or bottoms (side 1), in the catalogue's order.
        std::vector<const Toy*> SwapToys(int side)
        {
            std::vector<const Toy*> toys;
            for (const Toy& toy : collection::Catalogue::Get().Toys())
                if (toy.category == (side == 0 ? collection::Category::SwapTop : collection::Category::SwapBottom))
                    toys.push_back(&toy);
            return toys;
        }

        // A new half as a figure, for the names and pictures the owned ones use.
        Figure NewHalf(const SwapHalf& half)
        {
            Figure figure;
            figure.type = half.type;
            figure.variant = half.variant;
            figure.toy = collection::Catalogue::Get().Find(half.type);
            figure.variantInfo = collection::Catalogue::Get().Describe(figure.toy, half.variant);
            return figure;
        }
    }

    void CollectionPage::OpenSwap(
        const std::string& top, const std::string& bottom, SwapHalf topPick, SwapHalf bottomPick, bool fromAdd)
    {
        m_swap = { true, fromAdd, top, bottom, { std::move(topPick), std::move(bottomPick) }, {} };
        // A half on its own opens with its matching half picked.
        for (int side = 0; side < 2; side++)
            if (m_swap.pick[side].path.empty() && m_swap.pick[side].type == 0)
                if (const Figure* other = m_model.Find(m_swap.pick[1 - side].path))
                    m_swap.pick[side] = SwapDefault(side, collection::MatchingHalf(other->type));
        std::copy(std::begin(m_swap.pick), std::end(m_swap.pick), std::begin(m_swap.shown));
    }

    std::string CollectionPage::SwapRefusal(const Figure& half) const
    {
        const collection::Card card = CardOf(half);
        if (card.Busy())
            return Tf("In use by {}", LiveGame(half));
        if (m_model.SeatOf(card.first->path) >= 0)
            return Tr("On the portal");
        if (collection::UntouchedStarter(half))
            return Tr("Untouched starter");
        return {};
    }

    // From the sheet: the half it opened on, else a copy of the player's on its own, else a new one. From Add: a new one.
    SwapHalf CollectionPage::SwapDefault(int side, uint16_t type) const
    {
        if (!m_swap.fromAdd)
        {
            if (const Figure* origin = m_model.Find(side == 0 ? m_swap.top : m_swap.bottom);
                origin != nullptr && origin->type == type)
                return { origin->path };
            for (const Figure& half : m_model.figures)
                if (half.type == type && !CardOf(half).Swapper() && SwapRefusal(half).empty())
                    return { half.path };
        }
        return { {}, type, 0 };
    }

    void CollectionPage::DrawSwap()
    {
        // The collection changed under it (a half deleted elsewhere): back to where it opened from.
        for (const std::string* path : { &m_swap.top, &m_swap.bottom, &m_swap.pick[0].path, &m_swap.pick[1].path })
            if (!path->empty() && m_model.Find(*path) == nullptr)
            {
                m_swap.open = false;
                return;
            }
        const auto half = [&](const SwapHalf& pick) {
            const Figure* owned = m_model.Find(pick.path);
            return owned != nullptr ? *owned : NewHalf(pick);
        };
        constexpr float PanelW = ui::height::SettingControl - ui::space::XL;
        const float bodyH =
            OverlayBody(4 * ui::height::Main + ui::height::Normal, 4 * ui::height::Main, 8 * ui::height::Main);
        const float leftW = ImGui::GetContentRegionAvail().x - PanelW - ui::space::S;

        // The joined picture: the last pair whose picture is ready stays while the next one loads.
        // Beside it, what Confirm gives: the swapper's name, its elements and its type, as its sheet's badges.
        ImGui::BeginGroup();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float art = std::clamp(bodyH - 2 * (ui::height::Large + ui::space::S) - ui::height::Small - ui::space::S,
            ui::height::Main, leftW / 2);
        const ImVec2 at(start.x + (leftW / 2 - art) / 2, start.y);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const Figure top = half(m_swap.pick[0]), bottom = half(m_swap.pick[1]);
        if (top.toy != nullptr && bottom.toy != nullptr &&
            !SwapperTexture(*top.toy, top.variant, *bottom.toy, bottom.variant).pending)
            std::copy(std::begin(m_swap.pick), std::end(m_swap.pick), std::begin(m_swap.shown));
        const Figure shownTop = half(m_swap.shown[0]), shownBottom = half(m_swap.shown[1]);
        if (!DrawSwapper(draw, shownTop.toy, shownTop.variant, shownBottom.toy, shownBottom.variant, at, art) &&
            shownTop.toy != nullptr)
        {
            // No joined picture from a disc: the top, the bottom small in a corner.
            DrawPicture(draw, shownTop.toy, shownTop.Kind(), shownTop.variant, at, art);
            DrawBottom(draw, shownBottom, ImVec2(at.x + art * 2 / 3, at.y + art * 2 / 3), art / 3);
        }
        if (top.toy != nullptr && bottom.toy != nullptr)
        {
            const collection::Card card{ &top, &bottom };
            const float textX = start.x + leftW / 2 + ui::space::S, textW = start.x + leftW - textX;
            const float nameY = at.y + art / 2 - ui::type::Body - ui::space::XS;
            PutText(draw, ImVec2(textX, nameY), ui::TextStyle::Body, true, ui::color::Ink,
                WithoutHalf(collection::CardName(card)), textW);
            ImGui::SetCursorScreenPos(ImVec2(textX, nameY + ui::type::Body + ui::space::XS));
            ImGui::BeginGroup(); // the badges' wrapped lines start at the text's left
            DrawSheetBadges(card, textW);
            ImGui::EndGroup();
            ImGui::SetCursorScreenPos(start);
        }
        ImGui::Dummy(ImVec2(leftW, art + ui::space::S));
        DrawSwapRow(0, leftW);
        DrawSwapRow(1, leftW);
        // The bottom of the top's character, by the same rule as a spin.
        const uint16_t matching = collection::MatchingHalf(top.type);
        ui::ButtonOptions original;
        original.kind = ui::ButtonKind::Secondary;
        original.size = ui::Size::Small;
        original.disabled = matching == 0 || bottom.type == matching;
        original.tooltip = Tr("The bottom that goes with this top");
        if (ui::Button(Tr("Original bottom"), original))
            m_swap.pick[1] = SwapDefault(1, matching);
        ImGui::EndGroup();

        // The exact halves to take, both sides: the player's copies, then a new one in each version.
        ImGui::SameLine(0, ui::space::S);
        if (std::exchange(m_sheetTop, false))
            ImGui::SetNextWindowScroll(ImVec2(0.0f, 0.0f));
        ui::BeginCard("##swapchoices", ImVec2(PanelW, bodyH), { .padding = ui::space::XS });
        DrawSwapChoices(0);
        DrawSwapChoices(1);
        ui::EndCard();

        // A swapper a half is taken from without getting one back keeps its other half on its own: said before Confirm.
        const bool topChanged = m_swap.pick[0].path.empty() || m_swap.pick[0].path != m_swap.top;
        const bool bottomChanged = m_swap.pick[1].path.empty() || m_swap.pick[1].path != m_swap.bottom;
        const bool both = topChanged && bottomChanged;
        bool refused = false;
        std::string warning;
        for (int side = 0; side < 2; side++)
        {
            const Figure* taken = m_model.Find(m_swap.pick[side].path);
            if (taken == nullptr || !(side == 0 ? topChanged : bottomChanged))
                continue;
            refused = refused || !SwapRefusal(*taken).empty();
            const collection::Card card = CardOf(*taken);
            const Figure* other = !card.Swapper() ? nullptr : card.first == taken ? card.second : card.first;
            const std::string& kept = side == 0 ? m_swap.bottom : m_swap.top;
            if (other != nullptr && (both ? other->path != m_swap.pick[1 - side].path : kept.empty()))
                warning += (warning.empty() ? "" : "\n") + Tf("{} keeps its other half on its own.", Name(*taken));
        }
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        if (!warning.empty())
            ui::Text(ui::TextStyle::Caption, warning.c_str(), ui::color::Warning, -1);
        const ui::ModalResult result = OverlayActions(Tr("Cancel"), both ? Tr("Create swapper") : Tr("Confirm"),
            (!topChanged && !bottomChanged) || refused, both ? ui::Icon::Plus : ui::Icon::None);
        if (result == ui::ModalResult::Cancel)
            m_swap.open = false;
        else if (result == ui::ModalResult::Confirm)
            ConfirmSwap();
    }

    // A row: an arrow each side, the half between them, the next two halves either way small and dim beside it (a click
    // goes straight there). Up and down pick the row, left and right spin it through the 16.
    void CollectionPage::DrawSwapRow(int side, float width)
    {
        const std::vector<const Toy*> toys = SwapToys(side);
        if (toys.empty())
            return;
        SwapHalf& pick = m_swap.pick[side];
        const Figure* owned = m_model.Find(pick.path);
        const Figure half = owned != nullptr ? *owned : NewHalf(pick);
        const int total = int(toys.size());
        const int index =
            int(std::find_if(toys.begin(), toys.end(), [&](const Toy* toy) { return toy->type == half.type; }) -
                toys.begin()) %
            total;
        const auto toyAt = [&](int step) { return toys[size_t(((index + step) % total + total) % total)]; };
        constexpr float RowH = ui::height::Large, Near = ui::height::Normal;
        constexpr int NearCount = 2;
        const Toy* jump = nullptr;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const auto nearby = [&](int step) {
            const Toy* toy = toyAt(step);
            ImGui::PushID(step);
            const ImVec2 place = ImGui::GetCursorScreenPos();
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ui::Hit("##near", ImVec2(Near, RowH)))
                jump = toy;
            ImGui::PopItemFlag();
            const bool hovered = ImGui::IsItemHovered();
            if (hovered)
                ui::Tooltip(HalfName(NewHalf({ {}, toy->type, 0 })).c_str());
            const ImVec2 icon(place.x, place.y + (RowH - Near) / 2);
            DrawIcon(draw, toy, toy->edition, icon, Near, false);
            if (!hovered)
                draw->AddCircleFilled(
                    ImVec2(icon.x + Near / 2, icon.y + Near / 2), Near / 2 + 1, ui::Col(ui::color::Surface, 0.5f));
            ImGui::PopID();
            ImGui::SameLine(0, ui::space::XS);
        };
        ImGui::PushID(side);
        // The arrows are for the mouse: the pad and the keys spin the row itself.
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ui::IconButton("##previous", ui::Icon::ChevronLeft, Tr("Previous")))
            jump = toyAt(-1);
        ImGui::PopItemFlag();
        const float arrowW = ImGui::GetItemRectSize().x;
        ImGui::SameLine(0, ui::space::XS);
        for (int step = -NearCount; step < 0; step++)
            nearby(step);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float rowW = width - 2 * (arrowW + ui::space::XS + NearCount * (Near + ui::space::XS));
        ui::Hit("##half", ImVec2(rowW, RowH));
        const ui::State state = ui::ItemState();
        if (ImGui::IsItemFocused())
        {
            // Owned while focused, so that the navigation does not move off the row on them.
            for (ImGuiKey key :
                { ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight })
                ImGui::SetKeyOwner(key, ImGui::GetItemID());
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft))
                jump = toyAt(-1);
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight))
                jump = toyAt(1);
        }
        ui::FocusRingIf(state, ui::radius::Card);
        const ImVec2 end(at.x + rowW, at.y + RowH);
        draw->AddRectFilled(at, end, ui::Col(state.hovered ? ui::color::Raised : ui::color::Inset), ui::radius::Card);
        constexpr float Art = RowH - 2 * ui::space::XXS;
        DrawIcon(
            draw, half.toy, half.Kind(), ImVec2(at.x + ui::space::XS, at.y + ui::space::XXS), Art, false, half.variant);
        // How many of this half the player owns, at the right; the half picked under its name.
        const int owns = CountAddOwned(half.type, -1, {});
        const std::string count = owns == 0   ? std::string(Tr("not owned"))
                                  : owns == 1 ? std::string(Tr("owned"))
                                              : Tf("owned x{}", owns);
        ui::PushText(ui::TextStyle::Caption);
        const float countW = ImGui::CalcTextSize(count.c_str()).x;
        ui::PopText();
        const float countX = end.x - ui::space::S - countW,
                    nameY = at.y + RowH / 2 - ui::type::Body - ui::space::XXS / 2;
        PutText(draw, ImVec2(countX, nameY + ui::type::Body - ui::type::Caption), ui::TextStyle::Caption, false,
            owns > 0 ? ui::color::Success : ui::color::Dim, count, countW);
        const float textX = at.x + 2 * ui::space::XS + Art, room = countX - ui::space::S - textX;
        PutText(draw, ImVec2(textX, nameY), ui::TextStyle::Body, true, ui::color::Ink, HalfName(half), room);
        // The level is the top's: a bottom has none.
        std::string line = side == 0 ? Tr("Top") : Tr("Bottom");
        if (owned == nullptr)
            line += std::string(" \xC2\xB7 ") + Tr("New");
        else if (side == 0)
            line += " \xC2\xB7 " + LevelLabel(*owned, m_model.gameId);
        PutText(draw, ImVec2(textX, at.y + RowH / 2 + ui::space::XXS / 2), ui::TextStyle::Caption, false,
            ui::color::Dim, line, end.x - ui::space::XS - textX);
        ImGui::SameLine(0, ui::space::XS);
        for (int step = 1; step <= NearCount; step++)
            nearby(step);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ui::IconButton("##next", ui::Icon::ChevronRight, Tr("Next")))
            jump = toyAt(1);
        ImGui::PopItemFlag();
        ImGui::PopID();
        if (jump != nullptr)
            pick = SwapDefault(side, jump->type);
    }

    void CollectionPage::DrawSwapChoices(int side)
    {
        SwapHalf& pick = m_swap.pick[side];
        const Figure* owned = m_model.Find(pick.path);
        const uint16_t type = owned != nullptr ? owned->type : pick.type;
        const Toy* toy = collection::Catalogue::Get().Find(type);
        if (toy == nullptr)
            return;
        ui::Text(ui::TextStyle::Caption, side == 0 ? Tr("Top") : Tr("Bottom"), ui::color::InkSoft, 0, true);
        constexpr float Art = ui::height::Large - 2 * ui::space::XXS;
        ImGui::PushID(side);
        for (const Figure& half : m_model.figures)
        {
            if (half.type != type)
                continue;
            const std::string refusal = SwapRefusal(half);
            const std::string title = half.label.empty() ? HalfName(half) : half.label;
            const std::string note =
                !refusal.empty() ? refusal
                : side == 0      ? LevelLabel(half, m_model.gameId) + " \xC2\xB7 " + ChangeHalfNote(CardOf(half))
                                 : ChangeHalfNote(CardOf(half));
            ui::ListRowOptions options;
            options.subtitle = note.c_str();
            options.selected = pick.path == half.path;
            options.disabled = !refusal.empty();
            options.imageWidth = Art;
            options.image = [&](ImDrawList* draw, ImVec2 at, ImVec2) {
                DrawIcon(draw, half.toy, half.Kind(), at, Art, false, half.variant);
            };
            ImGui::PushID(half.path.c_str());
            if (ui::ListRow(title.c_str(), options) && refusal.empty())
                pick = { half.path };
            ImGui::PopID();
        }
        // A new one: the standard version, then each other one.
        std::vector<uint16_t> versions{ 0 };
        for (const collection::Variant& variant : toy->variants)
            if (variant.kind != collection::VariantKind::Base)
                versions.push_back(variant.id);
        for (uint16_t version : versions)
        {
            const Figure half = NewHalf({ {}, type, version });
            const std::string title = Tf("New: {}", HalfName(half)), kind = KindLabel(half.Kind());
            ui::ListRowOptions options;
            options.subtitle = kind.c_str();
            options.selected = pick.path.empty() && pick.variant == version;
            options.imageWidth = Art;
            options.image = [&](ImDrawList* draw, ImVec2 at, ImVec2) {
                DrawIcon(draw, half.toy, half.Kind(), at, Art, false, version);
            };
            ImGui::PushID(int(version));
            if (ui::ListRow(title.c_str(), options))
                pick = { {}, type, version };
            ImGui::PopID();
        }
        ImGui::PopID();
    }

    void CollectionPage::ConfirmSwap()
    {
        std::string error;
        const std::string top = ApplySwap(m_swap.top, m_swap.bottom, m_swap.pick[0], m_swap.pick[1], &error);
        if (top.empty())
        {
            Toast(Tr("Couldn't change it: ") + error, ui::ToastKind::Error);
            return;
        }
        const bool made = (m_swap.pick[0].path.empty() || m_swap.pick[0].path != m_swap.top) &&
                          (m_swap.pick[1].path.empty() || m_swap.pick[1].path != m_swap.bottom);
        m_swap.open = false;
        Reload();
        const Figure* now = m_model.Find(top);
        const std::string name = now != nullptr ? Name(*now) : std::string();
        if (m_swap.fromAdd)
        {
            AddCreated(top, name);
            return;
        }
        OpenFigure(top);
        Toast(made ? Tf("Created {}", name) : std::string(Tr("Changed")), ui::ToastKind::Success);
    }
}
