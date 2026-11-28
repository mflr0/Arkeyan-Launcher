#pragma once

// The Collection page's data, with no UI: the shared collection (ArkeyanRuntime's library, src/shared/collection), the seats
// of the game's next session, and what changes on disk while a game runs (docs/collection_ui.md).
#include "shared/collection/collection.h"
#include "shared/collection/search.h"
#include "shared/toybox_link.h"
#include <cstdint>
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
    // The file the game's emulated portal starts from: portal.txt in its save folder (SKY_SAVE_DIR, else its runtime's
    // data folder), "<slot> <path>" lines, rewritten by the game at every change. Empty for a game with no runtime.
    std::string SessionFile(const collection::Game& game);

    // Whether a figure can sit on the seat. Unknown toys must be identified before seating.
    bool SeatAccepts(const collection::Seat& seat, const collection::Figure& figure);

    // One path per seat of `game` (empty: a free seat), from the session file: a figure goes to the seat of its slot when
    // it fits there, else to the first free seat that takes it, as the game's Toy Box does. Paths of the old figure
    // folder lead to their copies in the collection.
    // A file beside a figure, in the collection's own path format (collection::PathOf: folder, "/", file),
    // so a swapper's other half compares equal to its path on every system.
    std::string BesideFigure(const std::string& figurePath, const std::string& file);
    std::vector<std::string> ReadSeats(const collection::Game& game, const std::string& file);
    // Seat i in slot i; Swap Force's six slots: player 1 on 0 and 1, player 2 on 2 and 3, the item on 4, the adventure pack on
    // 5, a swapper's bottom (the top's partner) in the slot after its top. False if the file cannot be written.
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

    // Re-read immediately before saving; an unreadable or damaged figure is never rebuilt from the editor's old copy.
    bool SaveEditedStats(const std::string& path, const figures::FigureStats& base, const figures::FigureStats& edited,
        const std::string& nickname, std::string* error);

    // Edit stats' gold from what was typed: the digits at the start (none: 0), never above figures::MaxGold.
    uint16_t GoldFromText(std::string_view text);

    // The bar's filters on the shelf (docs/collection_ui.md); -1 or empty: all.
    struct ShelfFilter
    {
        int element = -1;      // a collection::Element
        std::string game;      // the game that reads the toy ("giants": Works in)
        int category = -1;     // a collection::Category
        std::string
            text; // the smart search (collection::SearchMatches): names, elements, games, types, versions, levels
        collection::Sort sort = collection::Sort::Recent;
        int seat = -1; // choosing for this seat of the model's game: only what goes there and the game reads
    };

    bool OnlineSessionRunning();

    class CollectionModel
    {
    public:
        std::vector<collection::Figure> figures; // List(): every dump of the collection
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
            return seat < liveSeats.size() && liveSeats[seat].kind == toyboxlink::Seat::Kind::Real;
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
        // collection::Tidy that leaves the figures on a seat alone, then reloads. Returns how many moved.
        int Tidy();
        std::vector<std::string> OnPortal() const; // the seated paths
        // The figures the page shows, into `shown`, cut by collection::Group's shelf for Game(): every figure once,
        // favorites first, then what the game took (newest first), then by element (Sort::Recent; the other sorts ignore
        // favorites); incompatible figures keep their normal place, unknown toys follow the shelf. Choosing for a seat
        // leaves out incompatible figures. The untouched starters the game made on its own
        // are left out unless seated; `hidden` (optional) counts them.
        std::vector<collection::Section> Shelf(
            const ShelfFilter& filter, std::vector<collection::Figure>& shown, int* hidden = nullptr) const;

    private:
        struct Reloaded
        {
            std::string signature;
            bool changed = false;
            std::vector<collection::Figure> figures;
            std::vector<std::string> seats;
            uint64_t loads = 0;
        };
        static std::vector<collection::Figure> ReadFigures(const std::string& folder);
        static std::string SignatureOf(const std::string& gameId, const std::string& folder);
        std::string Signature() const { return SignatureOf(gameId, sourceFolder); }
        void LoadLive(); // seats and liveSeats from the link
        void Adopt(std::vector<collection::Figure> read, std::vector<std::string> readSeats, std::string signature);
        std::string m_signature;
        uint64_t m_nextPoll = 0;
        uint64_t m_liveGeneration = 0;
        uint64_t m_loads = 0; // Load calls: a background reading started before the last one is dropped
        std::future<Reloaded> m_reload;
    };
}
