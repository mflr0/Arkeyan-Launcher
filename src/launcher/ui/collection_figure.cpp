// The overlays of the collection page and the figure sheet: the picture, the level for the portal's game and the facts
// that matter; three main actions (Put on the portal, Edit, Favorite), the rest in a menu (duplicate, back up, restore,
// show the file, reset and delete, asked first), the technical details behind "Details". Every overlay is one ui::Modal.
#include "launcher/ui/launcher_app.h"
#include "shared/collection/datadir.h"
#include "launcher/ui/launcher_ui.h"
#include "shared/collection/upgrades.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <ctime>
#include <fmt/format.h>
#include <imgui_internal.h> // the key owners, the popup stack
#include <optional>
#include <utility>

namespace launcher_ui
{
    namespace fs = std::filesystem;
    using collection::Figure;

    bool IsTrap(const Figure& f) { return f.toy != nullptr && f.toy->category == collection::Category::Trap; }

    // The villains a trap of this element can hold: Trap Team's own table.
    std::vector<const collection::Villain*> VillainsOf(const Figure& f)
    {
        std::vector<const collection::Villain*> list;
        const collection::Game* game = collection::Catalogue::Get().FindGame("trapteam");
        if (game != nullptr && IsTrap(f))
            for (const collection::Villain& villain : game->villains)
                if (villain.element == f.toy->element)
                    list.push_back(&villain);
        return list;
    }

    // A racing trophy's villains (SuperChargers): the ones it can capture, in the order of their bits
    // (figures::TrophyVillains). Empty for any other toy or a damaged trophy.
    std::vector<const collection::Toy*> TrophyVillainsOf(const Figure& f)
    {
        std::vector<const collection::Toy*> list;
        if (f.toy == nullptr || f.state == figures::AreaState::Damaged)
            return list;
        for (size_t i = 0; i < f.toy->racingVillains.size() && i < size_t(figures::TrophyVillainCount); i++)
            if (const collection::Toy* villain = collection::Catalogue::Get().Find(f.toy->racingVillains[i]))
                list.push_back(villain);
        return list;
    }

    float OverlayBody(float chrome, float least, float most)
    {
        return std::clamp(ImGui::GetIO().DisplaySize.y - 2 * ui::space::XL - chrome - ui::ModalLegendHeight(), least,
            most - ui::ModalLegendHeight());
    }

    ui::ModalResult OverlayActions(const char* cancel, const char* confirm, bool confirmDisabled, ui::Icon confirmIcon)
    {
        ui::ButtonOptions cancelOptions, confirmOptions;
        confirmOptions.kind = ui::ButtonKind::Primary;
        confirmOptions.icon = confirmIcon;
        confirmOptions.disabled = confirmDisabled;
        const float width = ui::ButtonWidth(cancel, cancelOptions) +
                            (confirm != nullptr ? ui::space::S + ui::ButtonWidth(confirm, confirmOptions) : 0);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width));
        ui::ModalResult result = ui::ModalResult::None;
        if (ui::Button(cancel, cancelOptions))
            result = ui::ModalResult::Cancel;
        if (confirm != nullptr)
        {
            ImGui::SameLine(0, ui::space::S);
            if (ui::Button(confirm, confirmOptions))
                result = ui::ModalResult::Confirm;
        }
        return result;
    }

    // One modal for the three overlays (Figure, Add a figure, Manage): the content changes, the dialog stays.
    void CollectionPage::DrawOverlay()
    {
        if (m_overlay == Overlay::None)
        {
            m_sheetShown.clear();
            return;
        }
        // B / Escape go back one step: out of Edit or Swap halves, then out of the dialog (which closes itself). A menu or a
        // question open (a deeper popup), or a field being typed in, answers it first.
        const bool deeper = ImGui::GetCurrentContext()->OpenPopupStack.Size > 1;
        if (((m_overlay == Overlay::Figure && m_editing) || m_swap.open) && !deeper && !ImGui::IsAnyItemActive() &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        {
            if (m_swap.open)
                m_swap.open = false;
            else
                m_editing = false;
            ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_NoOwner, ImGuiInputFlags_LockThisFrame);
            ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, ImGuiKeyOwner_NoOwner, ImGuiInputFlags_LockThisFrame);
        }
        std::string title;
        switch (m_overlay)
        {
        case Overlay::Figure:
            if (m_editing)
                title = Tr("Edit");
            else if (m_swap.open)
                title = Tr("Swap halves");
            else if (const Figure* figure = m_model.Find(m_figure))
                title = Name(*figure);
            break;
        case Overlay::Add: title = m_swap.open ? Tr("Swap halves") : Tr("Add a figure"); break;
        default: title = Tr("Manage"); break;
        }
        // Each figure, and each of its views (the sheet, Edit, Swap halves), opens at the top: the dialog and its scrolling
        // body are the same windows for all of them and would keep the last one's place.
        const std::string sheet =
            (m_overlay == Overlay::Figure
                    ? m_figure + (m_editing ? (m_editBottom ? "|editbottom|" : "|edit|") : "|sheet|")
                    : std::string()) +
            (m_swap.open ? "|swap" : "");
        if (sheet != m_sheetShown)
        {
            m_sheetShown = sheet;
            m_sheetTop = true;
            ImGui::SetNextWindowScroll(ImVec2(0.0f, 0.0f));
        }
        bool open = true;
        if (!ui::BeginModal("##overlay", title.c_str(), &open, ui::ModalSize::Large))
        {
            m_overlay = Overlay::None;
            m_addSeat = -1;
            m_editing = false;
            m_swap.open = false;
            m_confirm.clear();
            m_manageFresh = true;
            return;
        }
        if (m_swap.open)
            DrawSwap();
        else
            switch (m_overlay)
            {
            case Overlay::Figure: DrawFigurePage(); break;
            case Overlay::Add: DrawAdd(); break;
            case Overlay::Manage: DrawManage(); break;
            case Overlay::None: break;
            }
        if (!m_confirm.empty())
        {
            // The question asked over the sheet dims everything under it: the sheet, which the question's own dim leaves out of
            // the rest, goes with the page.
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->PushClipRectFullScreen();
            draw->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize,
                ui::Col(ui::color::Scrim, float(ui::elevation::ScrimAlpha) / 255.0f));
            draw->PopClipRect();
        }
        ui::EndModal(m_editing || m_swap.open ? Tr("Back") : Tr("Close"));
        if (!open && m_overlay != Overlay::None) // the cross, B or Escape
        {
            m_overlay = Overlay::None;
            m_addSeat = -1;
            m_editing = false;
            m_swap.open = false;
            m_confirm.clear();
        }
    }

    namespace
    {
        // An upgrade group's heading, centred over its tiles when fewer than 4 share a line.
        void UpgradeGroupHeading(const char* text, unsigned rgb, int columns)
        {
            if (columns < 4)
                ImGui::SetCursorPosX(
                    ImGui::GetCursorPosX() +
                    std::max(0.0f, std::floor((ImGui::GetContentRegionAvail().x -
                                                  ui::TextSize(ui::TextStyle::Body, text, nullptr, true).x) /
                                              2)));
            ui::Text(ui::TextStyle::Body, text, rgb, 0, true);
        }

        namespace strings
        {
            constexpr const char* Release = N_("Mark as not in use");
            constexpr const char* ReleaseHint = N_("Hold if its game has quit.");
        }

        // A backup's file is named for its time ("2026-10-24T101500Z"): when it was made, in the player's language.
        std::string BackupLabel(const std::string& backup)
        {
            std::string stem = datadir::Text(datadir::FromText(backup).stem());
            if (stem.size() >= 16)
                return When(fmt::format("{}:{}:{}Z", stem.substr(0, 13), stem.substr(13, 2), stem.substr(15, 2)));
            return stem;
        }

        // A two-column table of facts: the name dim, the value as text.
        // `pictures`: for a row whose value has several lines, a small picture before each line (the hats' icons; a null one
        // leaves the line as it is). `tips`: a row's tooltip on its value.
        void FactRows(const char* id, const std::vector<std::pair<std::string, std::string>>& rows,
            const std::map<size_t, std::vector<ImTextureRef>>& pictures = {},
            const std::map<size_t, std::string>& tips = {})
        {
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ui::space::XS, ui::space::XS));
            ImGui::PushStyleColor(ImGuiCol_TableBorderLight, LauncherTheme::Rgb(ui::color::Hairline));
            if (ImGui::BeginTable(id, 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit))
            {
                ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, 2 * ui::height::Main);
                ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
                for (size_t row = 0; row < rows.size(); row++)
                {
                    const auto& [name, value] = rows[row];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    // The name on the value's baseline (the value is Body, the name Caption).
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ui::Baseline(ui::TextStyle::Body) -
                                         ui::Baseline(ui::TextStyle::Caption));
                    ui::Text(ui::TextStyle::Caption, name.c_str(), ui::color::Dim);
                    ImGui::TableSetColumnIndex(1);
                    auto lines = pictures.find(row);
                    if (lines == pictures.end())
                    {
                        ui::Text(ui::TextStyle::Body, value.c_str(), ui::color::Ink);
                        if (auto tip = tips.find(row); tip != tips.end())
                            ui::Tooltip(tip->second.c_str());
                        continue;
                    }
                    size_t start = 0;
                    for (size_t line = 0; start <= value.size(); line++)
                    {
                        size_t end = value.find('\n', start);
                        std::string text =
                            value.substr(start, end == std::string::npos ? std::string::npos : end - start);
                        if (line < lines->second.size() && lines->second[line].GetTexID() != ImTextureID_Invalid)
                        {
                            const float side = ImGui::GetTextLineHeight();
                            ImGui::Image(lines->second[line], ImVec2(side, side));
                            ImGui::SameLine(0, ui::space::XS);
                        }
                        ui::Text(ui::TextStyle::Body, text.c_str(), ui::color::Ink);
                        if (end == std::string::npos)
                            break;
                        start = end + 1;
                    }
                }
                ImGui::EndTable();
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }

        // An upgrade group's title: the game's own word when the disc has one, else ours.
        std::string UpgradeGroupTitle(const collection::UpgradeTable& table, collection::UpgradePath path)
        {
            using collection::UpgradePath;
            switch (path)
            {
            case UpgradePath::First: return table.pathNames[0];
            case UpgradePath::Second: return table.pathNames[1];
            default: break;
            }
            if (const std::string& own = table.groupNames[int(path)]; !own.empty())
                return own;
            if (path == UpgradePath::Shield || path == UpgradePath::Weapon)
                return path == UpgradePath::Shield ? Tr("Shield") : Tr("Weapon");
            return path == UpgradePath::Basic     ? std::string(Tr("Basic"))
                   : path == UpgradePath::SoulGem ? std::string(Tr("Soul Gem"))
                                                  : std::string("Wow Pow");
        }

        // An upgrade's name for display: a vehicle's levels the disc did not name are numbered in the launcher's language.
        std::string UpgradeTitle(
            const collection::UpgradeTable& table, const collection::Upgrade& upgrade, const std::string& language)
        {
            if (table.vehicle && upgrade.name.empty())
                return Tf("Level {}", upgrade.bit % 5 + 1);
            return collection::UpgradeName(upgrade.name, language);
        }

        // A number typed as digits, clamped.
        long long NumberFromText(const char* text, long long most)
        {
            return std::clamp(std::strtoll(text, nullptr, 10), 0LL, most);
        }
        int DigitsOnly(ImGuiInputTextCallbackData* data)
        {
            return data->EventChar >= '0' && data->EventChar <= '9' ? 0 : 1;
        }
    }

    void CollectionPage::RefreshDisk()
    {
        if (m_diskGeneration == m_generation)
            return;
        m_diskGeneration = m_generation;
        m_trash = collection::Trash();
        // What each trashed dump is, by its toy: the trash lists file names ("012 Zap.sky"), the player knows figures.
        m_trashFigures.clear();
        for (const collection::TrashEntry& entry : m_trash)
        {
            Figure trashed;
            if (!collection::Read(entry.path, trashed))
                trashed = {};
            m_trashFigures.push_back(std::move(trashed));
        }
        m_starters = size_t(std::count_if(m_model.figures.begin(), m_model.figures.end(),
            [&](const Figure& f) { return collection::UntouchedStarter(f) && m_model.SeatOf(f.path) < 0; }));
        m_backups.clear();
    }

    const std::vector<CollectionPage::BackupRow>& CollectionPage::Backups(const std::string& figure)
    {
        RefreshDisk();
        auto found = m_backups.find(figure);
        if (found != m_backups.end())
            return found->second;
        std::vector<BackupRow> rows;
        for (const std::string& backup : collection::Backups(figure))
        {
            Figure old;
            std::string detail;
            if (collection::Read(backup, old) && collection::HasProgress(old) && old.state == figures::AreaState::Valid)
                detail = Tf("level {} · {} gold", old.level, ui::FormatNumber(old.stats.gold));
            rows.push_back({ backup, BackupLabel(backup), detail });
        }
        return m_backups[figure] = std::move(rows);
    }

    // The level for the portal's game and the way to the next one, then one line: experience, gold, play time, last played.
    void CollectionPage::DrawFigureFacts(const Figure& f)
    {
        bool lastShown = false; // in the line under the bar, else a row
        if (f.realCopy && PortalToyOf(f.path) == nullptr)
            ui::Text(ui::TextStyle::Body,
                Tr("A copy of your real toy. Changes here go to the toy the next time it is placed."),
                ui::color::InkSoft);
        if (!collection::HasProgress(f) && f.toy != nullptr)
            ui::Text(ui::TextStyle::Body, Tf("{} keep no level or gold.", CategoryLabel(f.toy->category)).c_str(),
                ui::color::InkSoft);
        else if (f.state == figures::AreaState::Blank)
            ui::Text(ui::TextStyle::Body, Tr("New: never played."), ui::color::InkSoft);
        else if (f.state == figures::AreaState::Damaged)
            ui::StatusPill(ui::Status::Error, Tr("Unreadable. Restore a backup or reset it."));
        else
        {
            // "Level 10 (15)": the portal's game's cap first, the figure's own level (a later game's) in brackets. The
            // bar is the figure's own way to its next level.
            uint32_t xp = figures::TotalExperience(f.stats);
            int level = f.level;
            uint32_t from = figures::LevelExperience[std::clamp(level - 1, 0, figures::MaxLevelSwapForce - 1)];
            uint32_t to = level >= figures::MaxLevelSwapForce ? from : figures::LevelExperience[level];
            float fraction = to > from ? std::clamp(float(xp - from) / float(to - from), 0.0f, 1.0f) : 1.0f;
            // The way to the next level at the right of the level, on its baseline.
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            ui::Text(ui::TextStyle::Title, LevelLabel(f, m_model.gameId).c_str(), ui::color::Ink, -1);
            const std::string next = level >= figures::MaxLevelSwapForce
                                         ? std::string(Tr("maximum level"))
                                         : Tf("{} XP to level {}", ui::FormatNumber(to - xp), level + 1);
            ui::PushText(ui::TextStyle::Caption);
            const float nextW = ImGui::CalcTextSize(next.c_str()).x;
            ui::PopText();
            PutText(ImGui::GetWindowDrawList(),
                ImVec2(at.x + width - nextW,
                    at.y + ui::Baseline(ui::TextStyle::Title) - ui::Baseline(ui::TextStyle::Caption)),
                ui::TextStyle::Caption, false, ui::color::Dim, next, nextW);
            ui::ProgressBar(fraction, -1, false);
            std::string line = Tf("{} XP", ui::FormatNumber(xp));
            if (collection::HasProgress(f) && f.state == figures::AreaState::Valid)
                line += " · " + Tf("{} gold", ui::FormatNumber(f.stats.gold)) + " · " +
                        Tf("{} played", PlayTime(f.stats.playSeconds));
            line +=
                " · " + (f.lastGame.empty() ? std::string(Tr("never played in a game"))
                                            : Tf("last played in {}: {}", FullGameName(f.lastGame), When(f.lastUsed)));
            ui::Text(ui::TextStyle::Caption, line.c_str(), ui::color::Dim);
            lastShown = true;
        }
        std::vector<std::pair<std::string, std::string>> rows;
        if (collection::EditsVehicle(f))
            rows.push_back({ Tr("Gearbits"), ui::FormatNumber(figures::Gearbits(f.stats)) });
        if (IsTrap(f) && f.stats.villain != 0)
            for (const collection::Villain* villain : VillainsOf(f))
                if (villain->id == f.stats.villain + figures::VillainResourceBase)
                    rows.push_back(
                        { Tr("Villain"), f.stats.villainEvolved ? Tf("{} · Evolved", villain->name) : villain->name });
        if (const std::vector<const collection::Toy*> villains = TrophyVillainsOf(f); !villains.empty())
        {
            std::string captured;
            for (size_t i = 0; i < villains.size(); i++)
                if ((figures::TrophyVillains(f.stats) >> i & 1) != 0)
                    captured += (captured.empty() ? "" : ", ") + villains[i]->name;
            rows.push_back({ Tr("Captured"), captured.empty() ? std::string(Tr("None yet")) : captured });
        }
        // A never-played figure already says so above: no "Last played: Never" row for it.
        if (f.state != figures::AreaState::Blank && !lastShown)
            rows.push_back({ Tr("Last played"),
                f.lastGame.empty() ? std::string(Tr("Never"))
                                   : fmt::format("{} · {}", FullGameName(f.lastGame), When(f.lastUsed)) });
        // What the chosen game makes of it (a variant it does not tell apart plays as another), and the games whose wheel has it.
        if (f.toy != nullptr)
        {
            collection::Catalogue::Reading reading =
                collection::Catalogue::Get().Read(m_model.gameId, f.toy, f.variant);
            if (reading.works && !reading.exact && f.edition.empty() && f.variant != 0 &&
                f.variantInfo.kind != collection::VariantKind::Base)
                rows.push_back({ Tf("In {}", ShortGameName(m_model.gameId)),
                    Tf("plays as {}", reading.seen != nullptr ? reading.seen->name : f.toy->name) });
            std::string wheels;
            for (const collection::Game& g : collection::Catalogue::Get().Games())
                if (!g.runtime.empty() && Listed(g) && collection::OnWheel(g.id, f.file))
                    wheels += (wheels.empty() ? "" : ", ") + ShortGameName(g.id);
            if (!wheels.empty())
                rows.push_back({ Tr("On the wheel"), wheels });
        }
        if (!rows.empty())
            FactRows("##facts", rows);
    }

    // "Details": what only a curious owner or a bug report needs.
    void CollectionPage::DrawDetails(const Figure& f)
    {
        std::vector<std::pair<std::string, std::string>> rows;
        std::map<size_t, std::vector<ImTextureRef>> pictures;
        if (collection::HasProgress(f) && f.state == figures::AreaState::Valid)
        {
            std::string nickname = figures::NicknameUtf8(f.stats);
            rows.push_back({ Tr("Nickname"), nickname.empty() ? std::string(Tr("None")) : nickname });
            rows.push_back({ Tr("Hero points"), ui::FormatNumber(f.stats.heroPoints) });
            if (std::vector<std::pair<uint16_t, std::string>> hats = HatLines(f); !hats.empty())
            {
                std::string text;
                std::vector<ImTextureRef> icons;
                for (const auto& [hat, line] : hats)
                    text += (text.empty() ? "" : "\n") + line, icons.push_back(HatPicture(hat));
                rows.push_back({ Tr("Hats"), text });
                pictures[rows.size() - 1] = std::move(icons);
            }
        }
        std::string games;
        bool every = true;
        for (const collection::Game& game : collection::Catalogue::Get().Games())
        {
            // An edition is named only for a figure its game's first edition refuses.
            if (!game.editionOf.empty() && collection::Catalogue::Get().Accepts(game.editionOf, f.type))
                continue;
            if (f.toy != nullptr && collection::Catalogue::Get().Accepts(game.id, f.type))
                games += (games.empty() ? "" : ", ") + ShortGameName(game.id);
            else
                every = false;
        }
        rows.push_back({ Tr("Plays in"), games.empty() ? std::string(Tr("No game this launcher knows"))
                                         : every       ? std::string(Tr("every game"))
                                                       : games });
        // The toy in words; its ids, for a bug report, in the tooltip.
        std::map<size_t, std::string> tips;
        rows.push_back({ Tr("Toy"), f.toy != nullptr ? CategoryLabel(f.toy->category) + " · " + KindLabel(f.Kind())
                                                     : std::string(Tr("Unknown")) });
        tips[rows.size() - 1] = Tf("{} · type {} · variant {:04X}",
            f.toy != nullptr ? f.toy->name : std::string(Tr("Unknown")), f.type, f.variant);
        if (std::string signature = SignatureLabel(f); !signature.empty())
            rows.push_back({ Tr("Signature"), signature });
        {
            // How the file came to be: the collection stores a word (created, imported, portal), shown in the player's language.
            static const char* const Origins[] = { N_("created"), N_("imported"), N_("portal") };
            std::string origin = f.origin;
            for (const char* known : Origins)
                if (origin == known)
                    origin = Tr(known);
            rows.push_back({ Tr("File"), f.file + (origin.empty() ? "" : " · " + origin) });
        }
        if (collection::Card card = CardOf(f); card.Swapper())
            rows.push_back({ Tr("Bottom file"), (card.first == &f ? card.second : card.first)->file });
        const std::vector<BackupRow>& backups = Backups(f.path); // newest first
        rows.push_back({ Tr("Backups"), backups.empty() ? std::string(Tr("None yet"))
                                                        : Tf("{} · last: {}", backups.size(), backups.front().label) });
        FactRows("##details", rows, pictures, tips);
        DrawUpgradeList(f);
    }

    std::string CollectionPage::UpgradeGame(const Figure& f) const
    {
        // A 3DS dump gives no upgrade texts.
        return UpgradeTextGame(m_model.gameId, f.type,
            [this](std::string_view game) { return !IsCtrGame(game) && m_app.GameInstalled(game); });
    }

    // The sheet's upgrades: one list per group, each upgrade's name after a box (checked when it is bought; read only)
    // and its description under it; once a path is chosen, only that path's. No prices: those are Edit's.
    void CollectionPage::DrawUpgradeList(const Figure& f)
    {
        if (f.toy == nullptr || !(collection::HasProgress(f) || collection::EditsVehicle(f)) ||
            f.state != figures::AreaState::Valid)
            return;
        const std::string language = i18n::Current();
        const collection::UpgradeTable table = collection::Upgrades(*f.toy, UpgradeGame(f), language, f.variant);
        const uint16_t bits = collection::EditorBits(table, f.stats);
        const std::vector<SheetUpgradeGroup> groups = SheetUpgrades(table, bits);
        if (groups.empty())
            return;
        ui::SectionHeader(Tr("Upgrades"),
            Tf("{} of {}", collection::BoughtCount(table, bits), collection::MostUpgrades(table)).c_str());
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float indent = ui::icon::Small + ui::space::XS;
        for (const SheetUpgradeGroup& group : groups)
        {
            ui::Text(ui::TextStyle::Caption, UpgradeGroupTitle(table, group.path).c_str(), ui::color::Dim, 0, true);
            for (const SheetUpgrade& row : group.upgrades)
            {
                const collection::Upgrade& upgrade = table.upgrades[row.index];
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float picture = DrawUpgradePicture(draw, UpgradePictures(&f, &table)[row.index], at);
                // Edit's checkbox, drawn smaller and without its hover.
                const ImVec2 box(at.x + picture, std::round(at.y + (ImGui::GetTextLineHeight() - ui::icon::Small) / 2)),
                    boxEnd(box.x + ui::icon::Small, box.y + ui::icon::Small);
                const float r = ui::radius::Control * 0.4f;
                if (row.bought)
                {
                    draw->AddRectFilled(box, boxEnd, ui::Col(ui::color::AccentFill), r);
                    ui::DrawIcon(draw, ui::Icon::Check,
                        ImVec2(box.x + ui::icon::Small / 2, box.y + ui::icon::Small / 2), ui::icon::Small * 0.75f,
                        ui::Col(ui::color::OnAccent));
                }
                else
                {
                    draw->AddRectFilled(box, boxEnd, ui::Col(ui::color::Inset), r);
                    draw->AddRect(ImVec2(box.x + 0.5f, box.y + 0.5f), ImVec2(boxEnd.x - 0.5f, boxEnd.y - 0.5f),
                        ui::Col(ui::color::Edge), r, 0, ui::stroke::Edge);
                }
                ImGui::SetCursorScreenPos(ImVec2(at.x + picture + indent, at.y));
                ImGui::BeginGroup();
                const float wrap = ImGui::GetContentRegionAvail().x;
                ui::Text(ui::TextStyle::Body, UpgradeTitle(table, upgrade, language).c_str(),
                    row.bought ? ui::color::Ink : ui::color::InkSoft, wrap);
                if (std::string line = collection::UpgradeLine(upgrade.description, language); !line.empty())
                    ui::Text(ui::TextStyle::Caption, line.c_str(), ui::color::Dim, wrap);
                ImGui::EndGroup();
                const float bottom = std::max(ImGui::GetItemRectMax().y, at.y + (picture > 0 ? UpgradePicture.y : 0));
                ImGui::SetCursorScreenPos(ImVec2(at.x, bottom + ui::space::XXS));
                ImGui::Dummy(ImVec2(0, 0));
            }
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
        }
    }

    void CollectionPage::OpenEdit(const Figure& f)
    {
        m_edit = m_editBase = f.stats;
        m_editBottom = false;
        m_editOther = m_editOtherBase = {};
        if (const collection::Card card = CardOf(f); card.Swapper())
            m_editOther = m_editOtherBase = card.second->stats;
        snprintf(m_nickname, sizeof(m_nickname), "%s", figures::NicknameUtf8(f.stats).c_str());
        snprintf(m_label, sizeof(m_label), "%s", f.label.c_str());
        m_crystal = m_crystalBase = {};
        m_crystalType = f.type;
        m_crystalAdvanced = false;
        m_crystalParts.clear();
        if (IsCrystal(f) && collection::ReadCrystal(f.path, m_crystalBase) != figures::AreaState::Damaged)
        {
            m_crystal = m_crystalBase;
            if (!m_crystal.hasRecipe)
            {
                figures::DefaultCreation(m_crystal); // written only if Save is chosen on the Advanced tab
                m_crystalAdvanced = true;
            }
        }
        snprintf(m_crystalName, sizeof(m_crystalName), "%s", m_crystal.name.c_str());
        m_bankAmount[0] = 0;
        m_askEmptyTrap = false;
        m_editing = true;
        m_confirm.clear();
    }

    bool CollectionPage::IsCrystal(const Figure& f)
    {
        return f.toy != nullptr && f.toy->category == collection::Category::CreationCrystal;
    }

    // A creation crystal's Stats tab: like a Skylander's (name, level, experience, gold; its upgrades below) once it has
    // a creation. A blank one is made in the Advanced tab first.
    void CollectionPage::DrawCrystalStats()
    {
        figures::CrystalStats& c = m_crystal;
        const bool made = m_crystalBase.hasRecipe;
        ui::TextFieldOptions digits;
        digits.flags = ImGuiInputTextFlags_CallbackCharFilter;
        digits.callback = DigitsOnly;
        if (!made)
            ui::SettingRow(Tr("Blank crystal"), Tr("Make its creation in Advanced first"));
        else
        {
            ui::SettingRow(Tr("Creation's name"), Tr("Up to 31 letters, as the game writes it"));
            if (ui::TextField("##crystalname", m_crystalName, sizeof(m_crystalName)))
            {
                c.name.clear();
                for (const char* at = m_crystalName; *at != 0; at++)
                    c.name += char(std::toupper(static_cast<unsigned char>(*at)));
            }
            int level = figures::CrystalLevel(c.experience);
            ui::SettingRow(Tr("Level"), Tf("1 to {}", figures::MaxCrystalLevel).c_str());
            if (ui::Slider("##crystallevel", &level, 1, figures::MaxCrystalLevel))
                c.experience = figures::CrystalLevelExperience(level);
            ui::SettingRow(Tr("Experience"), Tf("0 to {}", ui::FormatNumber(figures::MaxCrystalExperience)).c_str());
            char experience[12];
            snprintf(experience, sizeof experience, "%u", unsigned(c.experience));
            if (ui::TextField("##crystalxp", experience, sizeof experience, digits))
                c.experience = uint32_t(NumberFromText(experience, figures::MaxCrystalExperience));
            ui::SettingRow(Tr("Gold"), Tf("0 to {}", ui::FormatNumber(figures::MaxGold)).c_str());
            char gold[8];
            snprintf(gold, sizeof gold, "%u", unsigned(c.gold));
            if (ui::TextField("##crystalgold", gold, sizeof gold, digits))
                c.gold = GoldFromText(gold);
        }
    }

    // A creation crystal's Advanced tab: the class, the element (a crystal made here only) and the parts.
    void CollectionPage::DrawCrystalAdvanced(const Figure& f)
    {
        figures::CrystalStats& c = m_crystal;
        const bool french = i18n::Current() == "fr";
        auto classIcon = [&](int battleClass) {
            const FigureIconTexture* icon = TypeIcon(nullptr, battleClass);
            return icon != nullptr && icon->texture != nullptr ? Ref(icon->texture) : ImTextureRef();
        };
        // Each class has its own size animations: the same sliders give another shape.
        ui::SettingRow(Tr("Class"), Tr("Sizes look different in each class"));
        ui::SelectOptions classOptions;
        classOptions.picture = classIcon(c.battleClass);
        if (ui::BeginSelect("##crystalclass", collection::BattleClassText(c.battleClass, french).c_str(), classOptions))
        {
            for (int battleClass = 1; battleClass <= 10; battleClass++)
                if (ui::SelectOption(
                        fmt::format("{}##class{}", collection::BattleClassText(battleClass, french), battleClass)
                            .c_str(),
                        c.battleClass == battleClass, false, classIcon(battleClass)))
                    figures::SetCrystalClass(c, battleClass);
            ui::EndSelect();
        }
        // A real crystal's element is its toy's; one made here can change it (a new tag of the other element).
        const bool real = !f.missingSignature;
        auto elementName = [](uint16_t type) {
            const collection::Toy* toy = collection::Catalogue::Get().Find(type);
            return toy != nullptr ? toy->name : std::to_string(type);
        };
        ui::SettingRow(Tr("Element"), real ? Tr("A real crystal keeps its element") : nullptr);
        ui::SelectOptions elementOptions;
        elementOptions.disabled = real;
        if (ui::BeginSelect("##crystalelement", elementName(m_crystalType).c_str(), elementOptions))
        {
            for (uint16_t type = figures::FirstCrystalType; type <= figures::LastCrystalType; type++)
                if (ui::SelectOption(
                        fmt::format("{}##element{}", elementName(type), type).c_str(), m_crystalType == type))
                    m_crystalType = type;
            ui::EndSelect();
        }
        // A part with names (gear, body, powers, voice...) is a list; a shape or a colour, or a part the disc did not
        // name, a slider.
        const int classParam = figures::CrystalParamIndex("Class");
        for (size_t i = 0; i < figures::CrystalParamCount; i++)
        {
            if (int(i) == classParam)
                continue; // the Class list above
            const figures::CrystalParam& p = figures::CrystalParams()[i];
            const figures::CrystalParamRange r = figures::CrystalParamValues(i, c.battleClass);
            const uint16_t none = uint16_t((1u << p.bits) - 1);
            const bool isNone = r.none && c.creation[i] == none;
            std::vector<std::pair<uint16_t, std::string>>* named = nullptr;
            if (p.kind != figures::CrystalParamKind::Shape && p.kind != figures::CrystalParamKind::Colour)
            {
                auto [found, added] = m_crystalParts.try_emplace(i);
                if (added)
                    for (int v = 0; v < figures::CrystalParamValues(i, 1).count; v++)
                        if (std::string name = collection::PartName(m_model.gameId, p.min + v, i18n::Current());
                            !name.empty())
                            found->second.emplace_back(uint16_t(v), std::move(name));
                if (!found->second.empty())
                    named = &found->second;
            }
            if (named == nullptr)
            {
                int at = isNone ? r.count : std::clamp(int(c.creation[i]) - r.first, 0, r.count - 1);
                ui::SettingRow(p.name, isNone ? Tr("None") : nullptr);
                if (ui::Slider(fmt::format("##crystalpart{}", i).c_str(), &at, 0, r.count - (r.none ? 0 : 1)))
                    c.creation[i] = uint16_t(at == r.count ? none : r.first + at);
                continue;
            }
            auto nameOf = [&](uint16_t stored) {
                for (const auto& [value, name] : *named)
                    if (value == stored)
                        return name;
                return std::to_string(p.min + stored);
            };
            ui::SettingRow(p.name);
            if (ui::BeginSelect(
                    fmt::format("##crystalpart{}", i).c_str(), isNone ? Tr("None") : nameOf(c.creation[i]).c_str()))
            {
                if (r.none && ui::SelectOption(fmt::format("{}##none{}", Tr("None"), i).c_str(), isNone))
                    c.creation[i] = none;
                for (const auto& [value, name] : *named)
                    if (value >= r.first && value < r.first + r.count &&
                        ui::SelectOption(
                            fmt::format("{}##part{}", name, value).c_str(), !isNone && c.creation[i] == value))
                        c.creation[i] = value;
                ui::EndSelect();
            }
        }
    }

    // Writes the crystal's edit when something changed; a blank one gets its first creation only with Advanced open.
    bool CollectionPage::SaveCrystal(const Figure& f, std::string* error)
    {
        const figures::CrystalStats& c = m_crystal;
        const figures::CrystalStats& base = m_crystalBase;
        const bool changed = base.hasRecipe
                                 ? c.name != base.name || c.experience != base.experience || c.gold != base.gold ||
                                       c.upgrades != base.upgrades || c.battleClass != base.battleClass ||
                                       c.creation != base.creation || m_crystalType != f.type
                                 : m_crystalAdvanced;
        if (!changed)
            return true;
        if (m_crystalType != f.type)
        {
            const collection::Toy* toy = collection::Catalogue::Get().Find(m_crystalType);
            const uint16_t shape = toy != nullptr && !toy->variants.empty() ? toy->variants.front().id : 0;
            return collection::ReplaceDump(f.path, figures::CreateCrystal(m_crystalType, shape, c), error);
        }
        return collection::WriteCrystal(f.path, c, error);
    }

    void CollectionPage::EditBottom(bool bottom)
    {
        if (bottom == m_editBottom)
            return;
        std::swap(m_edit, m_editOther);
        std::swap(m_editBase, m_editOtherBase);
        m_editBottom = bottom;
    }

    void CollectionPage::DrawFigurePage()
    {
        const Figure* found = m_model.Find(m_figure);
        if (found == nullptr)
        {
            CloseOverlay();
            return;
        }
        if (m_editing)
        {
            Figure copy = *found;
            std::optional<Figure> bottom;
            if (const collection::Card card = CardOf(*found); card.Swapper() && card.first == found)
                bottom = *card.second;
            DrawEditStats(copy, bottom ? &*bottom : nullptr);
            return;
        }
        Figure f = *found; // actions below reload the collection
        const std::string path = f.path;
        collection::Card card = CardOf(f); // actions can reload the model: both displayed halves must outlive them
        Figure partner;
        if (card.Swapper())
        {
            partner = *(card.first == &f ? card.second : card.first);
            if (card.first == &f)
                card.second = &partner;
            else
                card.first = &partner;
        }
        const bool writable = Writable(f);
        ImDrawList* draw = ImGui::GetWindowDrawList();

        // Left: the picture and what kind of toy it is.
        constexpr float Picture = 3 * ui::height::Main + ui::height::Small;
        ImGui::BeginGroup();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        draw->AddRectFilled(
            origin, ImVec2(origin.x + Picture, origin.y + Picture), ui::Col(ui::color::Inset), ui::radius::Card);
        if (!DrawSwapper(
                draw, card, ImVec2(origin.x + ui::space::XS, origin.y + ui::space::XS), Picture - 2 * ui::space::XS))
        {
            DrawPicture(draw, f.toy, f.Kind(), f.variant, ImVec2(origin.x + ui::space::XS, origin.y + ui::space::XS),
                Picture - 2 * ui::space::XS, HeldVillain(f), collection::CreationPicturePath(f));
            if (card.Swapper())
                DrawBottom(
                    draw, *card.second, ImVec2(origin.x + Picture * 0.66f, origin.y + Picture * 0.66f), Picture * 0.3f);
        }
        ImGui::Dummy(ImVec2(Picture, Picture));
        DrawSheetBadges(card, Picture);
        if (f.toy != nullptr)
        {
            ui::ButtonOptions picture;
            picture.width = Picture;
            picture.trailing = ui::Icon::ChevronDown;
            if (ui::Button(Tr("Figure picture"), picture) || m_testMenu == 4)
            {
                ui::OpenMenu("##picturemenu");
                m_testMenu = 0;
            }
            DrawPictureMenu(card);
        }
        ImGui::EndGroup();

        // Right: where it is, what it can do, the level and the facts, Details.
        ImGui::SameLine(0, ui::space::L);
        ImGui::BeginGroup();
        std::string what = f.toy != nullptr ? f.variantInfo.name : Tf("Toy type {}", f.type);
        if (card.Swapper())
            what =
                Tf("Top: {} · Bottom: {}", WithoutHalf(f.variantInfo.name), WithoutHalf(card.second->variantInfo.name));
        if (what != Name(f)) // the line only when it says more (a nickname over the toy's name)
            ui::Text(ui::TextStyle::Body, what.c_str(), ui::color::InkSoft);
        // Its version and the game it came with, when the catalogue knows them ("Series · Giants").
        if (const collection::Game* origin =
                f.toy != nullptr ? collection::Catalogue::Get().Origin(*f.toy, f.variant) : nullptr)
            ui::Text(ui::TextStyle::Body, (KindLabel(f.Kind()) + " · " + ShortGameName(origin->id)).c_str(),
                ui::color::InkSoft);
        const PortalToy* onToy = PortalToyOf(path);
        if (card.Busy())
            ui::StatusPill(ui::Status::Warning, Tf("On the portal in {}: read-only", LiveGame(f)).c_str());
        else if (onToy != nullptr)
            ui::StatusPill(ui::Status::Success, Tr("On your portal"));
        else if (int seat = m_model.SeatOf(path); seat >= 0)
            ui::StatusPill(ui::Status::Info,
                Tf("On {} at the next start of {}", SeatName(size_t(seat)), ShortGameName(m_model.gameId)).c_str());
        else
            ui::StatusPill(ui::Status::Neutral, Tr("Not on the portal"));

        const collection::Game* game = m_model.Game();
        const int seated = m_model.SeatOf(path);
        // 1. Put on the portal (of the next start), on a seat it fits.
        ui::ButtonOptions put;
        put.kind = ui::ButtonKind::Primary;
        put.trailing = ui::Icon::ChevronDown;
        put.disabled = !m_model.CanEditSeats();
        // A toy on the real portal is there already.
        if (onToy == nullptr && (ui::Button(Tr("Put on the portal"), put) || m_testMenu == 3))
        {
            ui::OpenMenu("##puton");
            m_testMenu = 0;
        }
        if (ui::BeginMenu("##puton"))
        {
            ui::Text(ui::TextStyle::Caption,
                (m_model.Live() ? Tf("Now in {}", FullGameName(m_model.gameId))
                                : Tf("At the next start of {}", FullGameName(m_model.gameId)))
                    .c_str(),
                ui::color::Dim, -1);
            for (size_t i = 0; game != nullptr && i < game->seats.size(); i++)
            {
                std::string text = SeatName(i);
                if (!m_model.seats[i].empty() && m_model.seats[i] != path)
                    if (const Figure* held = m_model.Find(m_model.seats[i]))
                        text += Tf(" (replaces {})", Name(*held));
                const bool fits = SeatAccepts(game->seats[i], f) &&
                                  (f.toy == nullptr || collection::Catalogue::Get().Accepts(m_model.gameId, f.type));
                if (ui::MenuItem((text + "##seat" + std::to_string(i)).c_str(),
                        { ui::Icon::None, seated == int(i), false, !fits || m_model.RealSeat(i) }))
                    PutOn(i, path);
            }
            if (seated >= 0)
            {
                ui::MenuSeparator();
                if (ui::MenuItem(Tr("Take it off"), { ui::Icon::Cross }))
                    TakeOff(size_t(seated));
            }
            ui::EndMenu();
        }
        // 2. Edit: the name, and the stats of a figure that keeps them.
        if (onToy == nullptr)
            ImGui::SameLine(0, ui::space::S);
        ui::ButtonOptions edit;
        edit.disabled = !writable || f.state == figures::AreaState::Damaged;
        if (ui::Button(Tr("Edit"), edit))
            OpenEdit(f);
        const bool scratch = onToy != nullptr && !onToy->copy; // no copy kept: no collection figure
        if (scratch && CanReset(f))
        {
            // No menu here, so Reset stands alone: a crystal is made again only from blank.
            ImGui::SameLine(0, ui::space::S);
            ui::ButtonOptions reset;
            reset.disabled = !writable;
            if (ui::Button(Tr("Reset to new..."), reset))
                m_confirm = "reset";
        }
        if (!scratch)
        {
            // 3. Favorite: shown first everywhere.
            ImGui::SameLine(0, ui::space::S);
            ui::ButtonOptions favourite;
            favourite.icon = ui::Icon::Star;
            if (ui::Button(f.favourite ? Tr("Favorite") : Tr("Add to favorites"), favourite))
            {
                collection::SetFavourite(path, !f.favourite);
                Reload();
            }
            // The rest.
            ImGui::SameLine(0, ui::space::S);
            ui::IconButtonOptions more;
            more.kind = ui::ButtonKind::Secondary;
            if (ui::IconButton("##figuremore", ui::Icon::More, Tr("More actions"), more) || m_testMenu == 2)
            {
                ui::OpenMenu("##figuremenu", { .alignRight = true });
                m_testMenu = 0;
            }
            DrawFigureMenu(f, writable);
        }
        if (onToy != nullptr)
            ui::Text(ui::TextStyle::Caption,
                Tr("Save writes to the toy too: keep it on the portal until it says Saved."), ui::color::Dim);
        else if (!m_model.CanEditSeats())
            ui::Text(ui::TextStyle::Caption,
                m_model.RunningGame().empty() ? Tr("Not available for this game yet")
                                              : Tr("The game is running: use its Toy Box"),
                ui::color::Dim);
        // A swapper, or a half on its own (opened with its matching half picked), mixes its halves in the carousel.
        if ((f.IsSwapTop() || f.IsSwapBottom()) && onToy == nullptr)
        {
            ui::ButtonOptions swap;
            swap.size = ui::Size::Small;
            swap.disabled = !writable || seated >= 0;
            if (seated >= 0)
                swap.tooltip = Tr("Take it off the seat first");
            if (ui::Button(Tr("Swap halves"), swap))
            {
                const std::string top = f.IsSwapTop() ? f.path : card.Swapper() ? card.first->path : std::string();
                const std::string bottom = f.IsSwapBottom() ? f.path
                                           : card.Swapper() ? card.second->path
                                                            : std::string();
                OpenSwap(top, bottom, { top }, { bottom }, false);
            }
        }
        // A figure held by a game: the lock can be broken when the game is really gone (a crash on another machine...).
        if (card.Busy())
        {
            ui::ButtonOptions release;
            release.kind = ui::ButtonKind::Danger;
            release.hold = true;
            release.tooltip = Tr(strings::ReleaseHint);
            if (ui::Button(Tr(strings::Release), release))
            {
                for (const Figure* half : card.Halves())
                    collection::BreakLock(half->path);
                Reload();
            }
        }
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        DrawFigureFacts(f);
        if (ui::BeginDisclosure("##detailsfold", Tr("Details"), &m_details))
        {
            DrawDetails(f);
            ui::EndDisclosure();
        }
        ImGui::EndGroup();
        if (m_testScrollSheet)
            ImGui::SetScrollY(ImGui::GetScrollMaxY()); // the screenshot test: the Details' end, the upgrades
        DrawConfirm(f);
    }

    void CollectionPage::DrawPictureMenu(const collection::Card& card)
    {
        if (!ui::BeginMenu("##picturemenu"))
            return;
        const std::string fallback = collection::PicturesDefault();
        const std::string everyFigure = fallback == collection::PicturesNewest ? std::string(Tr("Newest game"))
                                        : collection::Catalogue::Get().FindGame(fallback) != nullptr
                                            ? FullGameName(fallback)
                                            : std::string(Tr("Original game"));
        bool first = true;
        for (const Figure* half : card.Halves())
        {
            if (half == nullptr || half->toy == nullptr)
                continue;
            const collection::Toy& toy = *half->toy;
            const uint16_t variant = half->variant;
            ImGui::PushID(half->path.c_str());
            if (!first)
                ui::MenuSeparator();
            first = false;
            if (card.Swapper()) // which half the next rows are for
                ui::Text(ui::TextStyle::Caption, WithoutHalf(half->variantInfo.name).c_str(), ui::color::Dim, -1);
            const std::string choice = collection::PictureChoice(toy.type, variant);
            if (ui::MenuItem(Tf("Default ({})", everyFigure).c_str(), { ui::Icon::None, choice.empty() }))
                collection::SetPictureChoice(toy.type, variant, "");
            std::vector<std::string> games = collection::PictureGames(toy, variant);
            if (!choice.empty() && choice != collection::PictureOwn &&
                std::find(games.begin(), games.end(), choice) == games.end())
                games.push_back(choice); // chosen, though its pictures are gone: it can still be unticked
            for (const std::string& game : games)
                if (ui::MenuItem(FullGameName(game).c_str(), { ui::Icon::None, choice == game }))
                    collection::SetPictureChoice(toy.type, variant, game);
            if (choice == collection::PictureOwn)
                ui::MenuItem(Tr("My picture"), { ui::Icon::None, true });
            if (ui::MenuItem(Tr("Choose a picture...")))
                ChooseOwnPicture(toy.type, variant);
            if (choice == collection::PictureOwn && ui::MenuItem(Tr("Remove my picture"), { ui::Icon::Trash }))
                collection::RemoveOwnPicture(toy.type, variant);
            ImGui::PopID();
        }
        ui::EndMenu();
    }

    void CollectionPage::ChooseOwnPicture(uint16_t type, uint16_t variant)
    {
        const std::string path = ChoosePicture(m_app.m_window);
        if (path.empty())
            return;
        const collection::Image image = ReadPicture(path);
        if (image.Empty())
        {
            Toast(Tr("That file is not a picture"), ui::ToastKind::Error);
            return;
        }
        if (!collection::SetOwnPicture(type, variant, image))
            Toast(Tr("The picture could not be saved"), ui::ToastKind::Error);
    }

    // The sheet's menu: the wheel, duplicate, back up, restore, the folder; reset and delete are asked first.
    void CollectionPage::DrawFigureMenu(const Figure& f, bool writable)
    {
        if (!ui::BeginMenu("##figuremenu"))
            return;
        // "On the wheel": the in-game quick swap wheel (hold Tab or View), per game that reads the figure.
        for (const collection::Game& g : collection::Catalogue::Get().Games())
        {
            if (g.runtime.empty() || !Listed(g) || f.toy == nullptr ||
                !collection::Catalogue::Get().Accepts(g.id, f.type) ||
                !(collection::HasProgress(f) || f.toy->category == collection::Category::CreationCrystal))
                continue;
            const bool on = collection::OnWheel(g.id, f.file);
            if (ui::MenuItem(Tf("On the wheel: {}", ShortGameName(g.id)).c_str(), { ui::Icon::None, on }))
            {
                if (!collection::SetOnWheel(g.id, f.file, !on))
                    Toast(Tr("The wheel is full: take a figure off it first"), ui::ToastKind::Error);
                Reload();
            }
        }
        ui::MenuSeparator();
        // Its place in the Custom sort: picked up, the arrows carry it, A puts it down (HandleShortcuts).
        if (ui::MenuItem(Tr("Move")))
        {
            ChangeSort(collection::Sort::Custom);
            m_moving = m_focusPath = f.path;
            m_overlay = Overlay::None;
            ImGui::ClosePopupToLevel(0, true); // the sheet goes with its menu, as with its cross
            Toast(Tr("Choose its new place"));
        }
        if (ui::MenuItem(Tr("Duplicate")))
        {
            std::string error;
            std::string copy = collection::Duplicate(f.path, &error);
            Toast(copy.empty() ? Tr("Couldn't duplicate it: ") + error
                               : Tr("Duplicated: ") + datadir::Text(datadir::FromText(copy).filename()),
                copy.empty() ? ui::ToastKind::Error : ui::ToastKind::Success);
            Reload();
        }
        if (ui::MenuItem(Tr("Back up now"), { ui::Icon::None, false, false, !writable }))
        {
            std::string backup = collection::Backup(f.path);
            Toast(backup.empty() ? Tr("Couldn't back it up") : Tr("Backed up"),
                backup.empty() ? ui::ToastKind::Error : ui::ToastKind::Success);
            m_generation++; // Restore lists it
        }
        if (ui::MenuItem(
                Tr("Restore a backup..."), { ui::Icon::None, false, false, !writable || Backups(f.path).empty() }))
        {
            m_overlay = Overlay::Manage; // the backups of this figure, in Manage
            m_manageTab = 1;
            m_backupsOf = f.path;
        }
        if (ui::MenuItem(Tr("Show in folder"), { ui::Icon::Folder }))
        {
            std::string folder = collection::Folder();
            if (!OpenFolder(std::filesystem::path(std::u8string(folder.begin(), folder.end()))))
                Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
        }
        ui::MenuSeparator();
        if (CanReset(f) && ui::MenuItem(Tr("Reset to new..."), { ui::Icon::None, false, true, !writable }))
            m_confirm = "reset";
        if (ui::MenuItem(Tr("Delete..."), { ui::Icon::Trash, false, true, !writable }))
            m_confirm = "delete";
        ui::EndMenu();
    }

    // The question over the sheet before a reset or a delete: a danger dialog, the focus on Cancel.
    void CollectionPage::DrawConfirm(const Figure& f)
    {
        if (m_confirm.empty())
            return;
        const bool reset = m_confirm == "reset";
        bool open = true;
        const ui::ModalResult result =
            ui::ConfirmDialog("##confirmfigure", reset ? Tr("Reset to new") : Tr("Move to the trash"),
                (reset && f.toy != nullptr && f.toy->category == collection::Category::CreationCrystal
                        ? Tf("Reset {} to new? Its creation, name, level, gold and upgrades are lost: you create it "
                             "again in the game.",
                              Name(f))
                    : reset ? Tf("Reset {} to new? Level, gold and upgrades are lost.", Name(f))
                            : Tf("Move {} to the trash? It stays there for 30 days.", Name(f)))
                    .c_str(),
                reset ? Tr("Reset") : Tr("Move to the trash"), Tr("Cancel"), &open, ui::ModalKind::Danger);
        if (result == ui::ModalResult::None)
            return;
        m_confirm.clear();
        if (result != ui::ModalResult::Confirm)
            return;
        const std::string path = f.path;
        if (reset)
        {
            std::string error;
            const bool done = collection::ResetToNew(path, &error);
            if (const std::string picture = done ? collection::CreationPicturePath(f) : std::string(); !picture.empty())
            {
                std::error_code removed; // the creation is gone: its portrait with it
                fs::remove(datadir::FromText(picture), removed);
                collection::ForgetPictureFolders();
            }
            if (done && PortalToyOf(path) != nullptr)
                WriteToToys(CardOf(f)); // a real toy on the portal gets its reset dump, as Save does
            else
                Toast(done ? Tr("Reset to new") : Tr("Couldn't reset it: ") + error,
                    !done ? ui::ToastKind::Error : ui::ToastKind::Success);
            Reload();
        }
        else
            DeleteFigure(path);
    }

    // Moves the figure to the trash, empties its seat and goes back to the shelf, focused on the next figure. A refusal
    // is reported once, with its reason, and the sheet stays.
    void CollectionPage::DeleteFigure(const std::string& path)
    {
        std::string next;
        for (size_t i = 0; i < m_list.size(); i++)
            if (m_list[i].path == path)
            {
                if (i + 1 < m_list.size())
                    next = m_list[i + 1].path;
                else if (i > 0)
                    next = m_list[i - 1].path;
                break;
            }
        std::string error;
        if (!m_model.DeleteCard(path, &error))
        {
            Toast(Tr("Couldn't delete it: ") + error, ui::ToastKind::Error);
            return;
        }
        m_selected = next;
        m_figure.clear();
        Toast(Tr("Moved to the trash"), ui::ToastKind::Success);
        m_generation++;
        CloseOverlay();
    }

    void CollectionPage::DrawUpgradeEditor(const Figure& f)
    {
        if (f.toy == nullptr)
            return;
        const std::string language = i18n::Current();
        const collection::UpgradeTable table = collection::Upgrades(*f.toy, UpgradeGame(f), language, f.variant);
        if (table.upgrades.empty())
            return;
        // The editors' bits: the upgrade field, then the extra area's Wow Pow and the other path's (collection::EditorBits).
        uint16_t bits = collection::EditorBits(table, m_edit);
        auto setBits = [&](uint16_t edited) {
            bits = edited;
            collection::StoreEditorBits(table, edited, m_edit);
        };
        ui::SectionHeader(Tr("Upgrades"),
            Tf("{} of {}", collection::BoughtCount(table, bits), collection::MostUpgrades(table)).c_str());
        ui::ButtonOptions small;
        small.size = ui::Size::Small;
        if (ui::Button(Tr("All"), small))
            setBits(collection::AllUpgrades(table, bits));
        ImGui::SameLine(0, ui::space::XS);
        if (ui::Button(Tr("None"), small))
            setBits(collection::NoUpgrades(table, bits));
        // A vehicle: its two gauges as levels 0-5 (one bit a level, from the gauge's first), the level's text as hint.
        if (table.vehicle)
        {
            if (!ui::BeginSettings("##vehiclegauges"))
                return;
            for (int gauge = 0; gauge < 2; gauge++)
            {
                const int shift = gauge * figures::VehicleUpgradeSteps;
                int level = std::popcount(unsigned(bits >> shift & 0x1F));
                std::string hint;
                for (const auto& upgrade : table.upgrades)
                    if (level > 0 && upgrade.bit == shift + level - 1)
                        hint = collection::UpgradeLine(upgrade.description, language);
                ui::SettingRow(UpgradeGroupTitle(table,
                                   gauge == 0 ? collection::UpgradePath::Shield : collection::UpgradePath::Weapon)
                                   .c_str(),
                    hint.empty() ? nullptr : hint.c_str());
                if (ui::Slider(fmt::format("##gauge{}", gauge).c_str(), &level, 0, figures::VehicleUpgradeSteps))
                    setBits(collection::VehicleLevelBits(bits, gauge, level));
            }
            ui::EndSettings();
            DrawVehicleMods(f, table);
            return;
        }
        const auto& pictures = UpgradePictures(&f, &table);
        auto group = [&](collection::UpgradePath path, bool vertical) {
            using collection::UpgradePath;
            const int chosen = collection::ChosenPath(bits);
            const bool lit = (path != UpgradePath::First && path != UpgradePath::Second) || chosen == 0 ||
                             chosen == int(path) || table.keepsOtherPath;
            int count = 0;
            for (const auto& upgrade : table.upgrades)
                count += upgrade.path == path;
            const int columns =
                vertical ? 1 : std::max(1, std::min(count, int(ImGui::GetContentRegionAvail().x / 110)));
            UpgradeGroupHeading(
                UpgradeGroupTitle(table, path).c_str(), lit ? ui::color::Info : ui::color::Dim, columns);
            ImGui::PushID(int(path));
            if (ImGui::BeginTable("##tiles", columns, ImGuiTableFlags_SizingStretchSame))
            {
                for (size_t i = 0; i < table.upgrades.size(); i++)
                {
                    const collection::Upgrade& upgrade = table.upgrades[i];
                    if (upgrade.path != path)
                        continue;
                    ImGui::TableNextColumn();
                    if (UpgradeTile(UpgradeTitle(table, upgrade, language),
                            collection::UpgradeLine(upgrade.description, language), upgrade.price,
                            collection::UpgradeBought(table, bits, upgrade),
                            collection::UpgradeGreyed(table, bits, upgrade), "##upgrade" + std::to_string(i),
                            pictures[i], ImGui::GetContentRegionAvail().x))
                        setBits(collection::ToggleUpgrade(table, bits, upgrade));
                }
                ImGui::EndTable();
            }
            ImGui::PopID();
        };
        for (const auto& row : UpgradeEditorGroups(table))
        {
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            const bool paths = row[0] == collection::UpgradePath::First || row[0] == collection::UpgradePath::Second;
            if (paths && ImGui::BeginTable("##paths", 2, ImGuiTableFlags_SizingStretchSame))
            {
                ImGui::TableNextRow();
                for (collection::UpgradePath path : row)
                {
                    ImGui::TableSetColumnIndex(path == collection::UpgradePath::First ? 0 : 1);
                    group(path, true);
                }
                ImGui::EndTable();
            }
            else if (!paths)
                group(row[0], false);
        }
    }

    // A vehicle's mods (figures::VehicleModsOwned): per kind its four, the fitted one picked by its tile, each unlocked by
    // its checkbox (the fitted one always); All unlocks every one, None only the fitted ones.
    void CollectionPage::DrawVehicleMods(const Figure& f, const collection::UpgradeTable& table)
    {
        constexpr int perKind = figures::VehicleModsPerKind;
        if (table.mods.size() != size_t(figures::VehicleModKinds * perKind))
            return;
        int owned = 0;
        for (int kind = 0; kind < figures::VehicleModKinds; kind++)
            owned += std::popcount(unsigned(figures::VehicleModsOwned(m_edit, kind)));
        ImGui::PushID("##mods");
        ui::SectionHeader(Tr("Mods"), Tf("{} of {}", owned, table.mods.size()).c_str());
        ui::ButtonOptions small;
        small.size = ui::Size::Small;
        const bool all = ui::Button(Tr("All"), small);
        ImGui::SameLine(0, ui::space::XS);
        const bool none = ui::Button(Tr("None"), small);
        for (int kind = 0; kind < figures::VehicleModKinds; kind++)
            if (all || none)
                figures::SetVehicleModsOwned(
                    m_edit, kind, all ? 0x0F : uint8_t(1u << figures::VehicleModFitted(m_edit, kind)));
        const auto& pictures = UpgradePictures(&f, &table);
        const char* const kinds[] = { Tr("Performance mods"), Tr("Specialty mods"), Tr("Horns") };
        for (int kind = 0; kind < figures::VehicleModKinds; kind++)
        {
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            const int columns = std::max(1, std::min(perKind, int(ImGui::GetContentRegionAvail().x / 110)));
            UpgradeGroupHeading(kinds[kind], ui::color::Info, columns);
            ImGui::PushID(kind);
            if (ImGui::BeginTable("##modtiles", columns, ImGuiTableFlags_SizingStretchSame))
            {
                const uint8_t bits = figures::VehicleModsOwned(m_edit, kind);
                for (int i = 0; i < perKind; i++)
                {
                    const size_t slot = size_t(kind * perKind + i);
                    ImGui::TableNextColumn();
                    if (UpgradeTile(table.mods[slot].name, std::string(), 0, (bits >> i & 1) != 0, false,
                            "##mod" + std::to_string(slot), pictures[table.upgrades.size() + slot],
                            ImGui::GetContentRegionAvail().x, i == figures::VehicleModFitted(m_edit, kind)))
                    {
                        figures::SetVehicleModsOwned(m_edit, kind, uint8_t(bits | 1u << i));
                        figures::SetVehicleModFitted(m_edit, kind, i);
                    }
                    // The fitted one stays unlocked: the game puts mod 0 back otherwise.
                    const bool fitted = i == figures::VehicleModFitted(m_edit, kind);
                    bool unlocked = (figures::VehicleModsOwned(m_edit, kind) >> i & 1) != 0;
                    ImGui::BeginDisabled(fitted);
                    if (ui::Checkbox(fmt::format("{}##unlocked{}", Tr("Unlocked"), slot).c_str(), &unlocked))
                        figures::SetVehicleModsOwned(
                            m_edit, kind, uint8_t(unlocked ? bits | 1u << i : bits & ~(1u << i)));
                    ImGui::EndDisabled();
                }
                ImGui::EndTable();
            }
            ImGui::PopID();
        }
        ImGui::PopID();
    }

    bool CollectionPage::UpgradeTile(const std::string& title, const std::string& description, int gold, bool bought,
        bool greyed, const std::string& id, const std::string& picturePath, float width, std::optional<bool> chosen)
    {
        // Capped so a path's single column (half the page) does not blow the pictures up; centred in the column.
        const float column = width - 2 * ui::focus::Reach;
        width = std::clamp(column, 1.0f, 180.0f);
        // The card is the picture (3:2), the title and price under it.
        const float pad = ui::space::XS, cardHeight = std::round(width / 1.5f);
        const ImVec2 titleSize = ui::TextSize(ui::TextStyle::Caption, title.c_str(), nullptr, false, width);
        const std::string price = gold > 0 ? Tf("{} gold", ui::FormatNumber(gold)) : "";
        const float height =
            cardHeight + ui::space::XXS + titleSize.y + (price.empty() ? 0 : ui::space::XXS + ui::type::Caption);
        if (greyed)
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::DisabledAlpha);
        ImGui::SetCursorPosX(
            ImGui::GetCursorPosX() + ui::focus::Reach + std::max(0.0f, std::floor((column - width) / 2)));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ui::focus::Reach);
        const bool pressed = ui::Hit((title + id).c_str(), ImVec2(width, height));
        const ImVec2 at = ImGui::GetItemRectMin(), end(at.x + width, at.y + cardHeight);
        const ui::State state = ui::ItemState();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(at, end, ui::Col(state.hovered || state.focused ? ui::color::InsetHover : ui::color::Inset),
            ui::radius::Control);
        if (!picturePath.empty())
            DrawUpgradePicture(draw, picturePath, at, ImVec2(width, cardHeight));
        draw->AddRect(at, end,
            ui::Col(chosen.value_or(bought) ? ui::color::AccentFill
                    : state.hovered         ? ui::color::Edge
                                            : ui::color::Hairline),
            ui::radius::Control);
        // The bought mark on a backing, so it reads on any picture.
        const ImVec2 mark(end.x - pad - ui::icon::Small, end.y - pad - ui::icon::Small),
            markEnd(mark.x + ui::icon::Small, mark.y + ui::icon::Small);
        draw->AddRectFilled(mark, markEnd, ui::Col(ui::color::Surface), ui::radius::Control);
        draw->AddRect(mark, markEnd, ui::Col(bought ? ui::color::AccentFill : ui::color::Edge), ui::radius::Control);
        if (bought)
            ui::DrawIcon(draw, ui::Icon::Check, ImVec2(mark.x + ui::icon::Small / 2, mark.y + ui::icon::Small / 2),
                ui::icon::Small, ui::Col(ui::color::AccentFill));
        ui::PushText(ui::TextStyle::Caption);
        const float titleY = end.y + ui::space::XXS;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(at.x, titleY), ui::Col(ui::color::Ink),
            title.c_str(), nullptr, width);
        if (!price.empty())
            draw->AddText(ImVec2(at.x, titleY + titleSize.y + ui::space::XXS), ui::Col(ui::color::Dim), price.c_str());
        ui::PopText();
        if (state.focused)
            ui::FocusRing(at, end, ui::radius::Control);
        if (!description.empty())
            ui::Tooltip(description.c_str());
        if (greyed)
            ImGui::PopStyleVar();
        ImGui::Dummy(ImVec2(0, ui::focus::Reach));
        return pressed;
    }

    const std::vector<std::string>& CollectionPage::UpgradePictures(
        const collection::Figure* f, const collection::UpgradeTable* table)
    {
        const bool crystal = f == nullptr || table == nullptr;
        const collection::Toy* toy = crystal ? collection::Catalogue::Get().Find(m_crystalType) : f->toy;
        const std::string key =
            !crystal ? fmt::format("{}:{}:{}:{}", f->type, f->variant, UpgradeGame(*f), table->upgrades.size())
                     : fmt::format("crystal:{}:{}", m_crystal.battleClass, m_crystalType);
        const std::string stamp =
            fmt::format("{}:{}", collection::PictureGeneration(), SDL_GetTicks() / 2000); // new discs read, choices
        if (m_upgradePictures.size() > 16)
            m_upgradePictures.clear();
        std::vector<std::string>& paths = m_upgradePictures[key];
        std::vector<std::string>& seen = m_upgradePictures[key + "#stamp"];
        if (seen.empty() || seen[0] != stamp)
        {
            seen = { stamp };
            paths.clear();
            if (toy != nullptr && !crystal)
                paths = collection::UpgradePicturePaths(*toy, f->variant, *table);
            else if (toy != nullptr)
                for (int bit = 0; bit < figures::CrystalUpgradeCount; bit++)
                    paths.push_back(collection::UpgradeIconPath(
                        "imaginators", collection::CrystalUpgradeIcon(m_crystal.battleClass, toy->element, bit)));
            paths.resize(crystal ? size_t(figures::CrystalUpgradeCount) : table->upgrades.size() + table->mods.size());
        }
        return paths;
    }

    // A creation crystal's upgrades: per kind of attack its attacks, the chosen one picked here and mastered or not; then
    // the Soul Gem. The specialist unlock (bit 10) is not shown: mastering a specialist attack sets it.
    void CollectionPage::DrawCrystalUpgrades()
    {
        figures::CrystalStats& c = m_crystal;
        constexpr uint16_t unlock = 1u << 10;
        ui::SectionHeader(Tr("Upgrades"),
            Tf("{} of {}", std::popcount(unsigned(c.upgrades & ~unlock)), figures::CrystalUpgradeCount - 1).c_str());
        ui::ButtonOptions small;
        small.size = ui::Size::Small;
        if (ui::Button(Tr("All"), small))
            c.upgrades = figures::CrystalUpgradeMask;
        ImGui::SameLine(0, ui::space::XS);
        if (ui::Button(Tr("None"), small))
            c.upgrades &= unlock;
        const collection::Toy* toy = collection::Catalogue::Get().Find(m_crystalType);
        const collection::Element element = toy != nullptr ? toy->element : collection::Element::Fire;
        const std::string language = i18n::Current();
        const char* const groups[] = { Tr("Elemental attack"), Tr("Primary attack"), Tr("Specialist attack"),
            Tr("Soul Gem") };
        for (int g = 0; g < int(figures::CrystalUpgradeGroups.size()); g++)
        {
            const figures::CrystalUpgradeGroup& group = figures::CrystalUpgradeGroups[size_t(g)];
            const bool soulGem = g == 3;
            const int count = soulGem ? 1 : std::min(group.count, 4);
            const int chosen = soulGem ? 0 : collection::CrystalAttack(c, g, element);
            ImGui::Dummy(ImVec2(0, ui::space::XXS));
            const int columns = std::max(1, std::min(count, int(ImGui::GetContentRegionAvail().x / 110)));
            UpgradeGroupHeading(groups[g], ui::color::Info, columns);
            ImGui::PushID(g);
            if (ImGui::BeginTable("##crystaltiles", columns, ImGuiTableFlags_SizingStretchSame))
            {
                for (int i = 0; i < count; i++)
                {
                    const int bit = soulGem ? group.firstBit : collection::CrystalMasteredBit(c.battleClass, g, i);
                    const std::string mastered = collection::CrystalUpgradeName(c.battleClass, bit, language);
                    std::string title = soulGem ? mastered
                                                : collection::PartName(m_model.gameId,
                                                      collection::CrystalAttackPart(c, g, element, i), language);
                    if (title.empty())
                        title = soulGem ? std::string(groups[g]) : Tf("Attack {}", i + 1);
                    ImGui::TableNextColumn();
                    const bool bought = (c.upgrades >> bit & 1) != 0;
                    if (UpgradeTile(title, soulGem ? std::string() : mastered, soulGem ? group.price : 0, bought, false,
                            "##crystalup" + std::to_string(bit), UpgradePictures()[size_t(bit)],
                            ImGui::GetContentRegionAvail().x, soulGem ? std::optional<bool>() : i == chosen))
                    {
                        if (soulGem)
                            c.upgrades ^= uint16_t(1u << bit);
                        else
                            collection::SetCrystalAttack(c, g, element, i);
                    }
                }
                ImGui::EndTable();
            }
            if (!soulGem)
            {
                bool mastered = (c.upgrades >> collection::CrystalMasteredBit(c.battleClass, g, chosen) & 1) != 0;
                if (ui::Checkbox(
                        fmt::format("{} ({})##mastered", Tr("Mastered"), Tf("{} gold", ui::FormatNumber(group.price)))
                            .c_str(),
                        &mastered))
                    collection::SetCrystalMastered(c, g, chosen, mastered);
            }
            ImGui::PopID();
        }
    }

    // Edit: the name the lists show, and for a figure that keeps them, its level, experience, gold, hero points, Heroic
    // Challenges, hat and the nickname the game shows.
    void CollectionPage::DrawEditStats(const Figure& figure, const Figure* bottom)
    {
        if (bottom == nullptr)
            m_editBottom = false;
        else
        {
            const char* const halves[] = { Tr("Top"), Tr("Bottom") };
            int half = m_editBottom ? 1 : 0;
            if (ui::Segmented("##edithalf", halves, &half, 0, bottom->state == figures::AreaState::Damaged))
                EditBottom(half == 1);
            ImGui::Dummy(ImVec2(0, ui::space::XS));
        }
        const bool crystal = IsCrystal(figure) && figure.state != figures::AreaState::Damaged;
        if (crystal)
        {
            const char* const tabs[] = { Tr("Stats"), Tr("Advanced") };
            int tab = m_crystalAdvanced ? 1 : 0;
            if (ui::Segmented("##crystaltab", tabs, &tab))
            {
                m_crystalAdvanced = tab == 1;
                m_sheetTop = true; // each tab opens at its top
            }
            ImGui::Dummy(ImVec2(0, ui::space::XS));
        }
        const Figure& f = m_editBottom ? *bottom : figure;
        ui::Text(ui::TextStyle::Body,
            (f.variantInfo.name != Name(f) ? Name(f) + " · " + f.variantInfo.name : Name(f)).c_str(),
            ui::color::InkSoft);
        const bool pairedBottom = m_editBottom;
        // A bottom keeps only its upgrades: the top carries the level, gold, hat, hero points and nickname.
        const bool progress = collection::HasProgress(f) && f.state != figures::AreaState::Damaged;
        const bool stats = progress && !f.IsSwapBottom();
        const bool trap = IsTrap(f) && f.state != figures::AreaState::Damaged && !VillainsOf(f).empty();
        const std::vector<const collection::Toy*> trophyVillains = TrophyVillainsOf(f);
        // A vehicle: its gearbits and the garage's upgrades, once the game used it (its first use writes beside them).
        const bool vehicle = collection::EditsVehicle(f);
        // The fields scroll above the Save row (the upgrades list makes the sheet taller than a small window).
        if (std::exchange(m_sheetTop, false))
            ImGui::SetNextWindowScroll(ImVec2(0.0f, 0.0f));
        ui::BeginRoomyChild("##editbody",
            ImVec2(0, OverlayBody(4 * ui::height::Main, 3 * ui::height::Main, 8 * ui::height::Main)),
            ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
        ImGui::SetScrollX(0.0f);
        if (!pairedBottom && ui::BeginSettings("##edit"))
        {
            if (crystal && m_crystalAdvanced)
                DrawCrystalAdvanced(f);
            else
            {
                ui::SettingRow(Tr("Name in the lists"), Tr("Empty: the toy's name"));
                ui::TextFieldOptions nameOptions;
                nameOptions.hint = f.variantInfo.name.c_str();
                ui::TextField("##label", m_label, sizeof(m_label), nameOptions);
            }
            if (trap)
            {
                // One list and one switch: the villain the trap plays, and whether it is evolved. The game reads them
                // when the trap is put on the portal, so the trap is off it while this is open (Edit needs it free).
                const std::vector<const collection::Villain*> villains = VillainsOf(f);
                const auto chosen = std::find_if(villains.begin(), villains.end(), [&](const collection::Villain* v) {
                    return v->id == m_edit.villain + figures::VillainResourceBase;
                });
                ui::SettingRow(Tr("Villain"), Tr("The one this trap holds"));
                ui::SelectOptions villainSelect;
                if (chosen != villains.end())
                    villainSelect.picture = VillainPicture(**chosen);
                if (ui::BeginSelect(
                        "##villain", chosen != villains.end() ? (*chosen)->name.c_str() : Tr("None"), villainSelect))
                {
                    if (ui::SelectOption(Tr("None"), m_edit.villain == 0))
                    {
                        m_edit.villain = 0; // Save empties the trap
                        m_edit.villainEvolved = false;
                    }
                    for (const collection::Villain* villain : villains)
                        if (const uint16_t stored = uint16_t(villain->id - figures::VillainResourceBase);
                            ui::SelectOption(fmt::format("{}##villain{}", villain->name, villain->id).c_str(),
                                m_edit.villain == stored, false, VillainPicture(*villain)) &&
                            m_edit.villain != stored)
                        {
                            m_edit.villain = stored;
                            m_edit.villainEvolved = false;
                        }
                    ui::EndSelect();
                }
                ui::SettingRow(Tr("Evolved"), Tr("Its evolved look"));
                ui::Toggle("##evolved", &m_edit.villainEvolved, m_edit.villain == 0);
            }
            if (vehicle)
            {
                ui::SettingRow(Tr("Gearbits"), Tf("0 to {}", ui::FormatNumber(figures::MaxGearbits)).c_str());
                ui::TextFieldOptions digits;
                digits.flags = ImGuiInputTextFlags_CallbackCharFilter;
                digits.callback = DigitsOnly;
                char gearbits[8];
                snprintf(gearbits, sizeof gearbits, "%u", unsigned(figures::Gearbits(m_edit)));
                if (ui::TextField("##gearbits", gearbits, sizeof gearbits, digits))
                    figures::SetGearbits(m_edit, uint32_t(NumberFromText(gearbits, figures::MaxGearbits)));
            }
            // A racing trophy: one switch per villain it can capture. A captured one races in Racing, with its vehicle.
            for (size_t i = 0; i < trophyVillains.size(); i++)
            {
                const uint8_t captured = figures::TrophyVillains(m_edit);
                bool on = (captured >> i & 1) != 0;
                ui::SettingRow(trophyVillains[i]->name.c_str(), Tr("Captured: it races in Racing"));
                if (ui::Toggle(fmt::format("##captured{}", i).c_str(), &on))
                    figures::SetTrophyVillains(
                        m_edit, uint8_t(on ? captured | (1u << i) : captured & ~(1u << i) & 0x0F));
            }
            if (stats)
            {
                // The limits of the portal's game: Spyro's Adventure edits its own part (up to level 10, its hat in the first
                // area), Giants the first two parts (up to 15) and its hat, Swap Force all three (up to 20); the rest of the figure stays as it is.
                const int cap = figures::LevelCap(m_model.gameId);
                int level = figures::LevelForExperience(figures::ExperienceFor(m_edit, cap), cap);
                ui::SettingRow(Tf("Level in {}", ShortGameName(m_model.gameId)).c_str(), Tf("1 to {}", cap).c_str());
                if (ui::Slider("##level", &level, 1, cap))
                    figures::SetExperienceFor(m_edit, cap, figures::LevelExperience[std::clamp(level, 1, cap) - 1]);
                ui::TextFieldOptions digits;
                digits.flags = ImGuiInputTextFlags_CallbackCharFilter;
                digits.callback = DigitsOnly;
                const int experienceMost = int(figures::LevelExperience[cap - 1]);
                ui::SettingRow(Tr("Experience"), Tf("0 to {}", ui::FormatNumber(experienceMost)).c_str());
                char experience[12];
                snprintf(experience, sizeof experience, "%u", unsigned(figures::ExperienceFor(m_edit, cap)));
                if (ui::TextField("##xp", experience, sizeof experience, digits))
                    figures::SetExperienceFor(m_edit, cap, uint32_t(NumberFromText(experience, experienceMost)));
                // Giants and later: the hat picker, the game's hats by name (the catalogue's "hats"), given as that game
                // gives one (figures::SetHatFor: the hat goes to the slot of its year, the slots the game reads cleared).
                const collection::Game* game = m_model.Game();
                if (game != nullptr && !game->hats.empty())
                {
                    const uint16_t worn = figures::HatFor(m_edit, m_model.gameId);
                    ui::SettingRow(Tr("Hat"), Tf("As {} gives one", ShortGameName(m_model.gameId)).c_str());
                    if (ui::BeginSelect("##hat", worn == 0 ? Tr("No hat") : HatText(worn).c_str()))
                    {
                        if (ui::SelectOption(Tr("No hat"), worn == 0))
                            figures::SetHatFor(m_edit, m_model.gameId, 0);
                        // Each hat with its icon when an installed game's disc has it (clipped: only the rows shown
                        // ask for theirs).
                        std::vector<uint16_t> numbers;
                        for (const auto& [number, name] : game->hats)
                            numbers.push_back(number);
                        ImGuiListClipper clipper;
                        clipper.Begin(int(numbers.size()));
                        while (clipper.Step())
                            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
                            {
                                const uint16_t number = numbers[size_t(i)];
                                if (ui::SelectOption(fmt::format("{}##hat{}", HatText(number), number).c_str(),
                                        worn == number, false, HatPicture(number)))
                                    figures::SetHatFor(m_edit, m_model.gameId, number);
                            }
                        ui::EndSelect();
                    }
                }
                ui::SettingRow(Tr("Gold"), Tf("0 to {}", ui::FormatNumber(figures::MaxGold)).c_str());
                char gold[8];
                snprintf(gold, sizeof gold, "%u", unsigned(m_edit.gold));
                if (ui::TextField("##gold", gold, sizeof gold, digits))
                    m_edit.gold = GoldFromText(gold);
                // The gold bank, in the collection's own folder only (not a room's, not a portal toy without a copy).
                if (m_model.sourceFolder.empty() && std::any_of(m_model.figures.begin(), m_model.figures.end(),
                                                        [&](const Figure& own) { return own.path == f.path; }))
                    DrawGoldBank(f);
                constexpr int MaxHeroPoints = 100;
                ui::SettingRow(Tr("Hero points"), Tf("0 to {}", MaxHeroPoints).c_str());
                char hero[8];
                snprintf(hero, sizeof hero, "%d", int(m_edit.heroPoints));
                if (ui::TextField("##hero", hero, sizeof hero, digits))
                    m_edit.heroPoints = uint16_t(NumberFromText(hero, MaxHeroPoints));
                if (HasHeroicChallenges(f.type))
                {
                    ui::SettingRow(Tr("Heroic challenges"), Tf("0 to {}", 32).c_str());
                    int heroic = std::popcount(m_edit.heroicChallenges);
                    if (ui::Slider("##heroic", &heroic, 0, 32))
                        m_edit.heroicChallenges = HeroicChallengeBits(heroic);
                }
                ui::SettingRow(Tr("Nickname"), Tr("The name the game shows, up to 16 characters"));
                ui::TextField("##nick", m_nickname, sizeof(m_nickname));
            }
            if (crystal && !m_crystalAdvanced)
                DrawCrystalStats();
            ui::EndSettings();
        }
        if (crystal && !m_crystalAdvanced && m_crystalBase.hasRecipe)
            DrawCrystalUpgrades();
        if (figures::IsVehicleType(f.type) && f.state == figures::AreaState::Blank)
            ui::Text(ui::TextStyle::Caption, Tr("Drive it once in the game to edit its gearbits and upgrades."),
                ui::color::Dim);
        if (progress || vehicle)
            DrawUpgradeEditor(f);
        if (m_testScrollSheet)
            ImGui::SetScrollY(ImGui::GetScrollMaxY()); // the screenshot test: the upgrades at the end
        ui::EndRoomyChild();
        ImGui::Dummy(ImVec2(0, ui::space::XXS));
        ui::ModalResult result = OverlayActions(Tr("Cancel"), Tr("Save"));
        // None takes every villain of the trap, the ones no screen shows too: asked first.
        if (result == ui::ModalResult::Confirm && trap && m_edit.villain == 0 && m_editBase.villain != 0 &&
            collection::HoldsHiddenVillains(f.path))
        {
            m_askEmptyTrap = true;
            result = ui::ModalResult::None;
        }
        if (m_askEmptyTrap)
        {
            bool open = true;
            const ui::ModalResult answer = ui::ConfirmDialog("##emptytrap", Tr("Empty the trap"),
                Tf("{} also holds villains not shown here. They will go too.", Name(f)).c_str(), Tr("Empty the trap"),
                Tr("Cancel"), &open, ui::ModalKind::Danger);
            m_askEmptyTrap = answer == ui::ModalResult::None;
            if (answer == ui::ModalResult::Confirm)
                result = answer;
        }
        if (result == ui::ModalResult::Cancel)
            m_editing = false;
        else if (result == ui::ModalResult::Confirm)
        {
            std::string error;
            if (ApplyEdits(figure, bottom, &error))
            {
                const collection::Card card = CardOf(figure);
                const std::vector<const Figure*> halves = card.Halves();
                const bool toToy = std::any_of(halves.begin(), halves.end(),
                    [&](const Figure* half) { return PortalToyOf(half->path) != nullptr; });
                if (toToy)
                    WriteToToys(card); // its own toast: the toy answers later
                else
                    Toast(Tr("Saved"), ui::ToastKind::Success);
                m_editing = false;
                Reload();
            }
            else
                Toast(Tr("Couldn't save it: ") + error, ui::ToastKind::Error);
        }
    }

    void CollectionPage::DrawGoldBank(const Figure& f)
    {
        // Gold on the dump now (m_editBase), not a value typed in the Gold field and not saved yet.
        const int gold = int(m_editBase.gold);
        const long long amount = NumberFromText(m_bankAmount, collection::MaxBankGold);
        ui::SettingRow(Tr("Gold bank"),
            Tf("{} gold, kept in this collection, not on the toys", ui::FormatNumber(m_model.bankGold)).c_str());
        ui::TextFieldOptions digits;
        digits.flags = ImGuiInputTextFlags_CallbackCharFilter;
        digits.callback = DigitsOnly;
        digits.hint = Tr("Amount");
        ui::ButtonOptions deposit, withdraw;
        digits.width = ImGui::GetContentRegionAvail().x - ui::ButtonWidth(Tr("Deposit"), deposit) -
                       ui::ButtonWidth(Tr("Withdraw"), withdraw) - 2 * ui::space::S;
        ui::TextField("##bankamount", m_bankAmount, sizeof m_bankAmount, digits);
        ImGui::SameLine(0, ui::space::S);
        deposit.disabled = amount < 1 || amount > gold;
        withdraw.disabled = amount < 1 || amount > std::min<long long>(m_model.bankGold, figures::MaxGold - gold);
        const bool in = ui::Button(Tr("Deposit"), deposit);
        ImGui::SameLine(0, ui::space::S);
        const bool out = ui::Button(Tr("Withdraw"), withdraw);
        if (!in && !out)
            return;
        std::string error;
        if (!(in ? collection::DepositGold(f.path, int(amount), &error)
                 : collection::WithdrawGold(f.path, int(amount), &error)))
        {
            Toast(Tr("Couldn't move the gold: ") + error, ui::ToastKind::Error);
            return;
        }
        Figure now;
        if (collection::Read(f.path, now))
            m_edit.gold = m_editBase.gold = now.stats.gold;
        m_bankAmount[0] = 0;
        const collection::Card card = CardOf(f);
        const std::vector<const Figure*> halves = card.Halves();
        if (std::any_of(
                halves.begin(), halves.end(), [&](const Figure* half) { return PortalToyOf(half->path) != nullptr; }))
            WriteToToys(card);
        else
            Toast(Tr("Saved"), ui::ToastKind::Success);
        Reload();
    }

    bool CollectionPage::ApplyEdits(const Figure& figure, const Figure* bottom, std::string* error)
    {
        const Figure& f = m_editBottom && bottom != nullptr ? *bottom : figure;
        const bool trap = IsTrap(f) && f.state != figures::AreaState::Damaged && !VillainsOf(f).empty();
        const std::vector<const collection::Toy*> trophyVillains = TrophyVillainsOf(f);
        bool saved = true;
        if (collection::CleanLabel(m_label) != figure.label)
            saved = collection::SetLabel(figure.path, m_label);
        // The figure as it is now (a game may have played it since the editor opened), with only the fields
        // changed here. Only the name changed: no write to the figure (and no backup of it).
        auto saveStats = [&](const Figure& half, const figures::FigureStats& base, const figures::FigureStats& edit,
                             const std::string& nickname) {
            if (!(collection::HasProgress(half) || collection::EditsVehicle(half)) ||
                half.state == figures::AreaState::Damaged)
                return true;
            const bool changed = edit.experience != base.experience || edit.giantsExperience != base.giantsExperience ||
                                 edit.swapForceExperience != base.swapForceExperience || edit.gold != base.gold ||
                                 edit.heroPoints != base.heroPoints || edit.heroicChallenges != base.heroicChallenges ||
                                 !figures::SameHats(edit, base) || edit.upgrades != base.upgrades ||
                                 edit.wowPow != base.wowPow || edit.otherPathUpgrades != base.otherPathUpgrades ||
                                 figures::NicknameUtf8(base) != Trimmed(nickname);
            return !changed || SaveEditedStats(half.path, base, edit, nickname, error);
        };
        const figures::FigureStats& topEdit = m_editBottom ? m_editOther : m_edit;
        const figures::FigureStats& topBase = m_editBottom ? m_editOtherBase : m_editBase;
        if (saved)
            saved = saveStats(figure, topBase, topEdit, m_nickname);
        if (saved && bottom != nullptr)
        {
            const figures::FigureStats& bottomBase = m_editBottom ? m_editBase : m_editOtherBase;
            saved =
                saveStats(*bottom, bottomBase, m_editBottom ? m_edit : m_editOther, figures::NicknameUtf8(bottomBase));
        }
        if (saved && IsCrystal(figure) && figure.state != figures::AreaState::Damaged)
            saved = SaveCrystal(figure, error);
        if (saved && trap &&
            (m_edit.villain != m_editBase.villain || m_edit.villainEvolved != m_editBase.villainEvolved))
            saved = collection::SetTrapVillain(f.path, uint8_t(m_edit.villain), m_edit.villainEvolved, error);
        if (saved && !trophyVillains.empty() && figures::TrophyVillains(m_edit) != figures::TrophyVillains(m_editBase))
            saved = collection::SetTrophyVillains(f.path, figures::TrophyVillains(m_edit), error);
        if (!saved && error->empty())
            *error = Tr("the collection's index can't be written");
        return saved;
    }
}
