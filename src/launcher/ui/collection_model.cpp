#include "launcher/ui/collection_model.h"
#include "launcher/toybox_link_client.h"
#include "launcher/atomic_file.h"
#include "launcher/game_names.h"
#include "launcher/env.h"
#include "launcher/launcher.h"
#include "launcher/game_settings.h"
#include "launcher/game_install.h"
#include "launcher/i18n.h"
#include "launcher/ui/components/core.h"
#include "shared/dir_list.h"
#include "shared/collection/datadir.h"
#include "shared/collection/json.h"
#include "shared/collection/save_backup.h"
#include "shared/collection/seat_slots.h"
#include <fstream>
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <set>

namespace launcher_ui
{
    namespace fs = std::filesystem;

    std::string SessionFile(const collection::Game& game)
    {
        if (FindGame(game.id) == nullptr) // no runtime of ours yet
            return {};
        if (const char* saves = arkeyanenv::Get("ARKEYAN_SAVE_DIR"); saves != nullptr && *saves != '\0')
            return std::string(saves) + "/portal.txt";
        // The player's folder for the game (the profile's, else the game's own), as host/portal.cpp asks for it.
        std::filesystem::path folder = datadir::PlayerGame(game.id);
        return folder.empty() ? std::string() : datadir::Text(folder / "portal.txt");
    }

    int SeatFirstSlot(const collection::Game& game, size_t seat) { return collection::SeatSlot(game, seat); }

    int SlotSeat(const collection::Game& game, int slot) { return collection::SlotSeat(game, slot); }

    // The collection's own spelling of a dump's path (a portal.txt line may use another: backslashes, "//", a symlink), so the
    // seats, the shelf and the sheets all name a figure the same way. Anything else is left as it is.
    static std::string Canonical(const std::string& path)
    {
        if (path.empty())
            return {};
        std::string normal = path;
        std::replace(normal.begin(), normal.end(), '\\', '/');
        std::error_code error;
        const fs::path original = datadir::FromText(normal);
        fs::path file = fs::canonical(original, error); // resolves both directory and individual-file links
        if (error)
            file = original;
        error.clear();
        if (file.has_filename() && fs::equivalent(file.parent_path(), datadir::FromText(collection::Folder()), error) &&
            !error)
            return collection::PathOf(datadir::Text(file.filename()));
        return path;
    }

    // The dump's first four bytes (its serial): 0 when unreadable. Two files with one serial are one toy.
    static uint32_t SerialOf(const std::string& path)
    {
        SDL_IOStream* file = SDL_IOFromFile(path.c_str(), "rb");
        if (file == nullptr)
            return 0;
        uint32_t serial = 0;
        if (SDL_ReadIO(file, &serial, sizeof serial) != sizeof serial)
            serial = 0;
        SDL_CloseIO(file);
        return serial;
    }

    bool SeatAccepts(const collection::Seat& seat, const collection::Figure& figure)
    {
        return figure.toy != nullptr && SeatTakes(seat, *figure.toy);
    }

    bool SeatTakes(const collection::Seat& seat, const collection::Toy& toy) { return seat.Takes(toy); }

    std::vector<std::string> ReadSeats(const collection::Game& game, const std::string& file)
    {
        std::vector<std::string> seats(game.seats.size());
        size_t size = 0;
        char* text = file.empty() ? nullptr : static_cast<char*>(SDL_LoadFile(file.c_str(), &size));
        if (text == nullptr)
            return seats;
        std::string lines(text, size);
        SDL_free(text);

        struct Placed
        {
            int slot;
            std::string path;
            collection::Figure figure;
        };
        std::vector<Placed> placed;
        for (size_t begin = 0; begin < lines.size();)
        {
            size_t end = std::min(lines.find('\n', begin), lines.size());
            std::string line = lines.substr(begin, end - begin);
            begin = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            size_t space = line.find(' ');
            if (space == std::string::npos)
                continue;
            Placed p{ atoi(line.c_str()), Canonical(collection::MigratedPath(line.substr(space + 1))), {} };
            // One toy sits once: the same file on two lines (a hand edit), or two files of one serial, count for the first.
            bool again =
                std::any_of(placed.begin(), placed.end(), [&](const Placed& other) { return other.path == p.path; });
            if (again || p.path.empty())
                continue;
            if (collection::Read(p.path, p.figure))
            {
                uint32_t serial = SerialOf(p.path);
                again = serial != 0 && std::any_of(placed.begin(), placed.end(),
                                           [&](const Placed& other) { return SerialOf(other.path) == serial; });
                if (!again)
                    placed.push_back(std::move(p));
            }
            else
            {
                // Keep an unreadable entry on its original seat: the player can see it is missing and take it off.
                p.figure = {};
                placed.push_back(std::move(p));
            }
        }
        // A swapper is one seat: its bottom (the top's partner, when the top is placed too) is not a seat of its own.
        for (size_t i = 0; i < placed.size();)
        {
            const collection::Figure& half = placed[i].figure;
            bool follows = false;
            if (half.IsSwapBottom() && !half.partner.empty())
                for (const Placed& other : placed)
                    follows = follows || (other.figure.IsSwapTop() && other.figure.file == half.partner);
            if (follows)
                placed.erase(placed.begin() + i);
            else
                i++;
        }
        for (Placed& p : placed)
            p.slot = collection::SlotSeat(game, p.slot);
        std::vector<bool> done(placed.size());
        for (size_t i = 0; i < placed.size(); i++)
        {
            int slot = placed[i].slot;
            if (slot >= 0 && size_t(slot) < seats.size() && seats[slot].empty() &&
                (placed[i].figure.toy == nullptr || SeatAccepts(game.seats[slot], placed[i].figure)))
            {
                seats[slot] = placed[i].path;
                done[i] = true;
            }
        }
        for (size_t i = 0; i < placed.size(); i++)
        {
            if (done[i])
                continue;
            for (size_t s = 0; s < seats.size(); s++)
            {
                if (seats[s].empty() && SeatAccepts(game.seats[s], placed[i].figure))
                {
                    seats[s] = placed[i].path;
                    break;
                }
            }
        }
        return seats;
    }

    bool WriteSeats(const collection::Game& game, const std::string& file, const std::vector<std::string>& seats)
    {
        if (file.empty())
            return false;
        std::string text;
        for (size_t i = 0; i < seats.size(); i++)
        {
            if (seats[i].empty())
                continue;
            int slot = SeatFirstSlot(game, i);
            text += fmt::format("{} {}\n", slot, seats[i]);
            // A swapper's bottom goes in the slot after its top.
            collection::Figure top;
            if (collection::SeatSlotCount(game, i) == 2 && collection::Read(seats[i], top) && top.IsSwapTop() &&
                !top.partner.empty())
                text += fmt::format("{} {}\n", slot + 1, BesideFigure(top.path, top.partner));
        }
        // UTF-8 paths (a user name with accents on Windows): FromText, never a narrow std::string, for std::filesystem.
        return launcher_files::WriteAtomic(datadir::FromText(file), text);
    }

    // A hat's name in the launcher's language (the catalogue's "hat_names", English when that language has none),
    // else its number.
    std::string HatText(uint16_t hat)
    {
        if (hat == 0)
            return Tr("no hat");
        std::string name = collection::Catalogue::Get().HatName(hat, i18n::Current());
        return name.empty() ? Tf("hat {}", hat) : name;
    }

    // The hat each game that takes the figure shows (the games that show none left out), one line per hat:
    // "Giants: Pirate Hat", "All games: ..." when every one of them shows the same.
    std::vector<std::pair<uint16_t, std::string>> HatLines(const collection::Figure& f)
    {
        std::vector<std::pair<uint16_t, std::string>> lines; // hat, games
        size_t taking = 0, showing = 0;
        for (const collection::Game& game : collection::Catalogue::Get().Games())
        {
            if (f.toy == nullptr || !collection::Catalogue::Get().Accepts(game.id, f.type))
                continue;
            // The Wii game reads the figures but shows no hats, the phone games show none either (a hidden one is not
            // listed at all).
            if (const GameInfo* info = FindGame(game.id); info == nullptr || info->platform != GamePlatform::Xbox360)
                continue;
            taking++;
            uint16_t hat = figures::HatFor(f.stats, game.id);
            // A game shows only the hats it has: its catalogue list, Spyro's Adventure the ones of its year.
            bool has = game.hats.empty() ? hat <= 45 && !collection::Catalogue::Get().HatName(hat).empty()
                                         : game.hats.count(hat) != 0;
            if (hat == 0 || !has)
                continue;
            showing++;
            auto line = std::find_if(lines.begin(), lines.end(), [&](const auto& l) { return l.first == hat; });
            if (line == lines.end())
                lines.push_back({ hat, ShortGameName(game.id) });
            else
                line->second += ", " + ShortGameName(game.id);
        }
        for (auto& [hat, games] : lines)
            games = Tf("{}: {}",
                lines.size() == 1 && showing == taking && taking > 1 ? std::string(Tr("All games")) : games,
                HatText(hat));
        return lines;
    }

    std::string HatsText(const collection::Figure& f)
    {
        std::string text;
        for (const auto& [hat, line] : HatLines(f))
            text += (text.empty() ? "" : "\n") + line;
        return text;
    }

    std::string ShortGameName(const std::string& game)
    {
        if (const char* name = GameName(game, GameNameForm::Short)) // the launcher's games (game_names.h)
            return name;
        const collection::Game* found = collection::Catalogue::Get().FindGame(game);
        if (found == nullptr)
            return game;
        std::string name = found->name;
        if (name.rfind("Skylanders: ", 0) == 0)
            name = name.substr(12);
        return name;
    }

    std::string FullGameName(const std::string& game)
    {
        if (const char* name = GameName(game, GameNameForm::Full))
            return name;
        const collection::Game* found = collection::Catalogue::Get().FindGame(game);
        return found == nullptr ? game : found->name;
    }

    std::vector<std::string> MoveLauncherSettings(const collection::Game& game, const std::string& legacy,
        const std::vector<std::string>& favourites, const std::vector<std::string>& place)
    {
        // A file name of the old folder: its copy in the collection, else a dump of that name in the collection.
        auto copyOf = [&](const std::string& name) {
            std::error_code error;
            std::string full = name.find_first_of("/\\") != std::string::npos ? name : legacy + "/" + name;
            if (!legacy.empty() || full == name)
            {
                std::string copy = collection::MigratedPath(full);
                if (copy != full && fs::exists(datadir::FromText(copy), error))
                    return copy;
            }
            if (full == name && fs::exists(datadir::FromText(name), error))
                return name;
            std::string path = collection::PathOf(name);
            return fs::exists(datadir::FromText(path), error) ? path : std::string();
        };
        for (const std::string& name : favourites)
            if (std::string path = copyOf(name); !path.empty())
                collection::SetFavourite(path, true);

        std::vector<std::string> seats(game.seats.size());
        std::vector<std::string> current = ReadSeats(game, SessionFile(game));
        if (std::any_of(current.begin(), current.end(), [](const std::string& s) { return !s.empty(); }))
            return {};
        bool any = false;
        for (const std::string& name : place)
        {
            std::string path = name.rfind("new:", 0) == 0 ? std::string() : copyOf(name);
            collection::Figure figure;
            if (path.empty() || !collection::Read(path, figure))
                continue;
            for (size_t s = 0; s < seats.size(); s++)
            {
                if (seats[s].empty() && SeatAccepts(game.seats[s], figure))
                {
                    seats[s] = path;
                    any = true;
                    break;
                }
            }
        }
        return any ? seats : std::vector<std::string>{};
    }

    bool NameUnknownToy(uint16_t type, const std::string& name, collection::Category category, const std::string& game)
    {
        using collection::Json;
        std::string path = collection::Folder() + "/catalogue.json";
        Json root = Json::Object();
        size_t size = 0;
        SDL_PathInfo info;
        if (SDL_GetPathInfo(path.c_str(), &info))
        {
            char* data = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
            if (data == nullptr)
                return false;
            std::string error;
            Json parsed;
            const bool valid = Json::Parse(std::string(data, size), parsed, error) && parsed.IsObject() &&
                               (!parsed.Has("toys") || parsed["toys"].IsArray());
            SDL_free(data);
            if (!valid)
                return false;
            root = std::move(parsed);
        }
        const std::string trimmed = Trimmed(name);
        if (trimmed.empty())
            return false;
        Json toys = Json::Array();
        for (const Json& toy : root["toys"].Items())
            if (toy["type"].AsInt(-1) != type)
                toys.Push(toy);
        Json toy = Json::Object();
        toy.Set("type", int(type));
        toy.Set("name", trimmed);
        toy.Set("category", collection::CategoryId(category));
        toy.Set("game", game);
        toys.Push(toy);
        root.Set("format", 1);
        root.Set("toys", toys);
        std::string text = root.Dump();
        std::error_code error;
        fs::create_directories(datadir::FromText(collection::Folder()), error);
        return launcher_files::WriteAtomic(datadir::FromText(path), text);
    }

    // ---- CollectionModel ------------------------------------------------------------------------------------------

    const collection::Game* CollectionModel::Game() const { return collection::Catalogue::Get().FindGame(gameId); }

    std::string BesideFigure(const std::string& figurePath, const std::string& file)
    {
        const size_t slash = figurePath.find_last_of("/\\");
        return slash == std::string::npos ? file : figurePath.substr(0, slash) + "/" + file;
    }

    std::vector<collection::Figure> CollectionModel::ReadFigures(const std::string& folder)
    {
        if (folder.empty())
            return collection::List();
        std::vector<collection::Figure> read;
        std::error_code error;
        for (const auto& entry : ListDirectory(datadir::FromText(folder), error))
        {
            collection::Figure figure;
            if (entry.is_regular_file(error) && collection::IsDumpName(datadir::Text(entry.path().filename())) &&
                collection::Read(folder + "/" + datadir::Text(entry.path().filename()), figure))
                read.push_back(std::move(figure));
        }
        std::sort(read.begin(), read.end(), [](const auto& a, const auto& b) {
            return a.DisplayName() == b.DisplayName() ? a.file < b.file : a.DisplayName() < b.DisplayName();
        });
        return read;
    }

    void CollectionModel::Load()
    {
        m_loads++;
        std::vector<collection::Figure> read = ReadFigures(sourceFolder);
        const collection::Game* game = Game();
        std::vector<std::string> readSeats;
        if (live == nullptr && game != nullptr)
            readSeats = ReadSeats(*game, SessionFile(*game));
        Adopt(std::move(read), std::move(readSeats), Signature());
    }

    void CollectionModel::Adopt(
        std::vector<collection::Figure> read, std::vector<std::string> readSeats, FolderState signature)
    {
        m_reads++;
        figures = std::move(read);
        bankGold = collection::BankGold();
        if (live != nullptr)
            LoadLive();
        else
            seats = std::move(readSeats);
        for (std::string& seat : seats)
            if (const collection::Figure* figure = Find(seat))
                seat = figure->path;
        m_signature = std::move(signature);
    }

    void CollectionModel::LoadLive()
    {
        const collection::Game* game = Game();
        const size_t count = game != nullptr ? game->seats.size() : 0;
        m_reads++;
        m_liveGeneration = live->Generation();
        liveSeats = live->Seats();
        liveSeats.resize(count);
        seats.assign(count, std::string());
        for (size_t i = 0; i < count; i++)
            if (liveSeats[i].kind == toyboxlink::Seat::Kind::Virtual)
            {
                const collection::Figure* figure = Find(liveSeats[i].path);
                seats[i] = figure != nullptr ? figure->path : liveSeats[i].path;
            }
    }

    CollectionModel::FolderState CollectionModel::SignatureOf(const std::string& gameId, const std::string& folder)
    {
        // Names, sizes and times of the folder's files (dumps, locks, collection.json), the session file's time, and
        // whether each lock's process still runs: a game that quits leaves its locks behind (docs/collection.md).
        std::string signature = folder;
        std::error_code error;
        for (const fs::directory_entry& entry :
            ListDirectory(datadir::FromText(folder.empty() ? collection::Folder() : folder), error))
        {
            if (!entry.is_regular_file(error))
                continue;
            std::string name = datadir::Text(entry.path().filename());
            signature += fmt::format(
                "{}|{}|{};", name, entry.file_size(error), entry.last_write_time(error).time_since_epoch().count());
            if (name.size() > 5 && name.ends_with(".lock"))
                signature +=
                    collection::GetLock(datadir::Text(entry.path()).substr(0, datadir::Text(entry.path()).size() - 5))
                            .Busy()
                        ? "busy;"
                        : "free;";
        }
        return { std::move(signature), SessionSignatureOf(gameId) };
    }

    std::string CollectionModel::SessionSignatureOf(const std::string& gameId)
    {
        const collection::Game* game = collection::Catalogue::Get().FindGame(gameId);
        if (game == nullptr)
            return {};
        std::error_code error;
        const std::string session = SessionFile(*game);
        if (session.empty() || !fs::exists(datadir::FromText(session), error))
            return {};
        return fmt::format("{}", fs::last_write_time(datadir::FromText(session), error).time_since_epoch().count());
    }

    void CollectionModel::SeatsWritten()
    {
        // Only the session file is this model's own change: a dump another page added meanwhile is still read on the
        // next poll, and a reading started before the write (with the old seats) is dropped.
        m_signature.session = SessionSignatureOf(gameId);
        m_loads++;
    }

    bool CollectionModel::Poll(uint64_t now, uint64_t interval)
    {
        if (live != nullptr && live->Generation() != m_liveGeneration)
        {
            // The game sent its seats: shown at once (the figures' files are looked at on the usual beat).
            LoadLive();
            return true;
        }
        if (now < m_nextPoll)
            return false;
        m_nextPoll = now + interval;
        if (Signature() == m_signature)
            return false;
        Load();
        return true;
    }

    bool CollectionModel::PollInBackground(uint64_t now, uint64_t interval)
    {
        if (live != nullptr && live->Generation() != m_liveGeneration)
        {
            LoadLive();
            return true;
        }
        if (m_reload.valid())
        {
            if (m_reload.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return false;
            Reloaded read = m_reload.get();
            if (!read.changed || read.loads != m_loads) // unchanged, or loaded since it started
                return false;
            Adopt(std::move(read.figures), std::move(read.seats), std::move(read.signature));
            return true;
        }
        if (now < m_nextPoll)
            return false;
        m_nextPoll = now + interval;
        m_reload = std::async(std::launch::async, [gameId = gameId, folder = sourceFolder, known = m_signature,
                                                      loads = m_loads, withSeats = live == nullptr] {
            Reloaded read;
            read.loads = loads;
            read.signature = SignatureOf(gameId, folder);
            if (read.signature == known)
                return read;
            read.changed = true;
            read.figures = ReadFigures(folder);
            if (const collection::Game* game = collection::Catalogue::Get().FindGame(gameId); withSeats && game)
                read.seats = ReadSeats(*game, SessionFile(*game));
            return read;
        });
        return false;
    }

    void CollectionModel::WaitForReload()
    {
        if (m_reload.valid())
            m_reload.wait();
    }

    const collection::Figure* CollectionModel::Find(const std::string& path) const
    {
        if (path.empty())
            return nullptr;
        for (const collection::Figure& figure : figures)
            if (figure.path == path)
                return &figure;
        for (const collection::Figure& figure : portalToys)
            if (figure.path == path)
                return &figure;
        const std::string canonical = Canonical(path);
        for (const collection::Figure& figure : figures)
            if (figure.path == canonical)
                return &figure;
        // A file that is not there is no figure's (equivalent would open every figure's file for it, every frame).
        std::error_code missing;
        if (!fs::exists(datadir::FromText(path), missing))
            return nullptr;
        for (const collection::Figure& figure : figures)
        {
            std::error_code error;
            if (!path.empty() && fs::equivalent(datadir::FromText(figure.path), datadir::FromText(path), error) &&
                !error)
                return &figure;
        }
        return nullptr;
    }

    bool OnlineSessionRunning()
    {
        return savebackup::GameRunning(LauncherDataFolder() / "online" / "session" / "saves");
    }

    std::string CollectionModel::RunningGame() const
    {
        if (OnlineSessionRunning())
        {
            std::ifstream destination(LauncherDataFolder() / "online" / "destination.txt");
            std::string path, game;
            std::getline(destination, path);
            std::getline(destination, game);
            return game.empty() ? gameId : game;
        }
        if (FindGame(gameId) != nullptr && GameIsRunning(FoldersOf(gameId)))
            return gameId;
        // This game first: another game's busy figure must not hide it (and the other way round, the first one found is named).
        std::string other;
        for (const collection::Figure& figure : figures)
            if (HeldByGame(figure.lock))
            {
                if (figure.lock.game == gameId)
                    return gameId;
                if (other.empty())
                    other = figure.lock.game;
            }
        return other;
    }

    bool CollectionModel::HeldByGame(const collection::LockInfo& lock) const
    {
        if (!lock.Busy() || lock.game == "launcher")
            return false;
        return FindGame(lock.game) == nullptr ||
               GameIsRunning(FoldersOf(lock.game)); // not ours: the lock is all there is
    }

    std::vector<std::string> CollectionModel::LeftoverLocks() const
    {
        std::vector<std::string> paths;
        for (const collection::Figure& figure : figures)
            if (figure.lock.Busy() && figure.lock.game != "launcher" && !HeldByGame(figure.lock))
                paths.push_back(figure.path);
        return paths;
    }

    bool CollectionModel::CanEditSeats() const
    {
        if (OnlineSessionRunning())
            return false;
        const collection::Game* game = Game();
        if (live != nullptr)
            return game != nullptr && live->Current() == toyboxlinkclient::Client::State::Connected;
        return game != nullptr && !SessionFile(*game).empty() && RunningGame() != gameId;
    }

    bool CollectionModel::ShowsStarterBanner(bool realPortal, bool choosing) const
    {
        const bool owns = std::any_of(figures.begin(), figures.end(),
            [](const collection::Figure& figure) { return !collection::UntouchedStarter(figure); });
        return owns && !choosing && collection::OffersStarterPack(gameId, figures, realPortal);
    }

    bool CollectionModel::Incompatible(const collection::Figure& figure) const
    {
        return figure.toy != nullptr && !gameId.empty() && !collection::Catalogue::Get().Accepts(gameId, figure.type);
    }

    bool CollectionModel::SetSeat(size_t seat, const std::string& path)
    {
        if (!CanEditSeats() || seat >= seats.size())
            return false;
        if (live != nullptr)
        {
            // The game does it (its Toy Box's own checks: the lock of another program, a full portal, a real toy) and sends
            // its seats back; a figure on its portal is the game's, so it can move between seats.
            if (RealSeat(seat))
                return false;
            const collection::Figure* figure = path.empty() ? nullptr : Find(path);
            return path.empty() ? live->Off(int(seat)) : live->Put(int(seat), figure != nullptr ? figure->path : path);
        }
        const collection::Figure* found = path.empty() ? nullptr : Find(path);
        const std::string spelled = found != nullptr ? found->path : Canonical(path);
        if (!spelled.empty())
        {
            collection::Figure figure;
            if (Find(spelled) == nullptr || !collection::Read(spelled, figure) || Incompatible(figure) ||
                !SeatAccepts(Game()->seats[seat], figure) || figure.lock.Busy())
                return false;
            if (!figure.partner.empty() && collection::GetLock(BesideFigure(figure.path, figure.partner)).Busy())
                return false;
        }
        auto next = seats;
        if (!spelled.empty())
        {
            // A figure sits on one seat, and so does a toy: another file of the same serial leaves its seat too.
            const uint32_t serial = SerialOf(spelled);
            for (std::string& other : next)
                if (other == spelled || (serial != 0 && !other.empty() && SerialOf(other) == serial))
                    other.clear();
        }
        next[seat] = spelled;
        if (!WriteSeats(*Game(), SessionFile(*Game()), next))
            return false;
        seats = std::move(next);
        SeatsWritten();
        return true;
    }

    bool CollectionModel::SwapSeats(size_t a, size_t b)
    {
        const collection::Game* game = Game();
        if (!CanEditSeats() || a == b || a >= seats.size() || b >= seats.size() || a >= game->seats.size() ||
            b >= game->seats.size())
            return false;
        if (live != nullptr)
            return !RealSeat(a) && !RealSeat(b) && game->seats[a].player != 0 && game->seats[b].player != 0 &&
                   live->Swap(); // the link swaps the two players only
        auto next = seats;
        std::swap(next[a], next[b]);
        for (size_t seat : { a, b })
        {
            if (next[seat].empty())
                continue;
            collection::Figure figure;
            if (!collection::Read(next[seat], figure) || !SeatAccepts(game->seats[seat], figure))
                return false;
        }
        if (!WriteSeats(*game, SessionFile(*game), next))
            return false;
        seats = std::move(next);
        SeatsWritten();
        return true;
    }

    int CollectionModel::SeatOf(const std::string& path) const
    {
        if (path.empty())
            return -1;
        const collection::Figure* figure = Find(path);
        const std::string spelled = figure != nullptr ? figure->path : Canonical(path);
        for (size_t i = 0; i < seats.size(); i++)
            if (seats[i] == spelled)
                return int(i);
        return -1;
    }

    bool CollectionModel::Delete(const std::string& path, std::string* error)
    {
        if (!Remove(path, error))
            return false;
        Load();
        return true;
    }

    bool CollectionModel::Remove(const std::string& path, std::string* error)
    {
        if (OnlineSessionRunning())
        {
            if (error)
                *error = Tf("During the session, change figures in the game ({} > Toy Box).", ui::Ctx().gameMenu);
            return false;
        }
        const auto before = seats;
        const int seat = SeatOf(path);
        if (seat >= 0 && !SetSeat(size_t(seat), ""))
        {
            if (error != nullptr)
                *error = Tr("Couldn't write the seats for the next start");
            return false;
        }
        if (!collection::Delete(path, "deleted", error))
        {
            if (seat >= 0)
            {
                if (WriteSeats(*Game(), SessionFile(*Game()), before))
                    seats = before;
                else if (error != nullptr)
                    *error = Tr("The figure was kept, but its seat couldn't be restored.");
                SeatsWritten();
            }
            return false;
        }
        return true;
    }

    collection::Card CollectionModel::CardAt(const std::string& path) const
    {
        const collection::Figure* figure = Find(path);
        if (figure == nullptr)
            return {};
        return collection::CardOf(figures, size_t(figure - figures.data()));
    }

    BatchResult CollectionModel::DeleteCards(const std::vector<std::string>& paths)
    {
        BatchResult result;
        std::set<std::string> seen; // a swapper picked by both halves counts once
        for (const std::string& path : paths)
        {
            const collection::Card card = CardAt(path);
            if (card.first == nullptr || !seen.insert(card.first->path).second)
                continue;
            if (card.Busy() || OnlineSessionRunning() || (SeatOf(card.first->path) >= 0 && !CanEditSeats()))
            {
                result.inUse++;
                continue;
            }
            // Copied first: the halves point into `figures`, which stays as it is until the Load at the end.
            std::vector<std::string> halves;
            for (const collection::Figure* half : card.Halves())
                halves.push_back(half->path);
            std::string error;
            bool removed = true;
            for (const std::string& half : halves)
                removed = removed && Remove(half, &error);
            if (removed)
                result.done++;
            else if (result.failed++ == 0)
                result.error = error;
        }
        Load();
        return result;
    }

    BatchResult CollectionModel::ResetCards(const std::vector<std::string>& paths)
    {
        BatchResult result;
        std::set<std::string> seen; // a swapper picked by both halves counts once
        for (const std::string& path : paths)
        {
            const collection::Card card = CardAt(path);
            if (card.first == nullptr || !seen.insert(card.first->path).second)
                continue;
            if (card.Busy() || OnlineSessionRunning())
                result.inUse++;
            else if (!CanReset(*card.first))
                result.unchanged++;
            else if (std::string error; collection::ResetToNew(card.first->path, &error))
                result.done++;
            else if (result.failed++ == 0)
                result.error = error;
        }
        Load();
        return result;
    }

    bool CollectionModel::DeleteCard(const std::string& path, std::string* error)
    {
        const collection::Figure* figure = Find(path);
        std::string other =
            figure != nullptr && !figure->partner.empty() ? collection::PathOf(figure->partner) : std::string();
        if (!Delete(path, error))
            return false;
        // Deleting the first half cut the link; the other half goes too, and its seat.
        return other.empty() || Find(other) == nullptr || Delete(other, error);
    }

    int CollectionModel::Tidy()
    {
        if (OnlineSessionRunning())
            return 0;
        const int moved = collection::Tidy(OnPortal());
        Load();
        return moved;
    }

    std::vector<collection::Section> CollectionModel::Shelf(
        const ShelfFilter& filter, std::vector<collection::Figure>& shown, int* hidden) const
    {
        const collection::Game* game = Game();
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        std::string text = Trimmed(filter.text);
        std::vector<std::string> seated = OnPortal();
        shown.clear();
        if (hidden != nullptr)
            *hidden = 0;
        // A swapper is one card: a half the filters let through brings the other half with it.
        std::vector<char> passes(figures.size(), 0), hiddenStarter(figures.size(), 0);
        for (size_t i = 0; i < figures.size(); i++)
        {
            const collection::Figure& figure = figures[i];
            if (std::find(seated.begin(), seated.end(), figure.path) == seated.end() &&
                collection::UntouchedStarter(figure))
            {
                hiddenStarter[i] = 1;
                if (hidden != nullptr)
                    (*hidden)++; // the game made it on its own: not the player's (Manage > Tidy)
                continue;
            }
            if (filter.fitsGame && filter.game.empty() && Incompatible(figure))
                continue;
            const collection::Toy* toy = figure.toy;
            if (filter.seat >= 0)
            {
                if (game == nullptr || size_t(filter.seat) >= game->seats.size() ||
                    !SeatAccepts(game->seats[filter.seat], figure) ||
                    (toy != nullptr && !catalogue.Accepts(game->id, figure.type)))
                    continue;
            }
            if ((filter.element >= 0 && (toy == nullptr || int(toy->element) != filter.element)) ||
                (filter.category >= 0 && (toy == nullptr || int(toy->category) != filter.category)) ||
                (!filter.game.empty() && (toy == nullptr || !catalogue.Accepts(filter.game, figure.type))))
                continue;
            if (!text.empty() && !collection::SearchMatches(text, collection::CardOf(figures, i), gameId))
                continue;
            passes[i] = 1;
        }
        std::map<std::string, size_t> byFile;
        for (size_t i = 0; i < figures.size(); i++)
            if (!figures[i].partner.empty())
                byFile[figures[i].file] = i;
        for (size_t i = 0; i < figures.size(); i++)
        {
            bool partnerPasses = false;
            if (!figures[i].partner.empty())
                if (auto other = byFile.find(figures[i].partner); other != byFile.end())
                    partnerPasses = passes[other->second] != 0;
            if (!hiddenStarter[i] && (passes[i] || partnerPasses))
                shown.push_back(figures[i]);
        }
        // A neutral game keeps all known toys on the main shelf. Project only the chosen game's use dates into
        // that sorting view, so Recent still means this game's recent figures; the returned figures stay intact.
        std::vector<collection::Figure> sorting = shown;
        for (collection::Figure& figure : sorting)
            figure.uses = { { "", figure.LastUsedIn(gameId), 0 } };
        // Works in > All games puts no game first.
        const std::string first = !filter.game.empty() ? filter.game : filter.fitsGame ? gameId : std::string();
        return collection::Shelf(sorting, filter.sort, "", first);
    }

    std::vector<std::string> CollectionModel::OnPortal() const
    {
        std::vector<std::string> paths;
        for (const std::string& seat : seats)
            if (!seat.empty())
                paths.push_back(seat);
        return paths;
    }

    std::string Trimmed(std::string_view text)
    {
        size_t first = text.find_first_not_of(" \t"), last = text.find_last_not_of(" \t");
        return first == std::string_view::npos ? std::string() : std::string(text.substr(first, last - first + 1));
    }

    uint16_t GoldFromText(std::string_view text)
    {
        unsigned long gold = 0;
        for (char c : text)
        {
            if (c < '0' || c > '9')
                break;
            gold = std::min<unsigned long>(gold * 10 + unsigned(c - '0'), figures::MaxGold);
        }
        return uint16_t(gold);
    }

    bool SaveEditedStats(const std::string& path, const figures::FigureStats& base, const figures::FigureStats& edited,
        const std::string& nickname, std::string* error)
    {
        if (OnlineSessionRunning())
        {
            if (error)
                *error = Tf("During the session, change figures in the game ({} > Toy Box).", ui::Ctx().gameMenu);
            return false;
        }
        collection::Figure now;
        if (!collection::Read(path, now) || now.state == figures::AreaState::Damaged)
        {
            if (error != nullptr)
                *error = Tr("The figure can't be read. Reopen it before saving.");
            return false;
        }
        return collection::WriteStats(
            path, MergeEditedStats(now.stats, base, edited, figures::NicknameUtf8(base), nickname), error);
    }

    std::string UpgradeTextGame(
        const std::string& selected, uint16_t type, const std::function<bool(std::string_view game)>& installed)
    {
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        if (catalogue.Accepts(selected, type))
            return selected;
        const collection::Game* newest = nullptr;
        for (const collection::Game& game : catalogue.Games())
            if (catalogue.Accepts(game.id, type) && installed(game.id) &&
                (newest == nullptr || game.year > newest->year))
                newest = &game;
        return newest != nullptr ? newest->id : selected;
    }

    std::vector<std::vector<collection::UpgradePath>> UpgradeEditorGroups(const collection::UpgradeTable& table)
    {
        using collection::UpgradePath;
        const auto present = collection::UpgradeGroups(table);
        auto has = [&](UpgradePath path) { return std::find(present.begin(), present.end(), path) != present.end(); };
        std::vector<std::vector<UpgradePath>> rows;
        if (has(UpgradePath::Basic))
            rows.push_back({ UpgradePath::Basic });
        std::vector<UpgradePath> paths;
        for (UpgradePath path : { UpgradePath::First, UpgradePath::Second })
            if (has(path))
                paths.push_back(path);
        if (!paths.empty())
            rows.push_back(std::move(paths));
        for (UpgradePath path : { UpgradePath::SoulGem, UpgradePath::WowPow, UpgradePath::Shield, UpgradePath::Weapon })
            if (has(path))
                rows.push_back({ path });
        return rows;
    }

    std::vector<SheetUpgradeGroup> SheetUpgrades(const collection::UpgradeTable& table, uint16_t bits)
    {
        std::vector<SheetUpgradeGroup> groups;
        for (collection::UpgradePath path : collection::UpgradeGroups(table))
        {
            SheetUpgradeGroup group{ path, {} };
            for (size_t i = 0; i < table.upgrades.size(); i++)
                if (const collection::Upgrade& upgrade = table.upgrades[i];
                    upgrade.path == path && collection::UpgradeShown(table, bits, upgrade))
                    group.upgrades.push_back({ i, collection::UpgradeBought(table, bits, upgrade) });
            if (!group.upgrades.empty())
                groups.push_back(std::move(group));
        }
        return groups;
    }

    figures::FigureStats MergeEditedStats(const figures::FigureStats& now, const figures::FigureStats& base,
        const figures::FigureStats& edited, const std::string& baseNickname, const std::string& nickname)
    {
        figures::FigureStats stats = now;
        if (edited.experience != base.experience)
            stats.experience = edited.experience;
        if (edited.giantsExperience != base.giantsExperience)
            stats.giantsExperience = edited.giantsExperience;
        if (edited.swapForceExperience != base.swapForceExperience)
            stats.swapForceExperience = edited.swapForceExperience;
        // A hat given in the editor changes several slots at once (figures::SetHatFor): they go together.
        if (!figures::SameHats(edited, base))
        {
            stats.ssaHat = edited.ssaHat;
            stats.giantsHat = edited.giantsHat;
            stats.swapForceHat = edited.swapForceHat;
            stats.superChargersHat = edited.superChargersHat;
        }
        if (edited.gold != base.gold)
            stats.gold = edited.gold;
        if (edited.heroPoints != base.heroPoints)
            stats.heroPoints = edited.heroPoints;
        if (edited.heroicChallenges != base.heroicChallenges)
            stats.heroicChallenges = edited.heroicChallenges;
        if (edited.upgrades != base.upgrades)
            stats.upgrades = edited.upgrades;
        if (edited.wowPow != base.wowPow)
            stats.wowPow = edited.wowPow;
        if (edited.otherPathUpgrades != base.otherPathUpgrades)
            stats.otherPathUpgrades = edited.otherPathUpgrades;
        if (nickname != baseNickname)
            figures::SetNicknameUtf8(stats, nickname);
        return stats;
    }

    uint32_t HeroicChallengeBits(int count) { return count >= 32 ? 0xFFFFFFFFu : count <= 0 ? 0u : (1u << count) - 1; }

    bool HasHeroicChallenges(uint16_t type)
    {
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        for (const collection::Game& game : catalogue.Games())
            if (figures::HasHeroicChallenges(game.id) && catalogue.Accepts(game.id, type))
                return true;
        return false;
    }

    int AddSearchHit(const collection::Toy& toy, const std::string& search, const std::string& game)
    {
        // Blank figures: a toy to make has no level, so a level word finds none.
        collection::Figure top, bottom;
        top.toy = &toy;
        top.type = toy.type;
        if (toy.category == collection::Category::SwapTop)
            if ((bottom.toy = collection::Catalogue::Get().Find(collection::MatchingHalf(toy.type))) != nullptr)
            {
                bottom.type = bottom.toy->type;
                bottom.variantInfo = { bottom.toy->name, bottom.toy->edition };
            }
        const collection::Card card{ &top, bottom.toy != nullptr ? &bottom : nullptr };
        top.variantInfo = { toy.name, toy.edition };
        if (collection::SearchMatches(search, card, game))
            return 0;
        for (size_t i = 0; i < toy.variants.size(); i++)
        {
            const collection::Variant& variant = toy.variants[i];
            if (variant.kind == collection::VariantKind::Base)
                continue; // the plain toy again
            top.variant = variant.id;
            top.variantInfo = { variant.name, variant.kind };
            if (collection::SearchMatches(search, card, game))
                return int(i) + 1;
        }
        return -1;
    }
}
