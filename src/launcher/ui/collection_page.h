#pragma once

// The Collection page: the portal at the next start (the seats of the chosen game), the bar (search, Sort and filter), the shelf (every figure once, in the sort's sections), the figure sheet, Add a figure and Manage
// (docs/collection_ui.md). The figures are the shared collection's (ArkeyanRuntime's library); the
// look is the launcher's. Drawn by App's widgets (a friend), in collection_page.cpp, collection_figure.cpp,
// collection_add.cpp and collection_manage.cpp.
#include "launcher/toybox_link_client.h"
#include "launcher/ui/collection_model.h"
#include "launcher/ui/components/components.h"
#include "shared/figures/figure_icons.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace launcher_ui
{
    class App;

    // Small helpers the collection's files share.
    std::string PlayTime(uint32_t seconds);
    // When something happened, from an ISO 8601 UTC time ("Today 15:05", "28 Oct 2026"): the launcher's format helpers.
    std::string When(const std::string& iso);
    std::string ElementName(collection::Element element);
    // A card's elements: "Fire / Water" for a swapper whose halves differ, else the one element; empty for none.
    std::string CardElementName(const collection::Card& card);
    std::string CategoryLabel(collection::Category category);   // the type's name in the launcher's language
    // A badge under the picture on a figure's sheet: its word, the mark before it and its colour (docs/collection_ui.md).
    struct SheetBadge
    {
        enum class Mark
        {
            Version, // the version's drawn mark (collection::VariantKindMark)
            Element, // `toy`'s element icon (Kaos' own, an item family's mark), split with `lower`'s
            Type // `toy`'s type icon or the class `battleClass`, when a disc has one
        };
        std::string text;
        Mark mark = Mark::Version;
        const collection::Toy* toy = nullptr;
        const collection::Toy* lower = nullptr; // a swapper's bottom of another element: below the cut
        int battleClass = 0; // a made creation crystal's
        std::optional<unsigned> color, lowerColor; // the fill's tint (none: grey); `lower`'s below the cut
    };
    // The card's badges, in order: its version (not for Base), its element(s), its type.
    std::vector<SheetBadge> SheetBadges(const collection::Card& card);
    std::string KindLabel(collection::VariantKind kind); // the version's name in the launcher's language
    bool French(); // the launcher shows French
    // An Add a figure version row's second line, "Series · Giants": its kind and the game it came with. Version 0 is the
    // toy itself, version i its variants[i - 1].
    std::string VersionSubtitle(const collection::Toy& toy, size_t version);
    // The library's level, seat, sort and count texts in the launcher's language (the library words them in English and French).
    std::string LevelLabel(const collection::Figure& figure, const std::string& game);
    std::string CardLevelLabel(const collection::Card& card, const std::string& game);
    // A card's gold line, "1,200 gold": a readable Skylander's, mini's or made crystal's; empty for other toys.
    std::string GoldLabel(const collection::Figure& figure);
    // An Imaginators toy's signature for its Details: "factory", or "none (...)" for one made here; empty for other toys.
    std::string SignatureLabel(const collection::Figure& figure);
    std::string SeatTagText(const collection::Seat& seat);
    ui::Icon SeatIcon(const collection::Seat& seat); // what an empty seat takes
    // Where the pointer pressed a `size` square picture at `picture`, kept inside it: the dragged picture stays that far
    // from the pointer.
    ImVec2 GrabOffset(ImVec2 pointer, ImVec2 picture, float size);
    std::string SortText(collection::Sort sort);
    std::string FigureCountText(int count);
    unsigned ElementInk(collection::Element element); // 0xRRGGBB
    std::string Lower(std::string text);
    // A line of text at `at`, drawn without an item, cut to `room` with "..."; true when it was cut.
    bool PutText(ImDrawList* draw, ImVec2 at, ui::TextStyle style, bool bold, unsigned color, const std::string& text,
        float room);
    // What scrolls inside an overlay is this tall: the window less the dialog's margins and `chrome` (its title, footer...),
    // between `least` and `most`.
    float OverlayBody(float chrome, float least, float most);
    // The footer of a view inside the overlay: Cancel, then the confirm button (primary), bottom right on the current line
    // (ui::ModalActions' layout; it closes the dialog, this does not). `confirm` null: Cancel alone.
    ui::ModalResult OverlayActions(const char* cancel, const char* confirm = nullptr, bool confirmDisabled = false,
        ui::Icon confirmIcon = ui::Icon::None);
    // "Doom Stone" for "Doom Stone (top)" or "(bottom)": a swapper's halves are named after it.
    std::string WithoutHalf(std::string name);
    // A swapper half's own name, as the game splits it: "Blast" for Blast Zone's top, "Zone" for its bottom, "Nitro Magna"
    // for Nitro Magna Charge's top. The player's label is not used.
    std::string HalfName(const collection::Figure& half);
    // The line under a half offered in Swap halves: the swapper it is part of now, named as its card is ("Now with
    // Blast Jet", the top's label if it has one), or "On its own".
    std::string ChangeHalfNote(const collection::Card& card);
    // A half the swap carousel picked: one of the player's dumps (`path`), else a new one of toy `type` in `variant`
    // (0: the standard one).
    struct SwapHalf
    {
        std::string path;
        uint16_t type = 0, variant = 0;
    };
    // The swap carousel's Confirm, on the pair it opened on (`top`, `bottom`; empty: none). One half changed: the card keeps
    // the other and takes it (collection::ChangeHalf). Both changed: a new swapper, the old one stays whole. A new half is
    // made first, and goes to the trash if the link is refused. Returns the swapper's top; empty, with `error`, on failure.
    std::string ApplySwap(const std::string& top, const std::string& bottom, const SwapHalf& newTop,
        const SwapHalf& newBottom, std::string* error);
    // Add a figure keeps the full requirement on every card, including the longest translated game name.
    std::string AddToyRequirement(const collection::Toy& toy);
    float AddToyMinCell();
    // False when `game` refuses the toy outright (its "rejects"): such a figure would never show in its collection.
    bool CanCreateFor(const std::string& game, uint16_t type);

    // A figure's picture: the disc's portrait, or a generated icon (the page writes the initials over those).
    struct FigureIconTexture
    {
        SDL_Texture* texture = nullptr;
        bool generated = false;
        float width = 0, height = 0; // the picture's own size (an artwork is not square)
        bool fillsEdge = false; // DecodedPicture::fillsEdge
        bool pending = true; // still being read (App::m_pictures): nothing is drawn in its place
        uint64_t readyAt = 0; // when it arrived, for its fade (FadeIn)
    };

    // One cache per renderer, shared by the game slots; by toy, variant and use (icon, picture, swapper), so that the
    // pictures' files are looked up once, on the loader's thread.
    struct FigureIconCache
    {
        std::map<std::string, FigureIconTexture> textures;
        FigureIconCache() = default;
        FigureIconCache(const FigureIconCache&) = delete;
        FigureIconCache& operator=(const FigureIconCache&) = delete;
        ~FigureIconCache();
        void Clear();
    };

    class CollectionPage
    {
    public:
        explicit CollectionPage(App& app);
        void SelectGame(const std::string& id) { m_model.gameId = id; } // before the page is first opened
        const std::string& GameId() const { return m_model.gameId; }
        // A real toy waits for the player in Collection (which progress to keep, or not read): the sidebar's red badge.
        bool PortalNeedsYou();
        // A save sent to a real toy has not ended yet.
        bool WritingToys() const { return !m_toyWrites.empty(); }
        // The Toy Box window (docs/toybox_window.md): this page shows `game`'s portal live, over the link to it.
        void SetLive(const std::string& game, toyboxlinkclient::Client* link)
        {
            m_model.gameId = game;
            m_model.live = link;
        }
        void LinkChanged()
        {
            m_model.Load();
            m_generation++;
        } // connected, waiting, ended: the seats read again
        // ARKEYAN_LAUNCHER_TEST_TOYBOX (toybox_window.cpp): what a drop on a seat, the seat's X and a click on a seat do.
        void TestPutOn(size_t seat, const std::string& path) { PutOn(seat, path); }
        void TestTakeOff(size_t seat) { TakeOff(seat); }
        void TestChoose(int seat) { Choose(seat); }

        void Draw();
        void OpenAdd(int seat = -1); // Add a figure; from an empty seat's +: what it makes goes on that seat
        void DrawHeroPortal(ImVec2 at, ImVec2 size, bool live);
        // A figure in its medallion on the ink line, `side` across at `at`, as the portal card's seats show it; an empty
        // seat's + when `figure` is null. `swapper`: a swapper's two halves joined, when this page's collection has both.
        void DrawMedallion(ImDrawList* draw, const collection::Figure* figure, ImVec2 at, float side, bool swapper);
        // The same for a card from another list (the online room's): a swapper's two halves joined.
        void DrawMedallion(ImDrawList* draw, const collection::Card& card, ImVec2 at, float side);
        static uint32_t BaseRing(const collection::Figure& figure);
        // Home's figure button: `game`'s first seat (player 1) in its medallion, `side` across, read as the portal card
        // reads it, `tooltip` under the pointer. True when pressed: the caller selects the game, then ChooseSeat.
        bool PlayerOneButton(const std::string& game, ImVec2 at, float side, const char* tooltip);
        // Collection, choosing a figure for `seat` (as a click on the portal card's seat).
        void ChooseSeat(int seat)
        {
            if (!m_opened)
                Open();
            Choose(seat);
        }
        // The least height of DrawHeroPortal's card for `seats` rows of two lines (Imaginators' seven need more).
        static float HeroPortalHeight(size_t seats);
        void TestHeroPortal(bool installing, bool running);
        // The pictures come from the disc once it is verified: drop the cached textures.
        void ClearIcons();
        // Another player profile became active: its Toy Box and its seats are read again.
        void ProfileChanged()
        {
            LoadSort();
            Reload();
        }
        // A dropped file or folder: figure dumps join the collection. False if it holds none (a disc image).
        bool Drop(const std::string& path);
        std::string Folder() const;
        // B / Escape belongs to the page: an overlay is open, a seat is being chosen for, or a search is typed.
        bool TakesBack() const
        {
            return m_overlay != Overlay::None || m_choosing >= 0 || m_search[0] != 0 || m_swapFrom >= 0 || m_selecting;
        }

        // ARKEYAN_LAUNCHER_TEST_SEATX: the X of every seat, pressed by mouse, keyboard and pad (App::TestSeatXScript).
        std::vector<std::string> TestSeats() const { return m_model.seats; }
        void TestSetSeats(const std::vector<std::string>& seats); // the seats as given, written to the session file
        void TestFocusSeat(size_t seat) { m_focusSeat = int(seat); }
        ImVec2 TestCrossAt(size_t seat) const { return seat < m_crossAt.size() ? m_crossAt[seat] : ImVec2(-1, -1); }

        // Screenshot test (ARKEYAN_LAUNCHER_TEST_COLLECTION): every screen, in a scratch collection.
        void Seed();
        void TestScreen(int step);
        void TestManageTab(int tab) { m_manageTab = tab; }
        static const char* TestShotName(int step);
        static bool
        TestPad(); // ARKEYAN_LAUNCHER_TEST_COLLECTION=pad: the shots show the page as a pad player sees it (the legend)
        static int TestShotCount();

    private:
        friend struct ReviewChecks;
        bool m_heroLoaded = false;
        bool m_heroFixture = false;
        bool m_heroRealPortal = false; // ARKEYAN_LAUNCHER_TEST_HERO_REAL_PORTAL: the running fixture with a real portal
        enum class Overlay
        {
            None,
            Figure,
            Add,
            Manage
        };

        friend struct PerformanceProbe;
        void Open();
        void Reload();
        void Rebuild();
        void SelectPortalGame(const std::string& id);
        bool Listed(const collection::Game& game) const; // in a list of games: of a game's editions, only the shown one
        void DrawHeader(float width);
        void DrawSeats(float width);
        void DrawSeatMenu();
        void TakeOff(size_t seat);
        void Choose(int seat); // the next card picked goes on this seat; -1: stop choosing
        void DrawBar();
        // The starter pack of the game chosen: the banner above the shelf, and its creation (the empty state's too).
        void DrawStarterBanner();
        bool RealPortalInUse() const;
        void CreateStarterPack();
        void DrawFilters(int active);
        void LoadSort();
        void ChangeSort(collection::Sort sort); // the player's choice: saved, the shelf back to its top
        // Custom sort: puts the card of `path` just before the card of `before` (empty: last), once the shelf is drawn.
        void MoveCard(const std::string& path, const std::string& before);
        void DrawTags();
        void ClearFilters();
        int FoundCount() const;
        void DrawList();
        bool DrawCard(const collection::Figure& figure, float width, bool dim);
        void DrawOverlay();
        void DrawFigurePage();
        void DrawFigureMenu(const collection::Figure& figure, bool writable);
        // The sheet's "Figure picture" menu: the default, a game, or the player's own picture, for each half of a swapper.
        void DrawPictureMenu(const collection::Card& card);
        void ChooseOwnPicture(uint16_t type, uint16_t variant);
        void DrawConfirm(const collection::Figure& figure);
        void DrawFigureFacts(const collection::Figure& figure);
        void DrawDetails(const collection::Figure& figure);
        // `bottom`: a paired swapper's bottom, `figure` its top.
        void DrawEditStats(const collection::Figure& figure, const collection::Figure* bottom);
        // The swap carousel (collection_swap.cpp), over the sheet or Add a figure: on the pair `top` and `bottom` (empty:
        // none), with these halves picked.
        void OpenSwap(
            const std::string& top, const std::string& bottom, SwapHalf topPick, SwapHalf bottomPick, bool fromAdd);
        void DrawSwap();
        void DrawSwapRow(int side, float width);
        void DrawSwapChoices(int side);
        SwapHalf SwapDefault(int side, uint16_t type) const; // what a spin to `type` picks
        std::string SwapRefusal(const collection::Figure& half) const; // why the carousel can't take it; empty: it can
        void ConfirmSwap();
        void DrawUpgradeEditor(const collection::Figure& figure);
        void DrawVehicleMods(const collection::Figure& f, const collection::UpgradeTable& table);
        void DrawUpgradeList(const collection::Figure& figure);
        std::string UpgradeGame(const collection::Figure& figure) const; // UpgradeTextGame for this figure
        void OpenEdit(const collection::Figure& figure);
        // Edit's gold bank row: the balance, an amount, Deposit and Withdraw (written at once, not on Save).
        void DrawGoldBank(const collection::Figure& figure);
        void EditBottom(bool bottom); // a swapper's Edit: show the bottom's pending edit, or the top's
        static bool IsCrystal(const collection::Figure& f);
        void DrawCrystalStats();
        void DrawCrystalAdvanced(const collection::Figure& f);
        void DrawCrystalUpgrades();
        bool UpgradeTile(const std::string& title, const std::string& description, int gold, bool bought, bool greyed,
            const std::string& id, const std::string& picture, float width, std::optional<bool> chosen = {});
        // An upgrade's picture (collection::UpgradeIconPath, `path`) fitted in `box` at `at`; the width the row gives
        // it, 0 for no picture. The default box: a list row's image height (as an achievement's), as wide as the
        // games' previews.
        float DrawUpgradePicture(ImDrawList* draw, const std::string& path, ImVec2 at, ImVec2 box = UpgradePicture);
        // The pictures of `table`'s upgrades by the picture rule (collection::UpgradePicturePaths), or of a creation
        // crystal's 12 being edited (no figure or table: collection::CrystalUpgradeIcon); looked up again every 2 s and
        // when a picture choice changes.
        const std::vector<std::string>& UpgradePictures(
            const collection::Figure* f = nullptr, const collection::UpgradeTable* table = nullptr);
        std::map<std::string, std::vector<std::string>> m_upgradePictures;
        static constexpr ImVec2 UpgradePicture{ 1.5f * (ui::height::Large - 2 * ui::space::XXS),
            ui::height::Large - 2 * ui::space::XXS };
        bool SaveCrystal(const collection::Figure& f, std::string* error);
        void DeleteFigure(const std::string& path);
        void DrawAdd();
        void DrawAddFilters();
        int FirstAddMatchingVersion(const collection::Toy& toy, const std::string& search) const; // AddSearchHit
        bool MatchesAddToy(const collection::Toy& toy, const std::string& search) const;
        const collection::Seat* AddSeat() const; // the seat of the + Add a figure opened from, else null
        int CountAddOwned(uint16_t type, int variant, const std::string& edition) const;
        // The matching toys the chosen game reads (`later` false), or the later games' (true), in catalogue order.
        std::vector<const collection::Toy*> AddToys(bool later, const std::string& search) const;
        const collection::Toy* DrawAddGrid(ImVec2 size, const std::string& search);
        bool DrawAddToy(const collection::Toy& toy, int pass, float cell, const std::string& search);
        // A card's caption: what a later game's toy needs (pass 1) until that game is installed, else the category and
        // how many are owned.
        bool AddToyNeedsGame(const collection::Toy& toy, int pass) const;
        std::string AddToyLine(const collection::Toy& toy, int pass) const;
        void DrawAddVersions(const collection::Toy* chosen, float listH);
        void DrawAddFooter(const collection::Toy* chosen);
        void CreateAddFigure(const collection::Toy* chosen, const std::string& versionName);
        void AddCreated(const std::string& path, const std::string& name); // its name, the toast, the seat of the +
        void DrawManage();
        void DrawTrash();
        void DrawBackups();
        void DrawImportExport();
        void DrawUnknown();
        void DrawTidy();
        void HandleShortcuts();
        // Select mode: the cards picked for one Reset or Delete, kept while a search or a filter hides them.
        void StartSelecting(const std::string& path); // and picks that card (empty: none)
        void StopSelecting();
        void Pick(const std::string& path, bool range); // a click: ticks or unticks; `range`: ticks from the last one
        void PickAll(); // every card shown
        std::string PickKey(const collection::Figure& figure) const
        {
            return CardOf(figure).first->path;
        } // a swapper by its top
        void DrawSelectBar();
        void DrawBatchConfirm();
        void RunBatch(bool reset);
        // `villain`: the one a trap holds (HeldVillain), drawn small over the trap's picture (collection::TrapPicture);
        // `picture`: a made creation's own (collection::CreationPicturePath), drawn instead of the toy's; `ring`: the
        // colour of the figure's base round it (BaseRing), 0 for none.
        void DrawIcon(ImDrawList* draw, const collection::Toy* toy, collection::VariantKind kind, ImVec2 at, float size,
            bool large, uint16_t variant = 0, uint16_t villain = 0, const std::string& picture = {}, uint32_t ring = 0);
        // The best picture of a toy (its variant's artwork when the game has one, else a portrait), fitted into the square
        // `box` at `at` and centred; the drawn icon when there is none.
        void DrawPicture(ImDrawList* draw, const collection::Toy* toy, collection::VariantKind kind, uint16_t variant,
            ImVec2 at, float box, uint16_t villain = 0, const std::string& made = {});
        // A swapper's picture, its two halves joined as the game's swap screen shows them (shared/collection/icons.h,
        // SwapperPicture), fitted into the square `box` at `at` and centred. False when a half has no such picture from
        // a disc: the caller draws the top's picture with the bottom small in a corner (DrawBottom).
        bool DrawSwapper(ImDrawList* draw, const collection::Toy* top, uint16_t topVariant,
            const collection::Toy* bottom, uint16_t bottomVariant, ImVec2 at, float box);
        bool DrawSwapper(ImDrawList* draw, const collection::Card& card, ImVec2 at, float box);
        // DrawSwapper's texture, asked for on the first call.
        const FigureIconTexture& SwapperTexture(
            const collection::Toy& top, uint16_t topVariant, const collection::Toy& bottom, uint16_t bottomVariant);
        // The picture's texture once the loader read it (pending and empty until then), asked for on the first call.
        const FigureIconTexture& Icon(const collection::Toy* toy, collection::VariantKind kind, bool large,
            uint16_t variant, uint16_t villain = 0, const std::string& picture = {});
        // A card's top left corner, as the Toy Box's: `toy`'s element icon at `at` (a disc in its colour until a disc
        // with icons is read), split with `lower`'s element (a swapper's bottom) when that differs; below it the type
        // icon of `typed` (a swapper's bottom: its movement), or the class of a made creation crystal (`battleClass`),
        // when there is one.
        void DrawCornerIcons(ImDrawList* draw, const collection::Toy* toy, const collection::Toy* typed,
            const collection::Toy* lower, int battleClass, ImVec2 at, float size);
        // DrawCornerIcons' parts, for the sheet's badges too: a disc's icon looked up by `find` once per key, `toy`'s
        // element icon, the type icon (null without `typed` or `battleClass`), the drawn mark of a version.
        const FigureIconTexture& CornerIcon(const std::string& key, std::function<std::string()> find);
        const FigureIconTexture& ElementIcon(const collection::Toy& toy);
        const FigureIconTexture* TypeIcon(const collection::Toy* typed, int battleClass);
        const FigureIconTexture& KindMarkIcon(collection::VariantKind kind);
        // `toy`'s element icon (a disc in its colour until a disc gives it), split with `lower`'s when that differs.
        void DrawElementIcon(
            ImDrawList* draw, const collection::Toy& toy, const collection::Toy* lower, ImVec2 at, float size);
        void DrawSheetBadges(const collection::Card& card, float width); // wrapped to `width`
        // The villain a trap holds (its stored id, 1-46), 0 for an empty trap or any other figure.
        static uint16_t HeldVillain(const collection::Figure& figure);
        void DrawFitted(ImDrawList* draw, const FigureIconTexture& picture, ImVec2 at, float box); // centred in `box`
        // A hat's icon from an installed game's disc (collection::HatIconPath): null until read, and when no disc has it.
        ImTextureRef HatPicture(uint16_t hat);
        ImTextureRef VillainPicture(const collection::Villain& villain); // Trap Team's picture of it
        // A swapper (Swap Force) is one card: the top stands for it, the bottom is drawn small at its corner.
        collection::Card CardOf(const collection::Figure& figure) const;
        bool Busy(const collection::Figure& figure) const { return CardOf(figure).Busy(); }
        // Busy, but not by the game whose portal the Toy Box window shows: that game moves its own figures between seats.
        bool SeatBusy(const collection::Figure& figure) const;
        void DrawLiveLine(ImVec2 at,
            float room); // the Toy Box window's line over the seats: the game, live or waiting, Open with the game
        void DrawRealSeat(ImDrawList* draw, size_t seat, ImVec2 at, ImVec2 end); // a real toy on the portal (read only)
        void DrawBottom(ImDrawList* draw, const collection::Figure& bottom, ImVec2 at, float size);
        void CloseOverlay();
        void Toast(const std::string& text, ui::ToastKind kind = ui::ToastKind::Info);

        // What Manage and the Figure page show from disk, read again only once the collection changed (m_generation):
        // drawn every frame, they read and decrypted every dump and backup at the display's rate.
        struct BackupRow
        {
            std::string path;
            std::string label; // "28 Oct 2026"
            std::string detail; // "level 6 · 2400 gold"
        };
        void RefreshDisk();
        const std::vector<BackupRow>& Backups(const std::string& figure);

        void PutOn(size_t seat, const std::string& path);
        // Why the seat would not take the figure now, as PutOn says it (`kind`: its toast's); empty when it would. The
        // seats grey out by it while a figure is dragged, so the hint and the toast never disagree.
        std::string Refusal(size_t seat, const collection::Figure& figure, ui::ToastKind* kind = nullptr) const;
        // A seat's figure dropped on another seat: it moves there; onto a taken player seat, "Swap players?" first.
        void MoveSeat(size_t from, size_t to);
        void DrawSwapQuestion();
        // A seated figure's picture (a swapper's halves joined), `size` square at `at`.
        // `card`: a swapper half with its other half; false: the half alone (a real half on the portal without it).
        void DrawSeatPicture(
            ImDrawList* draw, const collection::Figure& figure, ImVec2 at, float size, bool card = true);
        // Its picture, `size` square, under the pointer where it was grabbed (m_grab), while it is dragged.
        void DrawDragged(const collection::Figure& figure, float size);
        void OpenFigure(const std::string& path);
        void Import(const std::vector<std::string>& paths);
        void ExportTo(const std::vector<std::string>& paths);
        bool Writable(const collection::Figure& figure) const;
        std::string Name(const collection::Figure& figure, bool card = true) const;
        // A real half on the portal without its linked other half: shown as the half alone.
        bool LoneOnPortal(const collection::Figure& figure) const;
        // The real swapper half the game plays with a live seat's lone virtual half (a mixed portal), and the two as a card.
        std::optional<collection::Figure> JoinedHalf(size_t seat) const;
        static collection::Card JoinedCard(const collection::Figure& seated, const collection::Figure& half)
        {
            return seated.IsSwapTop() ? collection::Card{ &seated, &half } : collection::Card{ &half, &seated };
        }
        std::string Detail(const collection::Figure& figure) const;
        std::string SeatName(size_t seat) const;
        std::string SeatTag(size_t seat) const; // "P1", "P2"; "On" for the shared seats
        std::string SectionName(const collection::Section& section) const;
        std::string LiveGame(const collection::Figure& figure) const; // "Spyro's Adventure" when a game holds it

        App& m_app;
        CollectionModel m_model;
        bool m_opened = false;
        std::shared_ptr<FigureIconCache> m_icons;

        // The shelf: filtered and cut into sections when something it depends on changed.
        int m_generation = 0;
        uint64_t m_modelReads = 0; // m_model.Reads() when m_generation last followed it
        std::string m_listKey;
        std::vector<collection::Figure> m_list;
        std::vector<collection::Section> m_sections;
        int m_hiddenStarters = 0;
        bool m_starterBanner = false; // Rebuild: CollectionModel::ShowsStarterBanner
        std::string m_starterNames; // what the box of the game's starter pack holds
        ShelfFilter m_filter; // Sort, Element, Works in, Type (the search is m_search)
        char m_search[64] = {};
        bool m_searchChoosing = false; // the search is shown in the choose banner's place
        bool m_allGames = false; // Works in > All games: also what the shown game can't take
        bool m_openFilters =
            false; // the screenshot test opens the Sort and filter panel, and closes it at the next screen
        bool m_closeFilters = false;
        bool m_focusSearch = false; // Y, F3: the search box takes the keyboard next frame
        int m_choosing = -1; // the seat the next card goes on (a seat clicked, A, LT / RT); -1: browsing
        std::vector<ImVec2> m_crossAt; // where each seat's X was drawn this frame (-1: none), for the test
        int m_navSeat = -1; // the seat with the keyboard or pad focus this frame, -1: none
        int m_testMenu =
            0; // the screenshot test opens a menu on its own: 1 Manage's, 2 the figure sheet's, 3 its Put on the portal
        bool m_testScrollBottom = false; // the screenshot test shows the shelf's last row and its bottom spacing
        bool m_testScrollSheet = false; // the screenshot test shows the end of the sheet or of Edit (the upgrades)
        int m_hoverSeat = -1; // the seat under the mouse this frame
        int m_focusSeat = -1; // focus this seat next frame (the screenshot test),
        bool m_focusCard = false; // or the shelf's first card
        int m_seatMenu = -1; // the seat whose right-click menu is open
        int m_swapFrom = -1, m_swapTo = -1; // the players "Swap players?" asks about; -1: no question
        std::string m_selected; // the card with the focus
        std::string m_toggleFavourite; // the card whose star was clicked this frame (HandleShortcuts applies it)
        std::string m_moveCard, m_moveBefore; // Custom sort: a card to put before another ("": last), the same way
        std::string m_moving; // the card More > Move carries (pad, keyboard); empty: none
        ImVec2 m_grab{}; // the pointer's place in the picture pressed last (GrabOffset), for the drag that follows
        std::string m_focusPath; // focus this card next frame (after a move)
        std::string m_hovered; // the card under the mouse or the focus (X: its sheet)
        bool m_selecting = false;
        std::set<std::string> m_picked;
        std::string m_pickAnchor; // the last card ticked: Shift-click ticks from it
        int m_pickedGeneration = -1; // m_picked lost the figures gone since
        std::string m_batchConfirm; // "reset", "delete": the question asked over the shelf

        // The overlays.
        Overlay m_overlay = Overlay::None;
        std::string m_figure; // the figure sheet's dump
        bool m_details = false; // the sheet's Details are open
        struct SwapView
        {
            bool open = false;
            bool fromAdd = false;
            std::string top, bottom; // the pair it opened on
            SwapHalf pick[2]; // the top, the bottom
            SwapHalf shown[2]; // the pair drawn: the last one whose joined picture was ready
        };
        SwapView m_swap;
        bool m_editing = false;
        std::string
            m_sheetShown; // the figure and the view (sheet, Edit, Change...) drawn last: another one opens at the top
        bool m_sheetTop = false; // a new one is shown: its scrolling body starts at the top too
        figures::FigureStats m_edit;
        figures::FigureStats m_editBase; // as read when Edit stats opened: Save writes back only what changed since
        // A swapper's Edit shows one half (Top or Bottom); the other half's pending edit waits here, Save writes both.
        bool m_editBottom = false;
        figures::FigureStats m_editOther;
        figures::FigureStats m_editOtherBase;
        char m_nickname[64] = {}; // 16 characters of up to 3 bytes, and the terminator
        char m_bankAmount[12] = {}; // the gold bank's Deposit / Withdraw amount
        // A creation crystal's Edit: its own fields, the class, element and parts under Advanced.
        figures::CrystalStats m_crystal, m_crystalBase;
        uint16_t m_crystalType = 0; // its element; changes only on a crystal made here
        bool m_crystalAdvanced = false;
        char m_crystalName[32] = {};
        // Each part's named ids (collection::PartName) by parameter, read once per Edit: stored value, name.
        std::map<size_t, std::vector<std::pair<uint16_t, std::string>>> m_crystalParts;
        char m_label[64] = {};
        std::string m_confirm; // "reset", "delete": the question asked over the sheet
        bool m_askEmptyTrap = false; // the question over a trap's Edit: None also takes the villains it does not show
        std::string m_addGame = "ssa";
        uint16_t m_addToy = 0xFFFF;
        int m_addVersion = 0; // 0: standard, else 1 + an index in the toy's variants
        int m_addCategory = -1;
        bool m_addFits = false; // the list holds only what m_addSeat takes ("Fits <seat>")
        char m_addSearch[64] = {};
        bool m_addShowAll = false; // the later games' toys too, after Show all figures
        std::string m_addJump; // the section a chip asked to scroll to
        mutable std::string m_addHitsFor; // AddSearchHit's results for this search and game, by toy type
        mutable std::map<uint16_t, int> m_addHits;
        char m_addLabel[64] = {};
        std::string m_created; // the figure Add a figure just made
        int m_addSeat = -1; // Add a figure opened from this seat's +, -1: from elsewhere
        int m_diskGeneration = -1;
        std::vector<collection::TrashEntry> m_trash;
        std::vector<collection::Figure> m_trashFigures; // the figure each trashed dump is (by m_trash's order)
        size_t m_starters = 0; // untouched starters (Manage > Tidy)
        std::map<std::string, std::vector<BackupRow>> m_backups; // per figure, filled as asked
        int m_manageTab = 0;
        bool m_shelfTop = false; // the shelf back to its top on the next frame (choosing a figure for a seat)
        bool m_manageFresh = true; // Manage has just opened: the focus goes to the tab it opened on, not the first
        std::string m_backupsOf;
        std::string m_backupsScrolled; // the figure whose backups were scrolled into view when they opened
        // A real portal while no game runs (collection_toys.cpp, docs/collection_ui.md "A real portal"): its toys, each with
        // the dump the sheet edits (its copy in the collection, or a scratch file when no copy is kept).
        struct PortalToy
        {
            int slot = -1;
            std::string path; // empty: unreadable, or waiting for the player's choice
            bool copy = false; // `path` is the toy's copy in the collection
            bool unreadable = false;
            FigureData toy{}; // as last read from the toy
        };
        std::vector<PortalToy> m_portalToys;
        uint64_t m_portalToysSeen = ~uint64_t(0);
        struct ToyChoice // a copy and its toy both changed: which progress to keep
        {
            int slot = -1;
            std::string path;
            FigureData toy{};
        };
        std::vector<ToyChoice> m_toyChoices;
        std::vector<int> m_toyChoiceKeep; // a swapper's dialog: per half, 0 the toy's progress, 1 the copy's
        struct ToyWrite
        {
            int slot = -1;
            std::string path;
            bool copy = false, quiet = false; // quiet: a sync on placement, not the player's Save
            FigureData before{}, image{};
        };
        std::vector<ToyWrite> m_toyWrites;
        bool RealPortalShown() const; // the toys row takes the seats' place
        void SyncPortalToys();
        void ShowPortalToy(int slot, const FigureData& toy, const collection::RealCopy& copy);
        void DropPortalToy(const PortalToy& toy);
        void WriteToToys(const collection::Card& card); // after Save: each half on the portal gets its dump
        void TookToyWrites();
        void DrawPortalToys(float width);
        void DrawToyChoice();
        const PortalToy* PortalToyOf(const std::string& path) const;
        // The toys as tiles: a swapper's bottom goes with its top (one tile, both halves).
        std::vector<const PortalToy*> ShownPortalToys() const;
        void PairToyHalves(); // copies off: the toys' halves on the portal as one card each
    public:
        // Each half's slot: a free top joins the nearest free bottom read before it; links of halves still there stay.
        static void PairHalvesBySlot(const std::vector<std::pair<int, collection::Figure*>>& halves);

    private:
        // The editor's changes written to the figure as it is now (Save). False with the reason.
        bool ApplyEdits(const collection::Figure& figure, const collection::Figure* bottom, std::string* error);

        uint16_t m_unknownType = 0xFFFF;
        int m_unknownCategory = -1;
        char m_unknownName[64] = {};
    };
}
