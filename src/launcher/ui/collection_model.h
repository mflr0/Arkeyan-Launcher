#pragma once

// The Collection page's data, with no UI: the shared collection (ArkeyanRuntime's library, src/shared/collection), the seats
// of the game's next session, and what changes on disk while a game runs (docs/collection_ui.md).
#include "shared/collection/collection.h"
#include "shared/collection/search.h"
#include "shared/collection/upgrades.h"
#include "shared/toybox_link.h"
#include <cstdint>
#include <functional>
#include <future>
#include <string>
#include <string_view>
#include <vector>

namespace toyboxlinkclient
{
    class Client;
}

namespace launcher_ui
{
    // The file the game's emulated portal starts from: portal.txt in its save folder (ARKEYAN_SAVE_DIR, else its runtime's
    // data folder), "<slot> <path>" lines, rewritten by the game at every change. Empty for a game with no runtime.
    std::string SessionFile(const collection::Game& game);

    // Whether a figure can sit on the seat. Unknown toys must be identified before seating.
    bool SeatAccepts(const collection::Seat& seat, const collection::Figure& figure);
    // Whether the seat takes the toy's family (Add a figure's "Fits <seat>").
    bool SeatTakes(const collection::Seat& seat, const collection::Toy& toy);

    // One path per seat of `game` (empty: a free seat), from the session file: a figure goes to the seat of its slot when
    // it fits there, else to the first free seat that takes it, as the game's Toy Box does. Paths of the old figure
    // folder lead to their copies in the collection.
    // A file beside a figure, in the collection's own path format (collection::PathOf: folder, "/", file),
    // so a swapper's other half compares equal to its path on every system.
    std::string BesideFigure(const std::string& figurePath, const std::string& file);
    std::vector<std::string> ReadSeats(const collection::Game& game, const std::string& file);
    // Each seat in its slot (collection::SeatSlot: two for a player seat where the seats take swappers), a swapper's
    // bottom (the top's partner) in the slot after its top. False if the file cannot be written.
    bool WriteSeats(const collection::Game& game, const std::string& file, const std::vector<std::string>& seats);
    // The portal slot a seat starts at, and the seat of a slot, for the game.
    int SeatFirstSlot(const collection::Game& game, size_t seat);
    int SlotSeat(const collection::Game& game, int slot);

    // A hat's name in the launcher's language (English when that language has none), "hat 7" for a number no game has,
    // "no hat" for 0.
    std::string HatText(uint16_t hat);
    // What the figure sheet's Hats row says: the hat each game that takes the figure shows, one line per hat ("Giants:
    // Pirate Hat"; "All games: ..." when every one of them shows the same); empty when none shows one.
    std::string HatsText(const collection::Figure& f);
    // The same, line by line, with the hat each line names.
    std::vector<std::pair<uint16_t, std::string>> HatLines(const collection::Figure& f);

    // "Spyro's Adventure" for "ssa": the game's name without the series' prefix; the id itself if unknown.
    std::string ShortGameName(const std::string& game);
    // "Skylanders: Giants": titles, headers and messages (the short name is for chips, filters and a select's rows).
    std::string FullGameName(const std::string& game);

    // The launcher's own state from before the shared collection, moved once: favorites ([collection] favourites, file
    // names) become collection.json's, and the figures that started on the portal ([portal] place) the next session's
    // seats, unless the session file already names some. `legacy` is the old figure folder (LegacyFolder()).
    // Returns the seats to write, empty if nothing changes.
    std::vector<std::string> MoveLauncherSettings(const collection::Game& game, const std::string& legacy,
        const std::vector<std::string>& favourites, const std::vector<std::string>& place);

    // Names a toy the catalogue does not know: an entry in the collection's catalogue.json (by toy type), which the
    // catalogue adds at the next start, as the game's Toy Box does.
    bool NameUnknownToy(uint16_t type, const std::string& name, collection::Category category, const std::string& game);

    // A figure's name as typed, without the spaces around it: a name of spaces is no name (the toy's shows).
    std::string Trimmed(std::string_view text);

    // Edit stats' Save: the figure as it is `now` (a game may have played it since the editor opened on `base`), with
    // only the fields the player changed (`edited`, and the nickname from `baseNickname` to `nickname`).
    figures::FigureStats MergeEditedStats(const figures::FigureStats& now, const figures::FigureStats& base,
        const figures::FigureStats& edited, const std::string& baseNickname, const std::string& nickname);

    // The game whose upgrade texts the sheet and Edit show for a toy: the one picked in the selector when it reads the
    // toy, else the newest game that reads it and is installed (`installed`), else the selector's.
    std::string UpgradeTextGame(
        const std::string& selected, uint16_t type, const std::function<bool(std::string_view game)>& installed);

    // The sheet's Upgrades block: the groups in order, each with the upgrades it shows (collection::UpgradeShown: once a
    // path is chosen only that path's), each marked bought or not. A group with nothing to show is left out.
    struct SheetUpgrade
    {
        size_t index = 0; // into the table's upgrades
        bool bought = false;
    };
    struct SheetUpgradeGroup
    {
        collection::UpgradePath path = collection::UpgradePath::Basic;
        std::vector<SheetUpgrade> upgrades;
    };
    std::vector<SheetUpgradeGroup> SheetUpgrades(const collection::UpgradeTable& table, uint16_t bits);
    std::vector<std::vector<collection::UpgradePath>> UpgradeEditorGroups(const collection::UpgradeTable& table);

    // Re-read immediately before saving; an unreadable or damaged figure is never rebuilt from the editor's old copy.
    bool SaveEditedStats(const std::string& path, const figures::FigureStats& base, const figures::FigureStats& edited,
        const std::string& nickname, std::string* error);

    // Edit stats' gold from what was typed: the digits at the start (none: 0), never above figures::MaxGold.
    uint16_t GoldFromText(std::string_view text);

    // Edit's Heroic Challenges: `count` done (0 to 32), the first ones, as the Toy Box sets them.
    uint32_t HeroicChallengeBits(int count);
    // Whether a game with Heroic Challenges (Spyro's Adventure, Giants) reads this toy: Edit shows the row only then.
    bool HasHeroicChallenges(uint16_t type);
    // What Reset to new clears: a figure's progress, or a creation crystal's creation.
    inline bool CanReset(const collection::Figure& f)
    {
        return collection::HasProgress(f) ||
               (f.toy != nullptr && f.toy->category == collection::Category::CreationCrystal);
    }

    // Add a figure's search: the shelf's smart search on `toy` as a new figure (a swapper with its bottom), then on each
    // of its versions. -1: no match; 0: the toy; 1 + i: its version i, the first that matches.
    int AddSearchHit(const collection::Toy& toy, const std::string& search, const std::string& game);

    // The bar's filters on the shelf (docs/collection_ui.md); -1 or empty: all.
    struct ShelfFilter
    {
        int element = -1;      // a collection::Element
        std::string game;      // the game that reads the toy ("giants": Works in)
        int category = -1;     // a collection::Category
        std::string
            text; // the smart search (collection::SearchMatches): names, elements, games, types, versions, levels
        collection::Sort sort = collection::DefaultSort;
        bool fitsGame = false; // with no `game`: without the toys the shown game can't take
        int seat = -1; // choosing for this seat of the model's game: only what goes there and the game reads
    };

    bool OnlineSessionRunning();
    // What one Reset or Delete over the picked cards did (select mode, docs/collection_ui.md).
    struct BatchResult
    {
        int done = 0;
        int inUse = 0; // skipped: a game uses it, or it sits on a seat that can't change now
        int unchanged = 0; // skipped: nothing to reset (an item, a trap...)
        int failed = 0;
        std::string error; // the first failure's reason
    };

    class CollectionModel
    {
    public:
        std::vector<collection::Figure> figures; // List(): every dump of the collection
        int bankGold = 0; // collection::BankGold(), read with the figures
        // A real portal's toys while no game runs and no copy is kept (collection_toys.cpp): Find's, never the shelf's.
        std::vector<collection::Figure> portalToys;
        std::string gameId = "ssa"; // the game whose seats, views and sections are shown
        std::string sourceFolder; // a room pins the active profile's folder instead of the library's startup folder
        std::vector<std::string> seats; // per seat of Game()
        // The Toy Box window (docs/toybox_window.md): the running game's seats come over its link (`live`), and every
        // change of a seat is sent to the game, which puts the figure on its portal at once and sends its seats back.
        toyboxlinkclient::Client* live = nullptr;
        std::vector<toyboxlink::Seat>
            liveSeats; // per seat of Game(): a virtual figure, a real toy (read only), nothing
        bool Live() const { return live != nullptr; }
        bool RealSeat(size_t seat) const
        {
            // liveSeats outlive the link: the game's last seats until it runs again.
            return Live() && seat < liveSeats.size() && liveSeats[seat].kind == toyboxlink::Seat::Kind::Real;
        }

        const collection::Game* Game() const;
        void Load();
        // Every `interval` ms: reloads when a dump, a lock, collection.json or the session file changed, or a lock's
        // process ended (the game quit). True when it reloaded.
        bool Poll(uint64_t now, uint64_t interval = 1500);
        // The same, with the folder's look and the reading on a thread of their own (a game writing figures reloads a big
        // collection often): true on the call that swaps the new figures in, a poll or two later. The page uses this one.
        bool PollInBackground(uint64_t now, uint64_t interval = 1500);
        void WaitForReload(); // the background reading done (the checks)
        // Counts the readings swapped in, by Load, a poll or the game's link: a page that polled elsewhere (the game
        // page's portal card) still sees the change.
        uint64_t Reads() const { return m_reads; }
        const collection::Figure* Find(const std::string& path) const;
        // The game holding a figure right now ("ssa"), empty when none: its portal is live, the seats are read-only.
        std::string RunningGame() const;
        // A figure's lock is a game using it only if that game says it runs (its marker, GameIsRunning): a process that
        // took over the number of a game that crashed is not the game.
        bool HeldByGame(const collection::LockInfo& lock) const;
        // The paths whose lock is held by a live process that is not the game it names (to clear in Manage).
        std::vector<std::string> LeftoverLocks() const;
        bool CanEditSeats() const;
        bool Incompatible(const collection::Figure& figure) const;
        // The banner that offers the game's starter pack above the shelf (collection::OffersStarterPack): not for an
        // empty collection (its empty state offers the pack), nor while choosing a figure for a seat.
        bool ShowsStarterBanner(bool realPortal, bool choosing) const;
        // Puts the figure on the seat (taking it off any other seat), or clears the seat with an empty path, and writes
        // the session file. False when the seats cannot be changed now or the game cannot read the figure.
        bool SetSeat(size_t seat, const std::string& path);
        // Exchanges two seats' figures and writes the session file; in the Toy Box window the game swaps its two players.
        // False when the seats cannot be changed now or a figure does not go on its new seat.
        bool SwapSeats(size_t a, size_t b);
        int SeatOf(const std::string& path) const; // -1 if on no seat
        // Moves the figure to the trash (collection::Delete), takes it off its seat and reloads. False, with the reason,
        // when the trash refuses it: then nothing has changed.
        bool Delete(const std::string& path, std::string* error);
        // A swapper's card: both halves go to the trash.
        bool DeleteCard(const std::string& path, std::string* error);
        // DeleteCard on each card (a swapper by either half), skipping the busy ones; the collection is read once, at the
        // end. Paths no longer in the collection are left out of the counts.
        BatchResult DeleteCards(const std::vector<std::string>& paths);
        // collection::ResetToNew on each card's figure (a swapper's top, as its sheet does), skipping the busy ones and
        // those with nothing to reset (CanReset).
        BatchResult ResetCards(const std::vector<std::string>& paths);
        // collection::Tidy that leaves the figures on a seat alone, then reloads. Returns how many moved.
        int Tidy();
        std::vector<std::string> OnPortal() const; // the seated paths
        // The figures the page shows, into `shown`, cut by collection::Shelf: every figure once, in titled sections
        // (Game, the shown game's first; Element; Category) or one shelf (the other sorts). Incompatible figures keep
        // their normal place and section, unknown toys follow the shelf. Choosing for a seat
        // leaves out incompatible figures. The untouched starters the game made on its own
        // are left out unless seated; `hidden` (optional) counts them.
        std::vector<collection::Section> Shelf(
            const ShelfFilter& filter, std::vector<collection::Figure>& shown, int* hidden = nullptr) const;

    private:
        // What a poll compares: the folder's files, and the session file apart, since writing the seats changes only it.
        struct FolderState
        {
            std::string files;
            std::string session;
            bool operator==(const FolderState&) const = default;
        };
        struct Reloaded
        {
            FolderState signature;
            bool changed = false;
            std::vector<collection::Figure> figures;
            std::vector<std::string> seats;
            uint64_t loads = 0;
        };
        static std::vector<collection::Figure> ReadFigures(const std::string& folder);
        static FolderState SignatureOf(const std::string& gameId, const std::string& folder);
        static std::string SessionSignatureOf(const std::string& gameId);
        FolderState Signature() const { return SignatureOf(gameId, sourceFolder); }
        void SeatsWritten(); // after this model wrote the session file
        void LoadLive(); // seats and liveSeats from the link
        bool Remove(const std::string& path, std::string* error); // Delete without the reload
        collection::Card CardAt(const std::string& path) const; // the card a figure belongs to; first null: not found
        void Adopt(std::vector<collection::Figure> read, std::vector<std::string> readSeats, FolderState signature);
        FolderState m_signature;
        uint64_t m_reads = 0;
        uint64_t m_nextPoll = 0;
        uint64_t m_liveGeneration = 0;
        uint64_t m_loads = 0; // Load calls and seat writes: a background reading started before the last one is dropped
        std::future<Reloaded> m_reload;
    };
}
