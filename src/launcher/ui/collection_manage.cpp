// Manage: the trash, backups, import and export, unknown toys, the tidy of the starters the game made on its own.
// Also the screenshot test's scratch collection (Seed, TestScreen).
#include "launcher/ui/launcher_app.h"
#include "launcher/env.h"
#include "launcher/ui/launcher_ui.h"
#include "shared/collection/datadir.h"
#include <algorithm>
#include <atomic>
#include <fmt/format.h>
#include <fstream>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace launcher_ui
{
    namespace fs = std::filesystem;
    using collection::Figure;

    namespace
    {
        namespace strings
        {
            constexpr const char* DeleteForGood = N_("Erase"); // "Delete" is the key's name
            constexpr const char* DeleteForGoodHint = N_("Hold to delete it for good.");
        }

        std::vector<std::string> ChooseFigureFiles(SDL_Window* window)
        {
            static std::string filterName;
            filterName =
                Tr("Figure dumps (.sky, .bin, .dmp)"); // the dialog is asynchronous: the text must outlive this call
            static SDL_DialogFileFilter filters[1];
            filters[0] = { filterName.c_str(), "sky;bin;dmp" };
            return ChooseFiles(window, SDL_FILEDIALOG_OPENFILE, Tr("Import figures"), filters, true);
        }

        std::string ChooseFolder(SDL_Window* window, const char* title)
        {
            const std::vector<std::string> paths = ChooseFiles(window, SDL_FILEDIALOG_OPENFOLDER, title, {}, false);
            return paths.empty() ? std::string() : paths.front();
        }

        // The figures to a folder the player picks: what to tell, empty when the player cancels.
        std::string ExportFigures(SDL_Window* window, const std::vector<std::string>& paths)
        {
            const std::string folder = ChooseFolder(window, Tr("Export the figures to"));
            if (folder.empty())
                return {};
            const int count = collection::Export(paths, folder);
            return count == 1 ? Tf("Exported {} figure to {}", count, folder)
                              : Tf("Exported {} figures to {}", count, folder);
        }
    }

    std::vector<std::string> ChooseFiles(SDL_Window* window, SDL_FileDialogType type, const char* title,
        std::span<const SDL_DialogFileFilter> filters, bool many, const char* location)
    {
        struct Result
        {
            std::atomic<bool> done{ false };
            std::vector<std::string> paths;
        } result;
        SDL_PropertiesID properties = SDL_CreateProperties();
        if (!filters.empty())
        {
            SDL_SetPointerProperty(
                properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, const_cast<SDL_DialogFileFilter*>(filters.data()));
            SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, int(filters.size()));
        }
        if (title != nullptr)
            SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, title);
        if (location != nullptr)
            SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_LOCATION_STRING, location);
        SDL_SetBooleanProperty(properties, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, many);
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window);
        SDL_ShowFileDialogWithProperties(
            type,
            [](void* userdata, const char* const* files, int) {
                auto* chosen = static_cast<Result*>(userdata);
                for (const char* const* file = files; file != nullptr && *file != nullptr; file++)
                    chosen->paths.emplace_back(*file);
                chosen->done = true;
            },
            &result, properties);
        SDL_DestroyProperties(properties);
        while (!result.done)
        {
            SDL_PumpEvents();
            SDL_Delay(10);
        }
        return result.paths;
    }

    void SDLCALL FolderAnswer::Chosen(void* self, const char* const* folders, int)
    {
        auto* answer = static_cast<FolderAnswer*>(self);
        std::lock_guard lock(answer->mutex);
        if (folders != nullptr && folders[0] != nullptr)
            answer->folder = folders[0];
    }

    std::string FolderAnswer::Take()
    {
        std::lock_guard lock(mutex);
        return std::exchange(folder, std::string());
    }

    void CollectionPage::ExportTo(const std::vector<std::string>& paths)
    {
        if (const std::string told = ExportFigures(m_app.m_window, paths); !told.empty())
            Toast(told, ui::ToastKind::Success);
    }

    // "Export first" before uninstalling: every figure of the collection, to a folder the player picks.
    void App::ExportFiguresFirst()
    {
        std::vector<std::string> paths;
        for (const Figure& figure : collection::List())
            paths.push_back(figure.path);
        if (const std::string told = ExportFigures(m_window, paths); !told.empty())
            Toast(told, ui::ToastKind::Success);
    }

    void CollectionPage::DrawManage()
    {
        RefreshDisk();
        size_t unknown = std::count_if(
            m_model.figures.begin(), m_model.figures.end(), [](const Figure& f) { return f.toy == nullptr; });
        const std::string tabs[] = { Tf("Trash · {}", m_trash.size()), Tr("Backups"), Tr("Import and export"),
            Tf("Unknown toys · {}", unknown), Tf("Tidy · {}", m_starters) };
        const char* labels[] = { tabs[0].c_str(), tabs[1].c_str(), tabs[2].c_str(), tabs[3].c_str(), tabs[4].c_str() };
        ui::TabsOptions options;
        options.focusSelected = m_manageFresh;
        m_manageFresh = false;
        ui::Tabs("##managetabs", labels, &m_manageTab, options);
        ui::BeginRoomyChild("##managebody",
            ImVec2(0, OverlayBody(3 * ui::height::Main, 3 * ui::height::Main, 6 * ui::height::Main)),
            ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
        ImGui::SetScrollX(0.0f);
        switch (m_manageTab)
        {
        case 0: DrawTrash(); break;
        case 1: DrawBackups(); break;
        case 2: DrawImportExport(); break;
        case 3: DrawUnknown(); break;
        default: DrawTidy(); break;
        }
        ui::EndRoomyChild();
    }

    void CollectionPage::DrawTrash()
    {
        const std::vector<collection::TrashEntry> trash = m_trash; // a copy: the buttons below reload it
        const std::vector<Figure> figures = m_trashFigures;
        ui::Text(ui::TextStyle::Caption, Tr("Deleted figures are kept 30 days."), ui::color::Dim);
        if (trash.empty())
        {
            ui::EmptyState(ui::Icon::Trash, Tr("The trash is empty."));
            return;
        }
        ui::ButtonOptions forGood;
        forGood.kind = ui::ButtonKind::Danger;
        forGood.hold = true;
        forGood.icon = ui::Icon::Trash;
        forGood.tooltip = Tr(strings::DeleteForGoodHint);
        const float buttons =
            ui::ButtonWidth(Tr("Put back")) + ui::space::XS + ui::ButtonWidth(Tr(strings::DeleteForGood), forGood);
        if (!ui::BeginSettings("##trash", buttons)) // the two buttons on one line, in every language
            return;
        for (size_t i = 0; i < trash.size(); i++)
        {
            const collection::TrashEntry& entry = trash[i];
            ImGui::PushID(entry.id.c_str());
            const Figure& figure = figures[i];
            const std::string name = figure.toy != nullptr ? figure.DisplayName() : entry.file;
            ui::SettingRow(name.c_str(),
                Tf("{} · {}", When(entry.deleted), entry.reason == "tidy" ? Tr("tidied") : Tr("deleted")).c_str(),
                nullptr, [this, &figure](ImDrawList* draw, ImVec2 at) {
                    DrawSeatPicture(draw, figure, at, ui::height::Normal, false);
                });
            ui::AlignRight(buttons);
            if (ui::Button(Tr("Put back")))
            {
                const bool failed = collection::Undelete(entry.id).empty();
                Toast(failed ? Tr("Couldn't put it back") : Tr("Put back: ") + name,
                    failed ? ui::ToastKind::Error : ui::ToastKind::Success);
                Reload();
            }
            ImGui::SameLine(0, ui::space::XS);
            if (ui::Button(Tr(strings::DeleteForGood), forGood))
            {
                collection::DeleteForGood(entry.id);
                Reload();
            }
            ImGui::PopID();
        }
        ui::EndSettings();
    }

    void CollectionPage::DrawBackups()
    {
        ui::Text(ui::TextStyle::Caption, Tr("The latest 10 backups are kept."), ui::color::Dim);
        if (m_backupsOf.empty())
            m_backupsScrolled.clear();
        bool any = false;
        bool reload = false;
        for (const Figure& figure : m_model.figures)
        {
            const std::vector<BackupRow> backups = Backups(figure.path); // a copy: Restore below reloads them
            if (backups.empty())
                continue;
            bool open = m_backupsOf == figure.path;
            const std::string count =
                backups.size() == 1 ? Tf("{} backup", backups.size()) : Tf("{} backups", backups.size());
            ui::DisclosureOptions options;
            options.summary = count.c_str();
            options.divider = any;
            any = true;
            // An opened figure's copies (and their Restore buttons) are under its row: the row goes to the top, so they show.
            if (open && m_backupsScrolled != figure.path)
            {
                m_backupsScrolled = figure.path;
                ImGui::SetScrollHereY(0.0f);
            }
            ImGui::PushID(figure.path.c_str());
            const bool wasOpen = open;
            const bool unfolded = ui::BeginDisclosure("##fold", Name(figure).c_str(), &open, options);
            if (open != wasOpen)
                m_backupsOf = open ? figure.path : std::string();
            if (!unfolded)
            {
                ImGui::PopID();
                continue;
            }
            if (ui::BeginSettings("##backups"))
            {
                for (const BackupRow& backup : backups)
                {
                    ImGui::PushID(backup.path.c_str());
                    ui::SettingRow(backup.label.c_str(), backup.detail.empty() ? nullptr : backup.detail.c_str());
                    ui::ButtonOptions restore;
                    restore.kind = ui::ButtonKind::Danger;
                    restore.hold = true;
                    restore.disabled = !Writable(figure);
                    restore.tooltip = Tr("Hold to put this copy back.");
                    ui::AlignRight(ui::ButtonWidth(Tr("Restore"), restore));
                    if (ui::Button(Tr("Restore"), restore))
                    {
                        std::string error;
                        const bool done = collection::Restore(figure.path, backup.path, &error);
                        Toast(done ? Tr("Backup restored") : Tr("Couldn't restore it: ") + error,
                            !done ? ui::ToastKind::Error : ui::ToastKind::Success);
                        reload = true; // keep the figures and their paths alive until this list has finished drawing
                    }
                    ImGui::PopID();
                }
                ui::EndSettings();
            }
            ui::EndDisclosure();
            ImGui::PopID();
        }
        if (!any)
            ui::EmptyState(ui::Icon::Info, Tr("No backups yet."));
        if (reload)
            Reload();
    }

    void CollectionPage::DrawImportExport()
    {
#if !defined(__ANDROID__)
        ui::Text(ui::TextStyle::Body, Tr("Drop figure files or a folder on the window."), ui::color::InkSoft);
        ImGui::Dummy(ImVec2(0, ui::space::XS));
#endif
        ui::ButtonOptions primary;
        primary.kind = ui::ButtonKind::Primary;
        primary.icon = ui::Icon::Download;
        if (ui::Button(Tr("Import files..."), primary))
            Import(ChooseFigureFiles(m_app.m_window));
        ImGui::SameLine(0, ui::space::S);
        ui::ButtonOptions folder;
        folder.icon = ui::Icon::Folder;
        if (ui::Button(Tr("Import a folder..."), folder))
            if (std::string chosen = ChooseFolder(m_app.m_window, Tr("Import the figures of a folder"));
                !chosen.empty())
                Import({ chosen });
        ImGui::Dummy(ImVec2(0, ui::space::S));
        ui::ButtonOptions exportAll;
        exportAll.icon = ui::Icon::ArrowUp;
        if (ui::Button(Tr("Export everything..."), exportAll))
        {
            std::vector<std::string> paths;
            for (const Figure& figure : m_model.figures)
                paths.push_back(figure.path);
            ExportTo(paths);
        }
        ImGui::SameLine(0, ui::space::S);
        if (ui::Button(Tr("Show in folder"), folder))
        {
            SDL_CreateDirectory(collection::Folder().c_str());
            {
                if (!OpenFolder(datadir::FromText(collection::Folder())))
                    Toast(Tr("Couldn't open the folder"), ui::ToastKind::Error);
            }
        }
    }

    void CollectionPage::DrawUnknown()
    {
        ui::Text(ui::TextStyle::Caption, Tr("Not in the catalog. Name one to show it."), ui::color::Dim);
        bool any = false;
        if (ui::BeginSettings("##unknown"))
        {
            for (const Figure& figure : m_model.figures)
            {
                if (figure.toy != nullptr)
                    continue;
                any = true;
                ImGui::PushID(figure.path.c_str());
                ui::SettingRow(
                    Tf("Unknown toy {} (variant {:04X})", figure.type, figure.variant).c_str(), figure.file.c_str());
                if (m_unknownType == figure.type)
                {
                    ui::TextFieldOptions field;
                    field.hint = Tr("Its name");
                    ui::TextField("##unknownname", m_unknownName, sizeof(m_unknownName), field);
                    ui::SettingRow(Tr("Type"));
                    ui::ButtonOptions save;
                    save.kind = ui::ButtonKind::Primary;
                    ui::SelectOptions type;
                    type.width = ImGui::GetContentRegionAvail().x - ui::ButtonWidth(Tr("Save"), save) - ui::space::XS;
                    if (ui::BeginSelect("##unknowntype",
                            m_unknownCategory < 0 ? Tr("Choose a type")
                                                  : CategoryLabel(collection::Category(m_unknownCategory)).c_str(),
                            type))
                    {
                        for (int i = 0; i < int(collection::Category::Count); i++)
                            if (collection::Category(i) != collection::Category::Villain &&
                                ui::SelectOption(
                                    CategoryLabel(collection::Category(i)).c_str(), m_unknownCategory == i))
                                m_unknownCategory = i;
                        ui::EndSelect();
                    }
                    ImGui::SameLine(0, ui::space::XS);
                    save.disabled = Trimmed(m_unknownName).empty() || m_unknownCategory < 0;
                    if (ui::Button(Tr("Save"), save))
                    {
                        const bool named = NameUnknownToy(
                            figure.type, m_unknownName, collection::Category(m_unknownCategory), m_model.gameId);
                        Toast(named ? Tr("Named: shown at the next start") : Tr("Couldn't save the name"),
                            !named ? ui::ToastKind::Error : ui::ToastKind::Success);
                        m_unknownType = 0xFFFF;
                        m_unknownName[0] = 0;
                    }
                }
                else if (ui::Button(Tr("Name this toy")))
                {
                    m_unknownType = figure.type;
                    m_unknownCategory = -1;
                    m_unknownName[0] = 0;
                }
                ImGui::PopID();
            }
            ui::EndSettings();
        }
        if (!any)
            ui::EmptyState(ui::Icon::Check, Tr("No unknown toys."));
    }

    void CollectionPage::DrawTidy()
    {
        RefreshDisk();
        ui::Text(ui::TextStyle::Body, Tr("Blank figures from old versions. Tidy trashes them."), ui::color::InkSoft);
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        ui::ButtonOptions tidy;
        tidy.kind = ui::ButtonKind::Danger;
        tidy.hold = true;
        tidy.disabled = m_starters == 0;
        tidy.tooltip = Tr("Hold to move them to the trash.");
        if (ui::Button(Tf("Move {} to the trash", m_starters).c_str(), tidy))
        {
            int moved = m_model.Tidy();
            Toast(moved == 1 ? Tf("{} figure moved to the trash", moved) : Tf("{} figures moved to the trash", moved),
                ui::ToastKind::Success);
            Reload();
        }
        // A lock a live process holds, but not the game it names (its number reused after a crash): every seat would stay read-only.
        const std::vector<std::string> leftover = m_model.LeftoverLocks();
        if (!leftover.empty())
        {
            ImGui::Dummy(ImVec2(0, ui::space::M));
            ui::Text(ui::TextStyle::Body, Tr("Some figures are marked as in use, but their game is not running."),
                ui::color::InkSoft);
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            ui::ButtonOptions release;
            release.kind = ui::ButtonKind::Danger;
            release.hold = true;
            release.tooltip = Tr("Hold to mark them as not in use.");
            if (ui::Button(Tf("Mark as not in use · {}", leftover.size()).c_str(), release))
            {
                for (const std::string& path : leftover)
                    collection::BreakLock(path);
                Reload();
            }
        }
    }

    // ---- The screenshot test's scratch collection -----------------------------------------------------------------

    namespace
    {
        // Screens, in order (the step is the index).
        constexpr const char* Shots[] = { "20-collection", "21-choose-player-1", "22-choose-magic-item",
            "23-filter-water", "24-figure-sheet", "25-figure-details", "26-figure-delete", "27-edit", "28-add-a-figure",
            "29-add-later-game", "30-manage-trash", "31-manage-backups", "32-live-portal", "33-after-delete",
            "34-giants-portal", "35-giants-figure", "36-giants-edit", "37-add-lightcore", "38-no-match",
            "39-choose-empty", "40-add-search-version", "41-giants-variant-sheet", "42-swapforce-portal",
            "43-swapper-sheet", "44-swap-halves", "45-swapforce-choose-player-1", "46-add-versions",
            "47-search-element", "48-search-level", "49-search-typo", "50-filters-panel", "51-filters-tags",
            "52-sort-name", "53-all-swappers", "54-mixed-swapper-sheet", "55-add-swapper-versions", "56-add-no-match",
            "57-manage-menu", "58-figure-menu", "59-put-on-menu", "60-focus-card", "61-focus-seat", "62-trap-sheet",
            "63-trap-edit", "collection-bottom", "64-trapteam-greyed", "65-unknown-type", "66-unknown-named",
            "67-missing-figure", "68-seat-restored", "69-picture-menu", "70-add-for-trap-seat", "71-select-mode",
            "72-select-delete", "73-trophy-sheet", "74-trophy-edit", "75-sheet-upgrades", "76-edit-upgrades",
            "77-swapper-edit-bottom", "78-legendary-sheet", "79-item-sheet", "80-kaos-sheet", "81-trap-empty" };
    }

    const char* CollectionPage::TestShotName(int step) { return Shots[std::clamp(step, 0, int(std::size(Shots)) - 1)]; }

    bool CollectionPage::TestPad()
    {
        const char* mode = LauncherEnv("ARKEYAN_LAUNCHER_TEST_COLLECTION");
        return mode != nullptr && std::string_view(mode) == "pad";
    }

    int CollectionPage::TestShotCount() { return int(std::size(Shots)); }

    // Figures in the scratch collection only: ARKEYAN_COLLECTION must name it (and ARKEYAN_SAVE_DIR the seats' folder).
    void CollectionPage::Seed()
    {
        if (!m_opened)
            Open();
        if (arkeyanenv::Get("ARKEYAN_COLLECTION") == nullptr || !collection::List().empty())
            return;
        auto make = [](uint16_t type, uint16_t variant, uint32_t experience, uint16_t gold, const char* nickname) {
            std::string path = collection::Create(type, variant);
            if (path.empty() || experience == 0)
                return path;
            Figure figure;
            collection::Read(path, figure);
            figure.stats.experience = experience;
            figure.stats.gold = gold;
            figure.stats.playSeconds = experience / 4;
            figures::SetNicknameUtf8(figure.stats, nickname);
            collection::WriteStats(path, figure.stats);
            return path;
        };
        std::string gill = make(14, 0, 9000, 2400, "Splash");
        std::string spyro = make(16, 0, 31000, 18500, "");
        std::string legendary = make(416, 0, 3000, 600, "");
        std::string trigger = make(19, 0, 1200, 300, "");
        std::string bash = make(4, 0, 150, 40, "");
        std::string chop = make(21, 0, 0, 0, "");
        std::string item = make(200, 0, 0, 0, "");
        std::string pack = make(300, 0, 0, 0, "");
        std::string sidekick = make(505, 0, 0, 0, "");
        std::string dark = make(28, 0, 0, 0, "");
        make(14, 0, 700, 90, ""); // a second Gill Grunt: "owned x2"
        std::string doomed = make(12, 0, 0, 0, ""),
                    doomed2 = make(10, 0, 0, 0, ""); // two in the trash: one hold button each
        collection::SetLabel(gill, "Splash's");
        {
            Figure bought; // Gill Grunt: the first path chosen, two of its upgrades and two basic ones bought
            collection::Read(gill, bought);
            bought.stats.upgrades = 0x0075;
            collection::WriteStats(gill, bought.stats);
        }
        collection::SetFavourite(gill, true);
        collection::SetFavourite(spyro, true);
        collection::SetFavourite(legendary, true);
        for (const std::string& path : { gill, spyro, trigger, bash, legendary })
            collection::Touch(path, "ssa");
        collection::Backup(gill);
        // A toy of a later game, greyed on an earlier game's shelf.
        for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
            if (toy.game == "giants" && toy.category == collection::Category::Giant)
            {
                collection::Create(toy.type);
                break;
            }
        // Swap Force: two swappers (one played to level 7) and a bottom on its own, shown as cards of their own game.
        {
            collection::SwapperPaths doom = collection::CreateSwapper(2003, 1003),
                                     night = collection::CreateSwapper(2012, 1004);
            Figure played;
            if (!doom.top.empty() && collection::Read(doom.top, played))
            {
                played.stats.experience = 12500;
                played.stats.gold = 3100;
                collection::WriteStats(doom.top, played.stats);
            }
            collection::Create(1007);
            (void)night;
            // ARKEYAN_LAUNCHER_TEST_SWAPPERS: all 16 swappers matched and a few mixed (a top with another swapper's bottom), to look at
            // their pictures (shots 53 to 55).
            if (LauncherEnv("ARKEYAN_LAUNCHER_TEST_SWAPPERS") != nullptr)
            {
                for (uint16_t i = 0; i < 16; i++)
                    collection::CreateSwapper(2000 + i, 1000 + i);
                for (auto [top, bottom] :
                    { std::pair<uint16_t, uint16_t>{ 2010, 1000 }, { 2000, 1015 }, { 2007, 1002 }, { 2004, 1001 } })
                    collection::CreateSwapper(top, bottom);
            }
        }
        // A Water Trap holding an evolved villain and, not shown, another one (shots 62, 63 and 81).
        if (std::string trap = collection::Create(211, 0x3002); !trap.empty())
        {
            collection::SetTrapVillain(trap, 19, false);
            collection::SetTrapVillain(trap, 9, true);
        }
        // A Sky Trophy that captured Chef Pepper Jack and Cap'n Cluck (shots 73 and 74).
        if (std::string trophy = collection::Create(3500); !trophy.empty())
            collection::SetTrophyVillains(trophy, 0x05);
        // Level 15 and a hat (Giants' part of the figure): Giants shows 15, Spyro's Adventure 10.
        std::string eruptor = collection::Create(9);
        Figure high;
        if (!eruptor.empty() && collection::Read(eruptor, high))
        {
            figures::SetTotalExperience(high.stats, figures::LevelExperience[figures::MaxLevelGiants - 1]);
            high.stats.gold = 40000;
            high.stats.giantsHat = 6;
            high.stats.upgrades = 0x0645;
            collection::WriteStats(eruptor, high.stats);
            collection::Touch(eruptor, "giants");
        }
        // A Series 2 Eruptor: a variant with its own artwork in Giants.
        if (const collection::Toy* toy = collection::Catalogue::Get().Find(9))
            for (const collection::Variant& variant : toy->variants)
                if (variant.kind == collection::VariantKind::Series && !variant.sameTag)
                {
                    std::string series =
                        make(9, variant.id, 12000, 3100, ""); // played: its level and "last played" agree
                    if (!series.empty())
                        collection::Touch(series, "giants");
                    break;
                }
        collection::Delete(doomed);
        collection::Delete(doomed2);
        (void)chop;
        (void)item;
        (void)pack;
        (void)sidekick;
        (void)dark;
        if (arkeyanenv::Get("ARKEYAN_SAVE_DIR") != nullptr)
            if (const collection::Game* game = m_model.Game())
                WriteSeats(*game, SessionFile(*game), { gill, spyro, item, pack });
        Reload();
    }

    void CollectionPage::TestScreen(int step)
    {
        m_overlay = Overlay::None;
        m_editing = false;
        m_swap.open = false;
        m_details = false;
        m_confirm.clear();
        m_choosing = -1;
        StopSelecting();
        m_searchChoosing = m_allGames = false;
        m_filter = ShelfFilter{};
        m_search[0] = 0;
        m_addSearch[0] = 0;
        m_closeFilters = true;
        m_testMenu = 0;
        m_testScrollBottom = false;
        m_testScrollSheet = false;
        auto figureOf = [&](uint16_t type) -> std::string {
            for (const Figure& figure : m_model.figures)
                if (figure.type == type && !collection::UntouchedStarter(figure) && figure.level > 1)
                    return figure.path;
            return {};
        };
        switch (step)
        {
        case 1: Choose(0); break;
        case 2: Choose(2); break;
        case 3: m_filter.element = int(collection::Element::Water); break;
        case 4: OpenFigure(figureOf(14)); break;
        case 5:
            OpenFigure(figureOf(14));
            m_details = true;
            break;
        case 6:
            OpenFigure(figureOf(14));
            m_confirm = "delete";
            break;
        case 7:
            OpenFigure(figureOf(14));
            if (const Figure* figure = m_model.Find(m_figure))
                OpenEdit(*figure);
            break;
        case 8:
            m_overlay = Overlay::Add;
            m_addGame = "ssa";
            m_addToy = 14;
            m_addVersion = 0;
            m_addCategory = -1;
            break;
        case 9:
            m_overlay = Overlay::Add;
            m_addGame = "swapforce";
            m_addToy = 0xFFFF;
            for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
                if (toy.game == "swapforce" && toy.category == collection::Category::SwapTop)
                {
                    m_addToy = toy.type;
                    break;
                }
            m_addCategory = int(collection::Category::SwapTop);
            break;
        case 10:
            m_overlay = Overlay::Manage;
            m_manageTab = 0;
            break;
        case 11:
            m_overlay = Overlay::Manage;
            m_manageTab = 1;
            for (const Figure& figure :
                m_model.figures) // the first one with copies: its Restore buttons show with no scrolling
                if (!Backups(figure.path).empty())
                {
                    m_backupsOf = figure.path;
                    break;
                }
            break;
        case 12:
        {
#ifndef _WIN32
            // A game holds the figures of the seats: a lock of a live process other than this one.
            for (const std::string& seat : m_model.seats)
                if (!seat.empty() && arkeyanenv::Get("ARKEYAN_COLLECTION") != nullptr &&
                    LauncherEnv("ARKEYAN_LAUNCHER_TEST_FAKE_LOCKS") != nullptr)
                {
                    std::ofstream lock(seat + ".lock");
                    lock << fmt::format("{{ \"game\": \"ssa\", \"pid\": {}, \"since\": \"2026-10-24T10:15:00Z\" }}\n",
                        (long long)getppid());
                }
            Reload();
#endif
            break;
        }
        case 13: // the game quit; deleting a figure from its sheet: back to the shelf, on the next figure
            for (const std::string& seat : m_model.seats)
                if (!seat.empty() && arkeyanenv::Get("ARKEYAN_COLLECTION") != nullptr)
                    collection::BreakLock(seat);
            Reload();
            OpenFigure(figureOf(19));
            DeleteFigure(m_figure);
            break;
        case 14: // Giants: its own seats (a runtime now), the same shelf with Giants' levels
        {
            SelectPortalGame("giants");
            std::string eruptor;
            for (const Figure& figure : m_model.figures)
                if (figure.type == 9 && figure.level == figures::MaxLevelGiants)
                    eruptor = figure.path;
            TestSetSeats(
                { eruptor, figureOf(14), "" }); // the test's two games share ARKEYAN_SAVE_DIR, so one session file
            break;
        }
        case 15: // Giants: a figure at level 15 with a hat, its sheet (Details open: the Hats row) and its Edit (the hat picker)
        case 16:
        {
            SelectPortalGame("giants");
            std::string eruptor;
            for (const Figure& figure : m_model.figures)
                if (figure.type == 9 && figure.level == figures::MaxLevelGiants)
                    eruptor = figure.path;
            OpenFigure(eruptor);
            m_details = step == 15;
            if (const Figure* figure = step == 16 ? m_model.Find(m_figure) : nullptr)
                OpenEdit(*figure);
            break;
        }
        case 17: // Add a figure, Giants: Eruptor's versions, the LightCore chosen
        {
            m_overlay = Overlay::Add;
            m_addGame = "giants";
            m_addToy = 9;
            m_addCategory = -1;
            m_addVersion = 0;
            if (const collection::Toy* toy = collection::Catalogue::Get().Find(9))
                for (size_t i = 0; i < toy->variants.size(); i++)
                    if (toy->variants[i].kind == collection::VariantKind::LightCore)
                        m_addVersion = int(i) + 1;
            break;
        }
        case 18: // back to Spyro's Adventure (its seats as seeded): a search that finds nothing
        {
            SelectPortalGame("ssa");
            std::vector<std::string> seats(4);
            for (const Figure& figure : m_model.figures)
            {
                if (figure.type == 14 && figure.favourite)
                    seats[0] = figure.path;
                else if (figure.type == 16)
                    seats[1] = figure.path;
                else if (figure.type == 200)
                    seats[2] = figure.path;
                else if (figure.type == 300)
                    seats[3] = figure.path;
            }
            TestSetSeats(seats);
            snprintf(m_search, sizeof(m_search), "%s", "zzz");
            break;
        }
        case 19: // choosing for a seat nothing goes on: no trap seat in SSA, so the adventure seat with the pack taken off
            SelectPortalGame("ssa");
            TakeOff(3);
            for (const Figure& figure : m_model.figures)
                if (figure.toy != nullptr && figure.toy->category == collection::Category::Adventure)
                    collection::Delete(figure.path);
            Reload();
            Choose(3);
            break;
        case 20: // Add a figure for Giants: "polar" finds Polar Whirlwind (a version of Whirlwind), already chosen
        {
            m_overlay = Overlay::Add;
            m_addGame = "giants";
            m_addCategory = -1;
            m_addToy = 0xFFFF;
            m_addVersion = 0;
            snprintf(m_addSearch, sizeof(m_addSearch), "%s", "polar");
            for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
                for (size_t i = 0; i < toy.variants.size(); i++)
                    if (toy.variants[i].name.find("Polar") != std::string::npos && m_addToy == 0xFFFF)
                    {
                        m_addToy = toy.type;
                        m_addVersion = int(i) + 1;
                    }
            break;
        }
        case 21: // Giants: a Series 2 Eruptor's sheet, with its own artwork
        {
            SelectPortalGame("giants");
            for (const Figure& figure : m_model.figures)
                if (figure.type == 9 && figure.variant != 0)
                {
                    OpenFigure(figure.path);
                    break;
                }
            break;
        }
        case 22: // Swap Force: a swapper on player 1 (its two halves, one seat) and the shelf's swapper cards
        case 23: // its sheet
        case 24: // Swap halves: its bottom spun to Blast Zone's
        case 25: // choosing for player 1: the swapper cards among the figures
        {
            SelectPortalGame("swapforce");
            std::string doom;
            for (const Figure& figure : m_model.figures)
                if (figure.type == 2003)
                    doom = figure.path;
            if (step == 22)
                TestSetSeats({ doom, "", "", "" });
            else if (step == 25)
                Choose(0);
            else
            {
                if (step == 24)
                    TestSetSeats({ "", "", "", "" }); // a swapper on a seat can't be swapped
                OpenFigure(doom);
                if (const Figure* top = m_model.Find(doom); step == 24 && top != nullptr)
                {
                    const collection::Card card = CardOf(*top);
                    OpenSwap(doom, card.Swapper() ? card.second->path : std::string(), { doom },
                        { card.Swapper() ? card.second->path : std::string() }, false);
                    m_swap.pick[1] = SwapDefault(1, 1004);
                }
            }
            break;
        }
        case 26: // Add a figure, Giants: Flashwing's versions (the plain toy under its own name, then the versions Giants tells apart)
            m_overlay = Overlay::Add;
            m_addGame = "giants";
            m_addToy = 103;
            m_addCategory = -1;
            m_addVersion = 0;
            break;
        case 27: // the smart search: an element, a level, a typo (both languages), then the Filters panel, its tags and a sort
        case 28:
        case 29:
        case 30:
        case 31:
        case 32:
            SelectPortalGame("ssa");
            if (step == 27)
                std::snprintf(m_search, sizeof(m_search), "%s", French() ? "feu" : "fire");
            else if (step == 28)
                std::snprintf(m_search, sizeof(m_search), "%s", French() ? "niveau 10" : "level 10");
            else if (step == 29)
                std::snprintf(m_search, sizeof(m_search), "%s", French() ? "legendiare" : "legendray");
            else if (step == 30)
            {
                m_openFilters = true;
                m_closeFilters = false;
            }
            else if (step == 31)
            {
                m_filter.element = int(collection::Element::Water);
                m_filter.game = "ssa";
                m_filter.sort = collection::Sort::Level;
            }
            else
                m_filter.sort = collection::Sort::Name;
            break;
        case 33: // Swap Force: every swapper's picture (ARKEYAN_LAUNCHER_TEST_SWAPPERS seeds them all)
            SelectPortalGame("swapforce");
            m_filter.category = int(collection::Category::SwapTop);
            break;
        case 34: // a mixed swapper's sheet: Magna's top on Boom Jet's bottom
        {
            SelectPortalGame("swapforce");
            for (const Figure& figure : m_model.figures)
                if (figure.type == 2010 && !figure.partner.empty())
                    for (const Figure& other : m_model.figures)
                        if (other.file == figure.partner && other.type == 1000)
                            OpenFigure(figure.path);
            break;
        }
        case 35: // Add a figure, Swap Force: Free Ranger's versions with their pictures
            m_overlay = Overlay::Add;
            m_addGame = "swapforce";
            m_addToy = 2001;
            m_addCategory = int(collection::Category::SwapTop);
            m_addVersion = 0;
            break;
        case 36: // Add a figure: a search that finds nothing
            m_overlay = Overlay::Add;
            m_addGame = "ssa";
            m_addToy = 0xFFFF;
            m_addCategory = -1;
            m_addVersion = 0;
            snprintf(m_addSearch, sizeof(m_addSearch), "%s", "zzz");
            break;
        case 37: // Manage's menu, open
            m_testMenu = 1;
            break;
        case 38: // the sheet's menu, open
            OpenFigure(figureOf(14));
            m_testMenu = 2;
            break;
        case 39: // the sheet's "Put on the portal" menu, open
            OpenFigure(figureOf(14));
            m_testMenu = 3;
            break;
        case 40: // the keyboard or pad focus on the shelf's first card
            m_focusCard = true;
            break;
        case 41: // and on the first seat
            m_focusSeat = 0;
            break;
        case 42: // a trap's sheet with its villain, then its Edit (the villain list and the Evolved switch)
        case 43:
        {
            SelectPortalGame("ssa");
            for (const Figure& figure : m_model.figures)
                if (figure.type == 211 && figure.stats.villain != 0)
                    OpenFigure(figure.path);
            if (const Figure* figure = step == 43 ? m_model.Find(m_figure) : nullptr)
                OpenEdit(*figure);
            break;
        }
        case 62: // the same trap's Edit, None chosen: the question asked before Save empties it
        {
            SelectPortalGame("trapteam");
            for (const Figure& figure : m_model.figures)
                if (figure.type == 211 && figure.stats.villain != 0)
                    OpenFigure(figure.path);
            if (const Figure* figure = m_model.Find(m_figure))
            {
                OpenEdit(*figure);
                m_edit.villain = 0;
                m_edit.villainEvolved = false;
                m_askEmptyTrap = true;
            }
            break;
        }
        case 54: // SuperChargers: a Sky Trophy's sheet with the villains it captured, then its Edit (one switch each)
        case 55:
            SelectPortalGame("superchargers");
            for (const Figure& figure : m_model.figures)
                if (figure.type == 3500)
                    OpenFigure(figure.path);
            if (const Figure* figure = step == 55 ? m_model.Find(m_figure) : nullptr)
                OpenEdit(*figure);
            break;
        case 56: // Giants: Gill Grunt's sheet at the end of its Details (the upgrades by group), then Edit's upgrades
        case 57:
            SelectPortalGame("giants");
            OpenFigure(figureOf(14));
            m_details = true;
            m_testScrollSheet = true;
            if (const Figure* figure = step == 57 ? m_model.Find(m_figure) : nullptr)
                OpenEdit(*figure);
            break;
        case 58: // Swap Force: a swapper's Edit on Bottom (only the bottom's upgrades)
        {
            SelectPortalGame("swapforce");
            for (const Figure& figure : m_model.figures)
                if (figure.type == 2003)
                    OpenFigure(figure.path);
            if (const Figure* figure = m_model.Find(m_figure))
            {
                OpenEdit(*figure);
                EditBottom(true);
            }
            break;
        }
        case 59: // the sheet's badges: a version's mark (Legendary Spyro), an item family's mark (Anvil Rain), Kaos'
        case 60:
        case 61:
        {
            const uint16_t type = step == 59 ? 416 : step == 60 ? 200 : 627;
            SelectPortalGame(step == 61 ? "imaginators" : "ssa");
            if (step == 61 && std::none_of(m_model.figures.begin(), m_model.figures.end(),
                                  [](const Figure& f) { return f.type == 627; }))
            {
                collection::Create(627);
                Reload();
            }
            for (const Figure& figure : m_model.figures)
                if (figure.type == type)
                    OpenFigure(figure.path);
            break;
        }
        case 44: // the shelf scrolled to its very end
            m_testScrollBottom = true;
            break;
        case 45: // Trap Team: figures from each game share the shelf, later figures greyed in their usual places.
            SelectPortalGame("trapteam");
            for (const collection::Game& game : collection::Catalogue::Get().Games())
                for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
                    if (toy.game == game.id && (toy.category == collection::Category::Core ||
                                                   toy.category == collection::Category::SuperCharger ||
                                                   toy.category == collection::Category::Sensei))
                    {
                        collection::Create(toy.type);
                        break;
                    }
            Reload();
            m_filter.sort = collection::Sort::Name;
            m_allGames = m_shelfTop = true; // Works in > All games: the ones Trap Team can't read show too
            break;
        case 48:
            m_model.seats[1] = collection::PathOf("missing.sky");
            WriteSeats(*m_model.Game(), SessionFile(*m_model.Game()), m_model.seats);
            Reload();
            break;
        case 49: m_model.SetSeat(1, figureOf(16)); break;
        case 50: // the sheet's "Figure picture" menu, open
            OpenFigure(figureOf(14));
            m_testMenu = 4;
            break;
        case 51: // Trap Team: the Trap seat's + opens Add a figure on traps only, "Fits Trap"
            for (size_t i = 0; m_model.Game() != nullptr && i < m_model.Game()->seats.size(); i++)
                if (m_model.Game()->seats[i].id == "trap")
                    OpenAdd(int(i));
            break;
        case 52: // select mode: every card picked, then a filter hides some of them ("Picked: 9 (6 hidden)")
        case 53: // and the one question for the whole batch
            Rebuild(); // the shelf of this step's filters
            StartSelecting("");
            PickAll();
            if (step == 52)
                m_filter.element = int(collection::Element::Water);
            else
                m_batchConfirm = "delete";
            break;
        case 46:
        case 47:
            if (std::none_of(
                    m_model.figures.begin(), m_model.figures.end(), [](const Figure& f) { return f.type == 65500; }))
                collection::Create(65500);
            Reload();
            m_overlay = Overlay::Manage;
            m_manageTab = 3;
            m_unknownType = 65500;
            m_unknownCategory = step == 46 ? -1 : int(collection::Category::MagicItem);
            snprintf(m_unknownName, sizeof m_unknownName, "%s", step == 46 ? "" : "Mystery");
            break;
        default: break;
        }
        m_generation++;
    }
}
