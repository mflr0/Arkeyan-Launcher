#include "launcher/ui/launcher_app.h"
#include "launcher/atomic_file.h"
#include "launcher/online/room_code.h"
#include "launcher/online/room_inputs.h"
#include "launcher/report.h"
#include "launcher/updater.h"
#include "shared/collection/datadir.h"
#include "shared/collection/save_backup.h"
#include "shared/log_text.h"
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <fmt/format.h>
#include <stb_image_write.h>

namespace launcher_ui
{
    namespace online_page
    {
        std::filesystem::path Root() { return LauncherDataFolder() / "online"; }
        const char* InputError(online::InputError error)
        {
            switch (error)
            {
            case online::InputError::Picture: return Tr("Couldn't read your picture; choose it again in your profile.");
            case online::InputError::Figure:
                return Tr("Couldn't read a figure; choose your figures again in the room.");
            case online::InputError::Save:
                return Tr("Couldn't read your saves; check that their folder is accessible.");
            case online::InputError::SaveTooLarge: return Tr("Your saves exceed 64 MB; remove unused saves first.");
            case online::InputError::SaveTooManyFiles:
                return Tr("Your saves hold more than 256 files; remove unused saves first.");
            case online::InputError::None: return "";
            }
            return "";
        }
        const char* InputErrorName(online::InputError error)
        {
            switch (error)
            {
            case online::InputError::Picture: return "the profile's picture cannot be read";
            case online::InputError::Figure: return "a figure cannot be read";
            case online::InputError::Save: return "the saves cannot be read";
            case online::InputError::SaveTooLarge: return "the saves are over 64 MB";
            case online::InputError::SaveTooManyFiles: return "the saves are over 256 files";
            case online::InputError::None: break;
            }
            return "";
        }
    }

    RouterLease::~RouterLease()
    {
        {
            std::lock_guard lock(m_mutex);
            m_quit = true;
        }
        m_wake.notify_one();
        if (m_thread.joinable())
            m_thread.join();
    }
    void RouterLease::Open(uint16_t port, bool map)
    {
        {
            std::lock_guard lock(m_mutex);
            m_port = port;
            m_mapPort = map;
            m_active = true;
            m_pending = true;
            ++m_generation;
        }
        if (!m_thread.joinable())
            m_thread = std::thread(&RouterLease::Work, this);
        m_wake.notify_one();
    }
    void RouterLease::Close()
    {
        {
            std::lock_guard lock(m_mutex);
            if (!m_active)
                return;
            m_active = false;
            m_pending = false;
            ++m_generation;
            m_mapping = {};
        }
        m_wake.notify_one();
    }
    netplay::portmap::Mapping RouterLease::Get()
    {
        std::lock_guard lock(m_mutex);
        return m_mapping;
    }
    bool RouterLease::Pending()
    {
        std::lock_guard lock(m_mutex);
        return m_pending;
    }
    void RouterLease::Work()
    {
        using namespace std::chrono;
        std::unique_lock lock(m_mutex);
        uint64_t seen = 0;
        auto renew = steady_clock::time_point::max();
        netplay::portmap::Mapping mapping;
        netplay::portmap::Options options;
        options.alsoTcp = false;
        for (;;)
        {
            m_wake.wait_until(lock, renew, [&] { return m_quit || seen != m_generation; });
            const bool changed = seen != m_generation;
            const bool active = m_active, quit = m_quit;
            seen = m_generation;
            if (mapping.ok && (changed || quit))
            {
                lock.unlock();
                m_unmap(mapping, options);
                lock.lock();
                mapping = {};
            }
            if (quit)
                break;
            if (!active)
            {
                renew = steady_clock::time_point::max();
                continue;
            }
            options.port = m_port;
            const bool mapPort = m_mapPort;
            const uint64_t generation = seen; // pending since Open: a renewal keeps the code on screen
            lock.unlock();
            netplay::portmap::Mapping result;
            if (mapPort)
            {
                const auto asked = steady_clock::now();
                result = m_map(options);
                const double took = duration<double>(steady_clock::now() - asked).count();
                if (result.ok)
                    SDL_Log("[online] router: port %u opened with %s after %.1f s (%s port outside)",
                        unsigned(options.port), result.method.c_str(), took,
                        result.externalPort == options.port ? "the same" : "another");
                else
                    SDL_Log("[online] router: port %u not opened after %.1f s: %s", unsigned(options.port), took,
                        result.error.c_str());
            }
            lock.lock();
            if (result.ok || !mapping.ok)
                mapping = std::move(result);
            if (generation == m_generation && !m_quit)
            {
                m_mapping = mapping;
                m_pending = false;
            }
            renew = mapPort ? steady_clock::now() + m_renewal : steady_clock::time_point::max();
        }
    }

    const char* OnlineErrorText(online::Error error, online::Mismatch mismatch)
    {
        using online::Error;
        using online::Mismatch;
        if (error == Error::Mismatch)
        {
            switch (mismatch)
            {
            case Mismatch::Protocol: return Tr("Your rooms aren't compatible; update both launchers.");
            case Mismatch::Launcher: return Tr("Your launcher versions differ; update both launchers.");
            case Mismatch::Game: return Tr("You chose different games; choose the same game.");
            case Mismatch::Disc: return Tr("Your disc editions differ; use the same disc edition.");
            case Mismatch::GameVersion: return Tr("Your game versions differ; update both games.");
            case Mismatch::Platform: return Tr("Your systems differ; both players must allow cross-platform sessions.");
            case Mismatch::None: return Tr("Your games don't match; check both games and launchers.");
            }
        }
        switch (error)
        {
        case Error::None: return "";
        case Error::PortInUse: return Tr("This port is busy; choose another port.");
        case Error::CodeRequired:
            return Tr("An address alone can't open a room any more: ask your friend for the room code.");
        case Error::BadAddress: return Tr("This room code isn't valid; ask your friend to copy it again.");
        case Error::CannotConnect:
            return Tr("The host didn't answer; check the room code and ask them to open the room.");
        case Error::Timeout: return Tr("The other player stopped answering; check your connection and reconnect.");
        case Error::WrongCode: return Tr("This room code is wrong or old: ask your friend to copy it again.");
        case Error::RoomFull: return Tr("This room is full; ask the host to open another room.");
        case Error::Left: return Tr("The other player left; open or join a room again.");
        case Error::Broken: return Tr("The connection failed; open or join a room again.");
        case Error::Mismatch: break;
        }
        return "";
    }

    std::string OnlineEndText(std::string_view reason)
    {
        using online::Error;
        using online::Mismatch;
        if (reason.empty() || reason == "quit")
            return {};
        std::string text;
        if (reason == "timeout")
            text = OnlineErrorText(Error::Timeout, Mismatch::None);
        else if (reason == "transport")
            text = OnlineErrorText(Error::Broken, Mismatch::None);
        else if (reason == "password")
            text = OnlineErrorText(Error::WrongCode, Mismatch::None);
        else if (reason == "protocol")
            text = OnlineErrorText(Error::Mismatch, Mismatch::Protocol);
        else if (reason == "game")
            text = OnlineErrorText(Error::Mismatch, Mismatch::Game);
        else if (reason == "image")
            text = OnlineErrorText(Error::Mismatch, Mismatch::Disc);
        else if (reason == "runtime")
            text = OnlineErrorText(Error::Mismatch, Mismatch::GameVersion);
        else if (reason == "platform")
            text = OnlineErrorText(Error::Mismatch, Mismatch::Platform);
        else if (reason == "desync")
            text = Tr("The games lost sync; reopen the room and try again");
        else if (reason == "fps")
            text = Tr("Your frame rates differ; choose the same frame rate");
        else if (reason == "seats")
            text = Tr("The portal figures didn't match; choose your figures again in Collection");
        else
            text = Tr("The online session ended unexpectedly; reopen the room and try again");
        if (text.ends_with('.'))
            text.pop_back();
        return text;
    }

    std::string MaskedCode(std::string_view code)
    {
        std::string masked(code);
        for (char& c : masked)
            if (c != '-')
                c = '*';
        return masked;
    }

    Invite InviteFor(const netplay::portmap::Mapping& mapping, const online::stun::Result& seen, bool pending,
        bool automatic, std::span<const online::LocalAddress> localAddresses, uint16_t port,
        const online::RoomSecret& secret, const online::net::Endpoint& tunnel)
    {
        using Reach = Invite::Reach;
        using Network = online::LocalNetwork;
        Invite invite;
        std::vector<std::string> paths;
        const auto path = [&](std::string text) {
            if (std::find(paths.begin(), paths.end(), text) == paths.end())
                paths.push_back(std::move(text));
        };
        const auto add = [&](const online::net::Endpoint& endpoint) {
            if (endpoint.ip.empty() || !endpoint.port ||
                std::find(invite.endpoints.begin(), invite.endpoints.end(), endpoint) != invite.endpoints.end())
                return false;
            invite.endpoints.push_back(endpoint);
            return true;
        };
        uint32_t ip = 0;
        const bool opened =
            mapping.ok && netplay::portmap::ParseIpv4(mapping.externalIp, ip) && netplay::portmap::IsPublicIpv4(ip);
        const bool publicV4 = netplay::portmap::ParseIpv4(seen.v4.ip, ip) && netplay::portmap::IsPublicIpv4(ip);
        // An IPv6 tunnel's address (Teredo) stays in the code as a try, like a public address the router did not open,
        // without the promise: its relays make the game slow.
        const bool directV6 = !seen.v6.ip.empty() && !online::net::Ipv6Tunnel(seen.v6.ip);
        invite.reach = pending      ? Reach::Asking
                       : opened     ? Reach::Anywhere
                       : !automatic ? Reach::Manual
                       : directV6   ? Reach::Ipv6
                       : mapping.ok ? Reach::Shared
                                    : Reach::Refused;
        // The router's answer changes the code: none is shown before it, so a friend never gets a stale one.
        if (pending)
            return invite;
        if (opened)
            add({ mapping.externalIp, mapping.externalPort });
        else
        {
            if (publicV4)
                add({ seen.v4.ip, seen.v4.port ? seen.v4.port : port });
            if (!seen.v6.ip.empty())
                add({ seen.v6.ip, seen.v6.port ? seen.v6.port : port });
        }
        // A public address the router did not open stays in the code as a try, without promising it.
        const bool internet = invite.reach == Reach::Anywhere || invite.reach == Reach::Ipv6;
        const auto locals = online::SelectLocalAddresses(localAddresses);
        const bool extraTunnel =
            !tunnel.ip.empty() && tunnel.port &&
            std::find(invite.endpoints.begin(), invite.endpoints.end(), tunnel) == invite.endpoints.end() &&
            std::none_of(locals.begin(), locals.end(),
                [&](const auto& local) { return local.address == tunnel.ip && port == tunnel.port; });
        const size_t limit = extraTunnel ? 5 : 6;
        bool home = false;
        for (const auto& local : locals)
        {
            if (invite.endpoints.size() >= limit)
                break;
            if (!add({ local.address, port }))
                continue;
            switch (online::NetworkFor(local))
            {
            case Network::Home:
                if (!home) // a second home address (Ethernet and Wi-Fi) is the same path
                {
                    path(Tr("from your home"));
                    home = true;
                }
                break;
            case Network::Radmin: path(Tr("over Radmin VPN")); break;
            case Network::Hamachi: path(Tr("over Hamachi")); break;
            case Network::Tailscale: path(Tr("over Tailscale")); break;
            case Network::ZeroTier: path(Tr("over ZeroTier")); break;
            case Network::Virtual: path(Tr("over a virtual network")); break;
            }
        }
        if (add(tunnel) || internet)
        {
            const auto position = paths.begin() + (home ? 1 : 0);
            paths.insert(position, Tr("over the internet"));
        }
        invite.code = online::EncodeRoomCode(invite.endpoints, secret);
        if (!invite.endpoints.empty())
            invite.address = online::net::Address(invite.endpoints.front());
        std::string joined;
        for (size_t i = 0; i < paths.size(); ++i)
            joined = i == 0                  ? paths[i]
                     : i + 1 == paths.size() ? Tf("{} or {}", joined, paths[i])
                                             : Tf("{}, {}", joined, paths[i]);
        if (!joined.empty())
            invite.paths = Tf("Your friend can join {}.", joined);
        return invite;
    }

    namespace online_page
    {
        std::string SystemName(std::string_view platform)
        {
            if (platform.starts_with("macos"))
                return "macOS";
            if (platform.starts_with("windows"))
                return "Windows";
            if (platform.starts_with("linux"))
                return "Linux";
            return std::string(platform);
        }
        std::string GameTitle(const std::string& id)
        {
            const char* name = GameName(id, GameNameForm::Full);
            return name != nullptr ? name : id;
        }
    }

    OnlineHelp OnlineHelpFor(
        online::Error error, online::Mismatch mismatch, const online::Hello& mine, const online::Hello& theirs)
    {
        using online::Error;
        using online::Mismatch;
        using Action = OnlineHelp::Action;
        OnlineHelp help;
        auto version = [](const online::Hello& hello) {
            const GameInfo* game = FindGame(hello.gameId);
            return game != nullptr ? VersionLabel(*game, hello.gameVersion) : hello.gameVersion;
        };
        auto both = [&](const std::string& yours, const std::string& friends) {
            help.lines.push_back(Tf("You: {}", yours));
            help.lines.push_back(Tf("Your friend: {}", friends.empty() ? std::string("?") : friends));
        };
        if (error == Error::Mismatch)
        {
            switch (mismatch)
            {
            case Mismatch::Protocol:
            case Mismatch::Launcher:
                help.title = Tr("Your launchers aren't the same version");
                both(mine.launcherVersion, theirs.launcherVersion);
                help.lines.push_back(Tr("Both update the launcher in Settings, then try again."));
                help.action = Action::Launcher;
                break;
            case Mismatch::Game:
                help.title = Tr("You chose different games");
                both(online_page::GameTitle(mine.gameId), online_page::GameTitle(theirs.gameId));
                help.lines.push_back(Tr("Both choose the same game, then try again."));
                break;
            case Mismatch::Disc:
                help.title = Tr("Your discs aren't the same edition");
                help.lines.push_back(
                    Tr("Online play needs the same edition of the disc on both devices, for example both USA."));
                break;
            case Mismatch::GameVersion:
                help.title = Tr("Your game versions differ");
                both(version(mine), version(theirs));
                help.lines.push_back(
                    Tr("The one with the older version updates the game on its page, then you try again."));
                help.action = Action::Update;
                break;
            case Mismatch::Platform:
                help.title = Tr("You play on different systems");
                both(online_page::SystemName(mine.platform), online_page::SystemName(theirs.platform));
                help.lines.push_back(Tr("Playing between systems isn't tested yet. To try it, both turn on "
                                        "Cross-platform sessions in the game's Online tab."));
                help.action = Action::Settings;
                break;
            case Mismatch::None:
                help.title = Tr("Your games don't match");
                help.lines.push_back(Tr("Check that you both have the same game, disc and launcher."));
                break;
            }
            return help;
        }
        switch (error)
        {
        case Error::None: break;
        case Error::PortInUse:
            help.title = Tr("This port is already in use");
            help.lines.push_back(Tr("Another program uses it. Choose another port in the Online tab, for example "
                                    "47641, and send your friend the new room code."));
            help.action = Action::Settings;
            break;
        case Error::CodeRequired:
            help.title = Tr("A room code is needed");
            help.lines.push_back(Tr("An address alone can't open a room any more: ask your friend for the room code."));
            help.action = Action::Settings;
            break;
        case Error::BadAddress:
            help.title = Tr("This room code isn't right");
            help.lines.push_back(
                Tr("Copy the whole room code from your friend's room: letters and digits in groups of four."));
            help.action = Action::Settings;
            break;
        case Error::CannotConnect:
            help.title = Tr("Your friend's room didn't answer");
            help.lines.push_back(Tr("Check that your friend's room is open: they pressed HOST A ROOM."));
            help.lines.push_back(Tr("Their room code may have changed: ask them to copy it again."));
            help.lines.push_back(Tr("Not in the same home? Their router may block it: their room shows them how to "
                                    "fix it."));
            help.action = Action::Retry;
            break;
        case Error::Timeout:
            help.title = Tr("The connection was lost");
            help.lines.push_back(Tr("Your friend stopped answering. Check both internet connections, then try "
                                    "again."));
            help.action = Action::Retry;
            break;
        case Error::WrongCode:
            help.title = Tr("Wrong room code");
            help.lines.push_back(Tr("This room code is wrong or old: ask your friend to copy it again."));
            help.action = Action::Settings;
            break;
        case Error::RoomFull:
            help.title = Tr("This room is full");
            help.lines.push_back(Tr("Someone else is already in it: a room is for two players."));
            break;
        case Error::Left:
            help.title = Tr("Your friend left the room");
            help.lines.push_back(Tr("Open or join a room again to play."));
            help.action = Action::Retry;
            break;
        case Error::Broken:
            help.title = Tr("The connection failed");
            help.lines.push_back(Tr("Try again. If it keeps failing, both restart the launcher."));
            help.action = Action::Retry;
            break;
        case Error::Mismatch: break;
        }
        return help;
    }

    bool App::OpenOnline()
    {
        if (RoomOpen())
        {
            OpenRoomPage();
            return false;
        }
        if (!m_session.Running().empty() || m_s->installed.runtime.empty())
            return false;
        if (const char* blocked = PlayBlocked(*m_s, true))
        {
            Toast(blocked, ui::ToastKind::Error);
            return false;
        }
        RecoverOnline();
        if (m_online.recovering)
        {
            Toast(m_online.error.empty()
                      ? Tr("Couldn't restore the session's saves or figures; check the data folder and restart.")
                      : m_online.error,
                ui::ToastKind::Error);
            return false;
        }
        CloseOnline();
        m_online.fromGame = false;
        m_online.game = m_s->game.id;
        GoTo(Page::Online);
        return true;
    }

    void App::CloseOnline()
    {
        m_online.picker = false;
        m_online.lastState = online::State::Idle;
        m_online.hadRemote = m_online.wasRemoteReady = false;
        m_online.remoteName.clear();
        m_online.lobby.Leave();
        m_online.router.Close();
        m_online.game.clear();
        m_online.with.clear();
        if (!m_online.recovering)
            m_online.error.clear();
        m_online.launched = false;
        m_online.starting = m_online.closedGame = false;
        m_online.beginPending = false;
        m_online.rejoinUntil = m_online.rejoinAt = 0;
        m_online.preview.reset();
    }

    void App::CloseOnlineForDisc()
    {
        const auto state = m_online.lobby.Get().state;
        if (m_online.game == m_s->game.id && !m_online.launched &&
            (RoomOpen() || m_online.beginPending || state == online::State::Connecting ||
                state == online::State::Greeting))
        {
            CloseOnline();
            Toast(Tr("The room closed: choose your disc image again"), ui::ToastKind::Error);
        }
    }

    void App::RecoverOnline()
    {
        std::ifstream recovery(online_page::Root() / "destination.txt");
        std::string path;
        if (!std::getline(recovery, path) || path.empty())
            return;
        std::string game, peer, side;
        std::getline(recovery, game);
        std::getline(recovery, peer);
        std::getline(recovery, side);
        recovery.close();
        m_online.realSaves = datadir::FromText(path);
        // The session's game, or the same game on the real saves (a copy started outside the launcher): its saves come
        // back once it has quit.
        if (savebackup::GameRunning(online_page::Root() / "session" / "saves") ||
            savebackup::GameRunning(m_online.realSaves))
        {
            m_online.recovering = true;
            m_online.game = game;
            m_online.with = peer;
            return;
        }
        const auto endedFile = online_page::Root() / "session" / "saves" / "online-ended.txt";
        std::ifstream ended(endedFile);
        std::string line, reason;
        while (std::getline(ended, line))
            if (line.starts_with("reason="))
            {
                reason = line.substr(7);
                if (reason.ends_with('\r'))
                    reason.pop_back();
                break;
            }
        ended.close();
        // "Play together again" from the game's banner, or a game that stopped without saying why (a crash): the room
        // is set up again with the same code once the saves are back.
        const auto replayFile = online_page::Root() / "session" / "saves" / "online-replay.txt";
        std::error_code exists;
        const bool replay = std::filesystem::exists(replayFile, exists);
        const bool stopped = reason.empty() && !replay && !std::filesystem::exists(endedFile, exists);
        std::string error;
        const bool told = m_online.recovering && !m_online.error.empty(); // tried again each second
        if (!told)
            SDL_Log("[online] the session ended: %s%s",
                stopped          ? "the game said no reason (a crash, or killed)"
                : reason.empty() ? "no reason given"
                                 : logtext::HideAddresses(reason.substr(0, 40)).c_str(),
                replay ? "; both play together again" : "");
        if (!online::FinishSession(online_page::Root() / "session", m_online.realSaves, error))
        {
            if (!told)
                SDL_Log("[online] the session's saves or figures are not back: %s",
                    launcher_report::Anonymous(error, launcher_report::CurrentIdentity("")).c_str());
            m_online.recovering = true;
            m_online.error = Tr("Couldn't restore the session's saves or figures; check the data folder and restart.");
            return;
        }
        std::error_code ec;
        std::filesystem::remove(online_page::Root() / "destination.txt", ec);
        std::filesystem::remove(endedFile, ec);
        std::filesystem::remove(replayFile, ec);
        if (const std::string text = OnlineEndText(reason); !text.empty())
            Toast(text, ui::ToastKind::Error);
        m_online.recovering = false;
        m_online.error.clear();
        if ((replay || stopped) && !game.empty())
        {
            SDL_Log("[online] %s: setting the room up again with the same code",
                replay ? "play together again" : "the game stopped during the session");
            PlayTogetherAgain(game, replay, side);
            return;
        }
        if (!m_online.launched && m_session.Running().empty())
        {
            m_online.with.clear();
            m_online.game.clear();
        }
    }

    // The same room again after a session that stopped: the host reopens it with the last code at once; the guest
    // joins with the code it has, again every 3 seconds for 2 minutes, while the host's launcher sets it up. A crash
    // (`automatic` false) waits for the player's "Play together again" on the room's help card.
    void App::PlayTogetherAgain(const std::string& game, bool automatic, const std::string& side)
    {
        auto& room = m_online;
        room.game.clear();
        if (const auto* info = FindGame(game))
            SelectGame(*info);
        LoadOnlineFields();
        const auto settings = online::ReadGameOnline(m_config, game);
        // The side this player was on: a room opened from the game's menu leaves "How PLAY starts the game" alone.
        room.mode = side == "host" ? online::Mode::Host : side == "join" ? online::Mode::Join : settings.mode;
        room.rejoinUntil = room.mode == online::Mode::Join ? SDL_GetTicks() + 120000 : 0;
        // At startup (a launcher reopened after the session) the window and its focus are not there yet.
        if (ImGui::GetCurrentContext())
            GoTo(Page::Online);
        else
            m_page = Page::Online;
        room.game = game;
        room.beginPending = automatic;
        if (!automatic)
            room.error = Tr("Your game stopped during the session. Play together again from where you saved.");
        room.fromGame = m_unseen;
        if (m_unseen)
            BackToGame();
    }

    void App::PollOnline()
    {
        if (m_online.preview)
            return;
        // Recovery can run before the selected disc has been verified at startup.
        if (m_online.beginPending && m_s->game.id == m_online.game && m_s->disc == DiscState::Ready &&
            (m_online.fromGame ? RoomInGame() : m_session.Running().empty()))
        {
            m_online.beginPending = false;
            LoadOnlineFields();
            if (m_online.mode == online::Mode::Join)
                m_online.rejoinUntil = SDL_GetTicks() + 120000;
            BeginRoom();
        }
        if (m_online.recovering && SDL_GetTicks() >= m_online.refreshAt)
        {
            m_online.refreshAt = SDL_GetTicks() + 1000;
            RecoverOnline();
        }
        m_online.lobby.Poll();
        const auto& status = m_online.lobby.Get();
        if (status.host && (status.state == online::State::Waiting || status.state == online::State::Greeting ||
                               status.state == online::State::InRoom))
        {
            if (SDL_GetTicks() >= m_online.addressesAt)
            {
                const std::string preferred =
                    m_online.localAddresses.empty() ? "" : m_online.localAddresses.front().address;
                m_online.localAddresses = online::SelectLocalAddresses(online::LocalAddresses(), preferred);
                m_online.addressesAt = SDL_GetTicks() + 5000;
            }
            const uint16_t port = status.localPort;
            m_online.lobby.ResolveTunnel(m_online.otherAddress, port);
            const auto invite =
                InviteFor(m_online.router.Get(), status.mapped, m_online.router.Pending(), m_online.activeAutomatic,
                    m_online.localAddresses, port, m_online.lobby.Secret(), m_online.lobby.Tunnel());
            if (!invite.code.empty() && invite.code != m_online.lastCode)
            {
                if (!m_online.lastCode.empty())
                    RoomToast(Tr("The room code changed: copy it again."));
                SDL_Log("[online] room code %s after %.1f s: %zu addresses in it",
                    m_online.lastCode.empty() ? "ready" : "changed", double(SDL_GetTicks() - m_online.begunAt) / 1000.0,
                    invite.endpoints.size());
                m_online.lastCode = invite.code;
                m_online.reach = invite.reach;
                m_online.lobby.Published(invite.code);
            }
        }

        if (m_online.rejoinUntil != 0)
        {
            const uint64_t now = SDL_GetTicks();
            if (status.state == online::State::InRoom || now >= m_online.rejoinUntil)
                m_online.rejoinUntil = 0;
            else if (status.state == online::State::Ended && status.error == online::Error::CannotConnect &&
                     now >= m_online.rejoinAt)
            {
                m_online.rejoinAt = now + 3000;
                SDL_Log("[online] the host's room does not answer yet: trying again");
                BeginRoom();
            }
        }
        if (m_page != Page::Online || RoomInGame())
        {
            if (status.state == online::State::InRoom && status.haveRemote && !m_online.hadRemote)
                RoomToast(Tf("{} joined the room", status.remote.pseudo), ui::ToastKind::Success);
            if (status.state == online::State::InRoom && status.haveRemote && status.remoteReady &&
                !m_online.wasRemoteReady)
                RoomToast(Tf("{} is ready", status.remote.pseudo), ui::ToastKind::Success);
            if (!status.haveRemote && m_online.hadRemote && status.state != online::State::Ended)
                RoomToast(Tf("{} left the room", m_online.remoteName));
            if (status.state == online::State::Started && m_online.lastState != online::State::Started)
                RoomToast(Tr("The host started the session"));
        }
        m_online.hadRemote = status.haveRemote;
        m_online.wasRemoteReady = status.haveRemote && status.remoteReady;
        if (status.haveRemote)
            m_online.remoteName = status.remote.pseudo;
        if (status.state != m_online.lastState)
        {
            if (status.state == online::State::Ended && m_page != Page::Online && status.error != online::Error::None)
                Toast(OnlineHelpFor(status.error, status.mismatch, m_online.inputs.hello, status.remoteHello).title,
                    ui::ToastKind::Error);
            m_online.lastState = status.state;
            if (m_page == Page::Online)
                RequestFocus(FocusTo::Page);
        }
        if (status.state == online::State::Ended)
            m_online.router.Close();
        const bool running = !m_session.Running().empty();
        if (m_online.starting && !running)
        {
            m_online.starting = false;
            SendLastSave();
            if (!m_online.lobby.StartGame())
            {
                SDL_Log("[online] the session did not start: the other player is not ready any more, or left");
                BackToGame();
            }
        }
        if (status.state == online::State::Started && !m_online.launched)
        {
            ResolveRoomLeave(false);
            m_online.picker = false;
            if (!running)
                LaunchOnline();
            else if (!m_session.Stopping())
                m_session.Stop(SDL_GetTicks()); // the guest's own game, before the session's
        }
        // The friend left or was lost while the game closed: no session to start.
        else if (m_online.closedGame && !running && status.state != online::State::InRoom &&
                 status.state != online::State::Started)
            BackToGame();
        // Out of sight, the launcher ends with the session it started, unless the game comes back with the room.
        if (m_online.sessionOver && !running && (!m_online.recovering || !m_online.error.empty()))
        {
            m_online.sessionOver = false;
            if (m_unseen && !m_autoPlay)
            {
                if (m_online.recovering)
                    NotePlayRefused(playexit::Other);
                m_running = false;
            }
        }
        if (m_online.launched || m_online.starting || m_online.game.empty() || SDL_GetTicks() < m_online.refreshAt)
            return;
        m_online.refreshAt = SDL_GetTicks() + 1000;
        if (status.state != online::State::Waiting && status.state != online::State::InRoom)
            return;
        const auto* game = collection::Catalogue::Get().FindGame(m_online.game);
        if (!game)
            return;
        auto inputs = online::ReadRoomInputs(m_config, m_profiles.Active(), *game, m_online.inputs.hello.xexSha256,
            status.host, SessionFile(*game), m_online.realSaves, false);
        if (running) // its pace, read from its log, changes all the time: not news for the room
        {
            inputs.player.fps = m_online.inputs.player.fps;
            inputs.player.gpuBound = m_online.inputs.player.gpuBound;
        }
        if (inputs.error != online::InputError::None)
        {
            m_online.error = online_page::InputError(inputs.error);
            m_online.lobby.SetReady(false);
            return;
        }
        m_online.error.clear();
        if (online::Encode(inputs.player) != online::Encode(m_online.inputs.player) &&
            m_online.lobby.UpdatePlayer(inputs.player))
        {
            m_online.inputs.player = inputs.player;
            m_online.inputs.localFigureFiles = std::move(inputs.localFigureFiles);
        }
    }

    void App::LaunchOnline()
    {
        auto& room = m_online;
        const auto status = room.lobby.Get();
        room.launched = true;
        const bool closedGame = room.closedGame;
        GameSlot* slot = nullptr;
        for (auto& each : m_slots)
            if (each->game.id == room.game)
                slot = each.get();
        const auto* game = collection::Catalogue::Get().FindGame(room.game);
        if (!slot || !game)
        {
            CloseOnline();
            return;
        }
        GameLaunch launch = PrepareGameLaunch(slot->game, m_config, GameSettingsPath(), slot->installed.runtime);
        launch.kit = slot->installed.kitVersion;
        if (GameSettingsPath() != m_configPath)
        {
            launch.variables.emplace_back("ARKEYAN_SETTINGS", GameSettingsPath());
            m_gameSettingsGiven = m_config;
        }
        online::SessionPlan plan;
        plan.host = status.host;
        plan.hostAddress = status.endpoint.ip;
        plan.localPort = status.localPort;
        plan.peerEndpoint = online::net::Address(status.endpoint);
        plan.start = status.start;
        if (!status.host)
            plan.start.port = status.endpoint.port;
        plan.hostPlayer = status.host ? room.inputs.player : status.remote;
        plan.guestPlayer = status.host ? status.remote : room.inputs.player;
        plan.settings = status.host ? room.inputs.settings : status.settings;
        plan.save = status.host ? room.inputs.save : status.save;
        plan.localFigureFiles = room.inputs.localFigureFiles;
        plan.crossPlatform = room.inputs.hello.crossPlatform;
        plan.room = status.mark + " " + status.path + (status.host && room.router.Get().ok ? "+router" : "");
        std::string error;
        // A PC whose GPU holds this game under 28 FPS starts the session one scale lower; its settings stay as they are.
        const online::PerfHint pace{ room.inputs.player.fps, room.inputs.player.gpuBound };
        const int scale = online::SessionScale(
            pace, ResolutionScaleOf(SettingGet(m_config, GameVideoSection(room.game), "resolution_scale")));
        if (scale > 0)
        {
            launch.variables.emplace_back("ARKEYAN_RESOLUTION_SCALE", std::to_string(scale));
            std::erase_if(launch.arguments, [](const std::string& each) { return each.starts_with("--scale="); });
            SDL_Log("[online] this PC's GPU held the game at %u FPS: the session starts at scale %d",
                unsigned(pace.fps), scale);
        }
        if (launch.runtime.empty() ||
            !launcher_files::WriteAtomic(online_page::Root() / "destination.txt",
                datadir::Text(room.realSaves) + "\n" + room.game + "\n" + status.remote.pseudo + "\n" +
                    (status.host ? "host" : "join") + "\n") ||
            !online::PrepareSession(*game, plan, online_page::Root() / "session", launch, error) ||
            (m_portalToys.Stop("online game started"), !m_session.Start(room.game, launch, slot->discPath, error)))
        {
            SDL_Log("[online] the game did not start: %s",
                launch.runtime.empty() ? "it is not installed"
                : error.empty() ? "the session's files cannot be written"
                                : launcher_report::Anonymous(error, launcher_report::CurrentIdentity("")).c_str());
            RecoverOnline();
            CloseOnline();
            room.error = Tr("Couldn't start the online game; check your game installation and try again.");
            Toast(room.error, ui::ToastKind::Error);
            if (closedGame)
                BackToGame();
            return;
        }
        SDL_Log("[online] the game started after %.1f s, room %s; what follows is in its own log",
            double(SDL_GetTicks() - room.begunAt) / 1000.0, status.mark.c_str());
        room.with = status.remote.pseudo;
        room.closedGame = false;
        m_sessionIso = slot->discPath;
        m_sessionStart = SDL_GetTicks();
        RememberProfileGame(room.game);
        StopDiscChecks();
        m_music.Update({}, !GameMusicOn(), GameMusicVolume(m_config));
        m_s = slot;
        GoTo(Page::Play);
    }

    void App::LoadOnlineFields()
    {
        auto& room = m_online;
        if (room.fieldsFor == m_s->game.id)
            return;
        room.fieldsFor = m_s->game.id;
        const auto settings = online::ReadGameOnline(m_config, m_s->game.id);
        fmt::format_to_n(room.port, sizeof room.port - 1, "{}", settings.port).out[0] = '\0';
        fmt::format_to_n(room.address, sizeof room.address - 1, "{}", settings.address).out[0] = '\0';
        room.automatic = settings.automatic;
        room.crossPlatform = settings.crossPlatform;
        room.showAddress = false;
    }

    void App::SaveOnlineFields()
    {
        auto& room = m_online;
        auto settings = online::ReadGameOnline(m_config, m_s->game.id);
        const unsigned long port = std::strtoul(room.port, nullptr, 10);
        if (port >= 1 && port <= 65535)
            settings.port = uint16_t(port);
        settings.automatic = room.automatic;
        settings.address = room.address;
        settings.crossPlatform = room.crossPlatform;
        online::WriteGameOnline(m_config, m_s->game.id, settings);
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
    }

    void App::DrawOnlineMode(const char* id, float width)
    {
        auto settings = online::ReadGameOnline(m_config, m_s->game.id);
        const char* modes[] = { Tr("Solo"), Tr("Host"), Tr("Join") };
        int mode = int(settings.mode);
        if (!ui::Segmented(id, modes, &mode, width))
            return;
        settings.mode = online::Mode(mode);
        online::WriteGameOnline(m_config, m_s->game.id, settings);
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
    }

    void App::DrawOnlineMenu(const char* id)
    {
        ImGui::SetNextWindowSize(ImVec2(OnlineMenuWidth, 0));
        if (!ui::BeginMenu(id))
            return;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ui::space::S, ui::space::S));
        ImGui::Indent(ui::space::XS);
        const float width = ImGui::GetContentRegionAvail().x - ui::space::XS;
        ui::Text(ui::TextStyle::Caption, Tr("Play with a friend over the internet, each on your own device."),
            ui::color::InkSoft, width);
        ui::Text(ui::TextStyle::Body, Tr("How PLAY starts the game"), ui::color::Ink, width);
        DrawOnlineMode("##onlinemenumodes", width);
        if (online::ReadGameOnline(m_config, m_s->game.id).mode == online::Mode::Join)
        {
            LoadOnlineFields();
            ui::Text(ui::TextStyle::Body, Tr("Room code"), ui::color::Ink, width);
            if (DrawRoomCodeField(width, true))
                SaveOnlineFields();
        }
        ImGui::Dummy(ImVec2(0, 0)); // the spacing above the tab's row
        ImGui::Unindent(ui::space::XS);
        ImGui::PopStyleVar();
        if (ui::MenuItem(Tr("Open the Online tab"), { .icon = ui::Icon::Gear }))
            OpenOnlineTab();
        ui::EndMenu();
    }

    bool App::DrawRoomCodeField(float width, bool onMenu)
    {
        auto& room = m_online;
        const char* show = room.showAddress ? Tr("Hide") : Tr("Show");
        // A menu's fill is the Secondary button's own: the darker over-art paint keeps the buttons visible there.
        const ui::ButtonOptions options = { .overArt = onMenu };
        const float buttons = ui::ButtonWidth(Tr("Paste"), options) + ui::space::S + ui::ButtonWidth(show, options);
        const bool beside = width - buttons - ui::space::S >= 200; // else the buttons go under the field, at the right
        bool changed = ui::TextField("##onlineaddress", room.address, sizeof room.address,
            { .hint = "XXXX-XXXX-XXXX-XXXX-XXXX-XXXX-XXXX-XXXX-XXXX-XXXX",
                .width = beside ? width - buttons - ui::space::S : width,
                .flags = room.showAddress ? 0 : ImGuiInputTextFlags_Password });
        if (beside)
            ImGui::SameLine(0, ui::space::S);
        else
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, width - buttons));
        if (ui::Button(Tr("Paste"), options))
        {
            char* text = SDL_GetClipboardText();
            if (text != nullptr)
                PasteRoomCode(text);
            SDL_free(text);
        }
        ImGui::SameLine(0, ui::space::S);
        if (ui::Button(show, options))
            room.showAddress = !room.showAddress;
        return changed;
    }

    bool App::PasteRoomCode(std::string_view text)
    {
        const size_t first = text.find_first_not_of(" \t\r\n");
        if (first == std::string_view::npos)
            return false;
        const std::string_view code = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
        fmt::format_to_n(m_online.address, sizeof m_online.address - 1, "{}", code).out[0] = '\0';
        SaveOnlineFields();
        return true;
    }

    void App::OpenOnlineTab()
    {
        m_gameTab = GameTab::Online;
        GoTo(Page::GameSettings);
    }

    void App::DrawGameOnline()
    {
        using online::Mode;
        auto& room = m_online;
        LoadOnlineFields();
        ui::SectionHeader(Tr("Online"), Tr("Play with a friend over the internet, each on your own device."), false);
        if (ui::BeginSettings("##onlinemode"))
        {
            ui::SettingRow(Tr("How PLAY starts the game"));
            DrawOnlineMode("##onlinemodes");
            ui::EndSettings();
        }
        auto settings = online::ReadGameOnline(m_config, m_s->game.id);

        const float width = ImGui::GetContentRegionAvail().x;
        if (settings.mode == Mode::Solo)
        {
            ui::Text(ui::TextStyle::Body,
                Tr("You play on this device. To play with a friend over the internet, choose Host to open a room "
                   "for them, or Join to enter theirs."),
                ui::color::InkSoft, width);
        }
        else
        {
            ui::SectionHeader(Tr("How it works"));
            if (settings.mode == Mode::Host)
            {
                ui::GuideStep(1, Tr("Press HOST A ROOM"), Tr("On the game's page, in place of PLAY."), width);
                ui::GuideStep(2, Tr("Invite your friend"),
                    Tr("In the room, copy your room code and send it to them by message."), width);
                ui::GuideStep(3, Tr("Your friend joins"),
                    Tr("They choose Join in this tab, paste your room code, then press JOIN A ROOM."), width);
                ui::GuideStep(4, Tr("Get ready and start"),
                    Tr("You both choose your figures and press I'm ready. Then you press Start."), width);
            }
            else
            {
                ui::GuideStep(
                    1, Tr("Get the room code"), Tr("Your friend opens a room and sends you its code."), width);
                ui::GuideStep(2, Tr("Paste it below"), Tr("Paste the whole code in Room code."), width);
                ui::GuideStep(3, Tr("Press JOIN A ROOM"), Tr("On the game's page, in place of PLAY."), width);
                ui::GuideStep(4, Tr("Get ready"),
                    Tr("Choose your figures and press I'm ready. Your friend starts the game."), width);
            }
            ui::Text(ui::TextStyle::Caption,
                Tr("You both need this game with the same disc edition, and the same launcher version."),
                ui::color::InkSoft, width);

            ui::SectionHeader(settings.mode == Mode::Host ? Tr("Your room") : Tr("Your friend's room"));
            bool changed = false;
            if (ui::BeginSettings("##onlinefields"))
            {
                if (settings.mode == Mode::Host)
                {
                    ui::SettingRow(Tr("Open my router automatically"),
                        Tr("Lets friends outside your home in. Most routers allow it."));
                    changed |= ui::Toggle("##onlineautomatic", &room.automatic);
                }
                else
                {
                    ui::SettingRow(Tr("Room code"), Tr("The whole code your friend sent you."));
                    changed |= DrawRoomCodeField(ImGui::GetContentRegionAvail().x);
                }
                ui::SettingRow(Tr("Cross-platform sessions"),
                    Tr("Play with a friend on another system. Not tested yet: both must turn it on."));
                changed |= ui::Toggle("##onlinecrossplatform", &room.crossPlatform);
                ui::EndSettings();
            }
            if (changed)
                SaveOnlineFields();

            ui::ButtonOptions details;
            details.kind = ui::ButtonKind::Ghost;
            details.trailing = room.showDetails ? ui::Icon::ChevronUp : ui::Icon::ChevronDown;
            if (ui::Button(Tr("Details for your router"), details))
                room.showDetails = !room.showDetails;
            if (room.showDetails)
            {
                if (settings.mode == Mode::Host && ui::BeginSettings("##onlineport"))
                {
                    ui::SettingRow(Tr("Port"), Tr("Change it only if another program uses it."));
                    if (ui::TextField("##onlineportfield", room.port, sizeof room.port,
                            { .flags = ImGuiInputTextFlags_CharsDecimal }))
                        SaveOnlineFields();
                    ui::EndSettings();
                }
                const unsigned long port = std::strtoul(room.port, nullptr, 10);
                const std::vector<std::string> lines =
                    settings.mode == Mode::Host
                        ? std::vector<std::string>{ Tf("The room uses port {}, for UDP.", port),
                              Tr("Open my router automatically asks your router with UPnP or NAT-PMP."),
                              Tf("If your router refuses, open (forward) port {} for UDP to this device in "
                                 "your router's settings.",
                                  port),
                              Tr("A shared virtual network is added to your room code automatically."),
                              Tr("The room code holds your addresses. Share it only with your friend.") }
                        : std::vector<std::string>{
                              Tr("One room code works at home, over the internet or on your shared virtual network."),
                              Tr("For a virtual network, both of you must join the same one.")
                          };
                for (const auto& line : lines)
                    ui::Text(ui::TextStyle::Body, line.c_str(), ui::color::InkSoft, width);
            }
        }
    }

    bool App::RoomOpen() const
    {
        const auto state = m_online.preview ? m_online.preview->state : m_online.lobby.Get().state;
        return !m_online.launched && !m_online.game.empty() &&
               (m_online.beginPending || state == online::State::Waiting || state == online::State::Connecting ||
                   state == online::State::Greeting || state == online::State::InRoom ||
                   state == online::State::Started);
    }

    bool RoomSeatAllowed(const collection::Seat& seat, bool host)
    {
        // Each computer supplies its first player; the session assigns the guest to player two.
        return seat.player == 1 || (host && seat.player == 0);
    }

    const char* ConnectionText(const online::Status& status)
    {
        const double measured = status.testRttMs >= 0 ? status.testRttMs : status.rttMs;
        const int verdict = online::ConnectionVerdict(measured, status.testJitterMs);
        return verdict == 0   ? Tr("Perfect")
               : verdict == 1 ? Tr("Playable")
               : verdict == 2 ? Tr("Slow")
                              : Tr("Very slow");
    }

    const char* ReachText(Invite::Reach reach)
    {
        using Reach = Invite::Reach;
        switch (reach)
        {
        case Reach::Ipv6:
            return Tr("Your router didn't open, so this code uses IPv6. It works if your friend's internet has IPv6 "
                      "too.");
        case Reach::Shared:
            return Tr("Your internet provider shares your address with other homes, so a friend elsewhere can't reach "
                      "you this way.");
        case Reach::Refused:
            return Tr("Your router didn't let your friend in by itself, so a friend elsewhere can't join over the "
                      "internet yet.");
        case Reach::Manual:
            return Tr("Your router isn't opened automatically: to join over the internet, a friend elsewhere needs "
                      "the "
                      "port opened.");
        case Reach::Asking:
        case Reach::Anywhere: break;
        }
        return "";
    }

    std::string RoomStatusText(const online::Status& status)
    {
        using online::State;
        if (status.state == State::Started)
            return Tr("Starting the session...");
        if (status.state == State::Connecting || status.state == State::Greeting)
            return Tr("Connecting...");
        if (!status.haveRemote)
            return Tr("Waiting for a friend");
        if (status.localReady && status.remoteReady)
            return Tr("Both players are ready");
        return status.remoteReady ? Tf("{} is ready", status.remote.pseudo)
                                  : Tf("{} is here, not ready yet", status.remote.pseudo);
    }

    void App::OpenRoomPage()
    {
        if (const auto* game = FindGame(m_online.game))
            SelectGame(*game);
        GoTo(Page::Online);
    }

    bool App::ConfirmRoomLeave(std::function<void()> action)
    {
        if (m_online.askOpen) // the game comes back with its room
            return false;
        if (!RoomOpen())
            return false;
        if (!m_afterRoomLeave)
            m_afterRoomLeave = std::move(action);
        m_online.picker = false;
        return true;
    }

    void App::ResolveRoomLeave(bool leave)
    {
        auto action = std::move(m_afterRoomLeave);
        m_afterRoomLeave = {};
        if (leave && action)
        {
            CloseOnline();
            action();
        }
    }

    void App::RequestQuit()
    {
        const auto& status = m_online.preview ? *m_online.preview : m_online.lobby.Get();
        if (RoomOpen() && status.haveRemote && ConfirmRoomLeave([this] { RequestQuit(); }))
            return;
        if (AnyInstalling() || !WorkingSlots().empty())
            m_quitPrompt = true;
        else
        {
            if (RoomOpen())
                CloseOnline();
            m_running = false;
        }
    }

    void App::DrawRoomLeave()
    {
        if (!m_afterRoomLeave)
            return;
        const auto& status = m_online.preview ? *m_online.preview : m_online.lobby.Get();
        bool open = true;
        const auto result = ui::ConfirmDialog("##leaveroom", Tr("Leave the room?"),
            status.haveRemote ? Tr("Your friend will be disconnected.") : Tr("Your room will close."), Tr("Leave"),
            Tr("Stay"), &open, ui::ModalKind::Danger);
        if (result == ui::ModalResult::Confirm)
            ResolveRoomLeave(true);
        else if (!open)
            ResolveRoomLeave(false);
    }

    void App::OpenRoomPicker()
    {
        if (!RoomOpen())
            return;
        m_roomFigures.gameId = m_online.game;
        // A profile switch sets it with SDL_setenv_unsafe, which on Windows changes the Win32 environment that getenv
        // does not read: read it the same way.
        const char* folder =
            arkeyanenv::Get("ARKEYAN_COLLECTION", [](const char* name) { return SDL_getenv_unsafe(name); });
        m_roomFigures.sourceFolder = folder && *folder ? folder : collection::Folder();
        m_roomFigures.Load();
        if (!m_online.preview)
            m_online.lobby.SetReady(false);
        m_online.picker = true;
    }

    bool App::SetRoomSeat(size_t seat, const std::string& path)
    {
        const auto& status = m_online.preview ? *m_online.preview : m_online.lobby.Get();
        const auto* game = m_roomFigures.Game();
        if (!RoomOpen() || status.state == online::State::Started || !game || game->id != m_online.game ||
            seat >= game->seats.size() || !RoomSeatAllowed(game->seats[seat], status.host))
            return false;
        // Collection may have changed the other seats while this picker was open.
        m_roomFigures.Load();
        if (!m_roomFigures.SetSeat(seat, path))
            return false;
        if (!m_online.preview)
            m_online.lobby.SetReady(false);
        m_online.refreshAt = 0;
        return true;
    }

    void App::DrawRoomPicker()
    {
        if (!m_online.picker)
            return;
        if (!RoomOpen())
        {
            m_online.picker = false;
            return;
        }
        const auto& status = m_online.preview ? *m_online.preview : m_online.lobby.Get();
        const auto* game = m_roomFigures.Game();
        bool add = false;
        std::optional<std::pair<size_t, std::string>> change;
        if (game && ui::BeginModal("##roomfigures", Tr("Choose figures"), &m_online.picker, ui::ModalSize::Medium))
        {
            m_roomFigures.Poll(SDL_GetTicks());
            const float body = OverlayBody(
                ui::height::Large + ui::height::Normal + ui::space::XL, ui::height::Large, ui::height::Large * 5);
            ui::BeginRoomyChild("##roomseats", ImVec2(0, body), ImGuiChildFlags_NavFlattened);
            // The pictures as the game's Collection draws them (its slot's page and textures).
            const GameInfo* roomGame = FindGame(m_online.game);
            CollectionPage* pictures = roomGame != nullptr ? SlotFor(*roomGame).collection.get() : nullptr;
            bool any = false;
            for (const auto& figure : m_roomFigures.figures)
                if (!m_roomFigures.Incompatible(figure))
                    for (const auto& seat : game->seats)
                        any |= RoomSeatAllowed(seat, status.host) && SeatAccepts(seat, figure);
            if (!any)
            {
                ui::Text(ui::TextStyle::Body, Tr("No figures for this game in your collection."), ui::color::InkSoft);
                add = ui::Button(Tr("Add a figure"), { .kind = ui::ButtonKind::Primary });
            }
            else
                for (size_t seat = 0; seat < game->seats.size(); ++seat)
                {
                    if (!RoomSeatAllowed(game->seats[seat], status.host))
                        continue;
                    ImGui::PushID(int(seat));
                    const std::string label =
                        game->seats[seat].player == 1 && !status.host ? Tr("Player 2") : SeatTagText(game->seats[seat]);
                    ui::SectionHeader(label.c_str(), nullptr, seat != 0);
                    // Each figure in its medallion, as on the game page's portal card; the empty seat's + first.
                    collection::Card shown;
                    ui::ListRowOptions row;
                    row.imageWidth = ui::height::Normal;
                    row.image = [&](ImDrawList* draw, ImVec2 at, ImVec2 box) {
                        const float side = std::min(box.x, box.y);
                        if (pictures != nullptr)
                            pictures->DrawMedallion(draw, shown, ImVec2(at.x, at.y + (box.y - side) / 2), side);
                    };
                    row.selected = m_roomFigures.seats[seat].empty();
                    if (ui::ListRow(Tr("Empty"), row))
                        change = { seat, {} };
                    for (size_t i = 0; i < m_roomFigures.figures.size(); ++i)
                    {
                        const auto& figure = m_roomFigures.figures[i];
                        if (m_roomFigures.Incompatible(figure) || !SeatAccepts(game->seats[seat], figure) ||
                            figure.IsSwapBottom())
                            continue;
                        ImGui::PushID(figure.path.c_str());
                        // A swapper whole, as Collection's shelf shows it: both halves' name and picture.
                        shown = collection::CardOf(m_roomFigures.figures, i);
                        const std::string name = collection::CardName(shown);
                        row.selected = m_roomFigures.seats[seat] == figure.path;
                        row.disabled = figure.lock.Busy();
                        if (ui::ListRow(name.c_str(), row))
                            change = { seat, figure.path };
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                }
            ui::EndRoomyChild();
            ui::ModalActions(&m_online.picker, nullptr, Tr("Close"));
            ui::EndModal();
        }
        if (change && !SetRoomSeat(change->first, change->second))
            Toast(Tr("Couldn't change the portal figures. Try again."), ui::ToastKind::Error);
        if (add)
        {
            m_online.picker = false;
            OpenRoomPage();
            GoTo(Page::Collection);
            m_s->collection->OpenAdd();
        }
    }

    // ---- The room in the running game's menu (F3 > Online): shared/room_link.h -----------------------------------------

    bool App::RoomInGame() const { return m_online.link.Connected() && m_session.Running() == m_s->game.id; }

    void App::RoomToast(const std::string& text, ui::ToastKind kind)
    {
        Toast(text, kind);
        m_online.link.Toast(text);
    }

    void App::PollRoomLink()
    {
        auto& room = m_online;
        const uint64_t now = SDL_GetTicks();
        bool asked = false;
        for (const toyboxlink::Message& message : room.link.Poll(now))
        {
            RunRoomAction(message);
            asked = true;
        }
        if (!room.link.Connected())
            return;
        if (std::exchange(room.askOpen, false))
            room.link.AskOpen();
        if (!asked && now < room.saidAt)
            return;
        room.saidAt = now + 250;
        room.link.Say(RoomForGame());
    }

    void App::RunRoomAction(const toyboxlink::Message& message)
    {
        auto& room = m_online;
        const GameInfo* game = FindGame(m_session.Running());
        if (game == nullptr || m_session.Stopping() || room.launched || room.starting)
            return;
        const std::string& verb = message.verb;
        const bool on = !message.fields.empty() && message.fields[0] == "1";
        if (verb == "ready")
            return room.lobby.SetReady(on);
        if (verb == "start")
            return StartRoom();
        if (verb == "leave")
            return CloseOnline();
        // The others save a setting: the game writes the same file, so its last changes are read first.
        if (GameSettingsPath() == m_configPath)
            m_config = LoadLauncherConfig(m_configPath);
        if (m_s->game.id != game->id)
        {
            if (RoomOpen())
                return;
            SelectGame(*game);
        }
        if (verb == "newcode")
        {
            if (RoomOpen() && room.lobby.Get().host && !room.lobby.Get().haveRemote)
                NewRoomCode();
            return;
        }
        if (RoomOpen())
            return;
        room.fieldsFor.clear();
        LoadOnlineFields();
        if (verb == "router" || verb == "cross")
        {
            (verb == "router" ? room.automatic : room.crossPlatform) = on;
            SaveOnlineFields();
            return;
        }
        if (verb == "join")
            PasteRoomCode(message.fields[0]);
        RecoverOnline();
        if (room.recovering)
            return;
        CloseOnline();
        room.fromGame = true;
        room.mode = verb == "host" ? online::Mode::Host : online::Mode::Join;
        BeginRoom();
    }

    roomlink::Room App::RoomForGame() const
    {
        using online::State;
        const auto& room = m_online;
        const online::Status& status = room.lobby.Get();
        const auto saved = online::ReadGameOnline(m_config, m_session.Running());
        roomlink::Room said;
        said.router = saved.automatic;
        said.cross = saved.crossPlatform;
        said.host = status.host;
        said.note = room.error;
        const auto add = [&said](const std::string& text) {
            if (text.empty())
                return;
            if (!said.note.empty()) // a title has no full stop
                said.note += std::string_view(".!?:").find(said.note.back()) != std::string_view::npos ? " " : ". ";
            said.note += text;
        };
        if (room.starting || room.launched || status.state == State::Started)
            said.state = roomlink::Room::State::Starting;
        else if (room.beginPending || room.rejoinUntil != 0 ||
                 (!status.host && (status.state == State::Connecting || status.state == State::Greeting)))
            said.state = roomlink::Room::State::Connecting;
        else if (status.state == State::Idle || status.state == State::Ended)
        {
            said.code = saved.address;
            if (status.state == State::Ended && status.error != online::Error::None && said.note.empty())
            {
                const OnlineHelp help =
                    OnlineHelpFor(status.error, status.mismatch, room.inputs.hello, status.remoteHello);
                add(help.title);
                for (const std::string& line : help.lines)
                    add(line);
            }
        }
        else
        {
            said.state = roomlink::Room::State::Open;
            said.friendHere = status.haveRemote;
            said.ready = status.localReady;
            said.friendReady = status.remoteReady;
            said.canStart = status.CanStart() && room.error.empty();
            if (status.host)
                said.code = room.lastCode;
            if (status.haveRemote)
            {
                said.friendName = status.remote.pseudo;
                for (const online::Figure& figure : status.remote.figures)
                    said.friendFigures += (said.friendFigures.empty() ? "" : ", ") + figure.name;
                if (status.stalled)
                    said.connection = Tr("Very slow");
                else if (!status.testDone)
                    said.connection = "...";
                else if (status.rttMs >= 0)
                    // Tens of milliseconds: a line that changes at each ping is noise.
                    said.connection = fmt::format(
                        "{}, {} ms", ConnectionText(status), std::max(10, int(std::lround(status.rttMs / 10)) * 10));
            }
            else
            {
                if (status.lastRefusal.error != online::Error::None)
                    add(status.lastRefusal.error == online::Error::Left
                            ? Tr("Your friend left the room.")
                            : Tf("A player couldn't join: {}", OnlineHelpFor(status.lastRefusal.error,
                                                                   status.lastRefusal.mismatch, room.inputs.hello, {})
                                                                   .title));
                if (status.host && !room.lastCode.empty())
                    add(ReachText(room.reach));
            }
        }
        return said;
    }

    // The host's save goes to the guest as it is once the game is closed: what the player saved while waiting counts.
    void App::SendLastSave()
    {
        auto& room = m_online;
        const auto* game = collection::Catalogue::Get().FindGame(room.game);
        if (game == nullptr)
            return;
        auto inputs = online::ReadRoomInputs(m_config, m_profiles.Active(), *game, room.inputs.hello.xexSha256, true,
            SessionFile(*game), room.realSaves);
        if (inputs.error != online::InputError::None)
        {
            room.error = online_page::InputError(inputs.error);
            SDL_Log("[online] the session can't start: %s", online_page::InputErrorName(inputs.error));
            room.lobby.SetReady(false);
            return;
        }
        room.lobby.Refresh(inputs.player, inputs.settings, inputs.save);
        room.inputs = std::move(inputs);
    }

    void App::StartRoom()
    {
        if (!m_online.lobby.Get().CanStart() || !m_online.error.empty())
            return;
        if (m_session.Running().empty())
        {
            m_online.lobby.StartGame();
            return;
        }
        SDL_Log("[online] the host starts: the game closes first");
        m_online.starting = true;
        m_session.Stop(SDL_GetTicks());
    }

    void App::NewRoomCode()
    {
        auto& room = m_online;
        auto saved = online::ReadGameOnline(m_config, room.game);
        saved.secret = {};
        online::WriteGameOnline(m_config, room.game, saved);
        room.lobby.Leave();
        room.router.Close();
        BeginRoom();
    }

    // The game closed for a session that does not start, or comes back from one to play together again: the room, in the
    // game's menu when this window is out of sight, else here.
    void App::BackToGame()
    {
        m_online.closedGame = false;
        if (!m_unseen)
        {
            GoTo(Page::Online);
            return;
        }
        m_online.askOpen = true;
        m_autoPlay = true;
    }

    void App::StartOnline()
    {
        if (RoomOpen())
        {
            OpenRoomPage();
            return;
        }
        LoadOnlineFields();
        const auto settings = online::ReadGameOnline(m_config, m_s->game.id);
        if (settings.mode == online::Mode::Join && settings.address.empty())
        {
            Toast(Tr("Paste your friend's room code first."));
            m_openOnlineMenu = true;
            return;
        }
        m_online.mode = settings.mode;
        if (OpenOnline())
            BeginRoom();
    }

    bool App::BeginRoom()
    {
        using namespace online;
        auto& room = m_online;
        room.beginPending = false;
        room.error.clear();
        room.showFix = false;
        room.cardHeight = 0;
        room.loggedReach = -1;
        room.otherAddress[0] = '\0';
        const bool hosting = room.mode == Mode::Host;
        room.activeAutomatic = room.automatic;
        const auto* game = collection::Catalogue::Get().FindGame(m_s->game.id);
        // One attempt in the log until the player starts another: not each new try of a guest that waits for its host.
        if (room.rejoinUntil == 0 || room.rejoinAt == 0)
        {
            room.begunAt = SDL_GetTicks();
            SDL_Log("[online] attempt: %s a room, %s, launcher %s, router opening %s", hosting ? "opening" : "joining",
                m_s->game.id, LauncherVersion().c_str(), room.automatic ? "automatic" : "off");
        }
        const auto refused = [](const char* why) {
            SDL_Log("[online] the room did not open: %s", why);
            return false;
        };
        uint16_t port = 0;
        std::string host;
        if (hosting && !net::ParseAddress(std::string("127.0.0.1:") + room.port, DefaultPort, host, port))
        {
            room.error = Tr("This port isn't valid; choose a number from 1 to 65535.");
            return refused("the port is not a number from 1 to 65535");
        }
        RoomSecret secret{};
        std::vector<net::Endpoint> endpoints;
        if (!hosting && !DecodeRoomCode(room.address, endpoints, secret))
        {
            room.lobby.Join({ room.address, {}, {} });
            return false;
        }
        if (!game)
            return refused("the game is not in the catalogue");
        if (room.recovering)
            return refused("the last session's saves are not back yet");
        if (!DiscStillThere())
            return refused("the disc image is gone");
        if (!m_session.Running().empty() && !(room.fromGame && RoomInGame()))
            return refused("a game is running");
        room.game = m_s->game.id;
        room.realSaves = FoldersOf(room.game).saves;
        std::error_code replayError;
        std::filesystem::remove(room.realSaves / "online-replay.txt", replayError);
        room.inputs = ReadRoomInputs(
            m_config, m_profiles.Active(), *game, m_s->check.xexSha256, hosting, SessionFile(*game), room.realSaves);
        if (room.inputs.error != InputError::None)
        {
            room.error = online_page::InputError(room.inputs.error);
            return refused(online_page::InputErrorName(room.inputs.error));
        }
        if (hosting)
        {
            HostOptions options;
            options.port = port;
            options.discover = m_shots.empty();
            options.hello = room.inputs.hello;
            options.player = room.inputs.player;
            options.settings = room.inputs.settings;
            options.save = room.inputs.save;
            auto saved = ReadGameOnline(m_config, room.game);
            options.secret = saved.secret;
            if (!room.lobby.Host(std::move(options)))
                return false;
            if (saved.secret != room.lobby.Secret())
            {
                saved.secret = room.lobby.Secret();
                WriteGameOnline(m_config, room.game, saved);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
            room.localAddresses = online::LocalAddresses();
            room.addressesAt = SDL_GetTicks() + 5000;
            room.lastCode.clear();
            if (m_shots.empty())
                room.router.Open(port, room.automatic);
            return true;
        }
        room.joinedHost = endpoints.front().ip;
        room.joinedPort = endpoints.front().port;
        return room.lobby.Join({ room.address, room.inputs.hello, room.inputs.player, m_shots.empty() });
    }

    bool App::DrawOnlineHelp(const OnlineHelp& help)
    {
        using Action = OnlineHelp::Action;
        ui::BeginCard("##onlinehelp", ImVec2(ImGui::GetContentRegionAvail().x, 0),
            { .inset = true,
                .padding = ui::space::M,
                .flags = ImGuiChildFlags_AutoResizeY,
                .edge = ui::color::Warning });
        const float width = ImGui::GetContentRegionAvail().x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ui::DrawIcon(ImGui::GetWindowDrawList(), ui::Icon::Warning,
            ImVec2(at.x + ui::icon::Small / 2, at.y + ui::CapMiddle(ui::TextStyle::Label, true)), ui::icon::Small,
            ui::Col(ui::color::Warning));
        ImGui::SetCursorScreenPos(ImVec2(at.x + ui::icon::Small + ui::space::S, at.y));
        ui::Text(
            ui::TextStyle::Label, help.title.c_str(), ui::color::Ink, width - ui::icon::Small - ui::space::S, true);
        for (const auto& line : help.lines)
            ui::Text(ui::TextStyle::Body, line.c_str(), ui::color::InkSoft, width);
        const char* label = help.action == Action::Retry        ? Tr("Try again")
                            : help.action == Action::Settings   ? Tr("Open the Online tab")
                            : help.action == Action::Update     ? Tr("Go to the game's page")
                            : help.action == Action::Launcher   ? Tr("Check for updates")
                            : help.action == Action::Collection ? Tr("Choose figures")
                                                                : nullptr;
        bool pressed = false;
        if (label != nullptr)
        {
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            pressed = ui::Button(label, { .kind = ui::ButtonKind::Primary });
            TakeFocus(FocusTo::Page);
        }
        ui::EndCard();
        if (!pressed || m_online.preview)
            return false;
        switch (help.action)
        {
        case Action::Retry:
            m_online.lobby.Leave();
            m_online.router.Close();
            BeginRoom();
            break;
        case Action::Settings: OpenOnlineTab(); break;
        case Action::Update: GoTo(Page::Play); break;
        case Action::Launcher:
            m_tab = SettingsTab::General; // its updates
            GoTo(Page::Settings);
            break;
        case Action::Collection: OpenRoomPicker(); break;
        case Action::None: break;
        }
        return true;
    }

    void App::DrawRoomInvite(const online::Status& status)
    {
        auto& room = m_online;
        const float width = ImGui::GetContentRegionAvail().x;
        ui::Text(ui::TextStyle::Label, Tr("Waiting for player 2"), ui::color::Ink, width, true);
        if (!status.host)
            return;
        using Reach = Invite::Reach;
        const uint16_t port = room.preview ? uint16_t(std::strtoul(room.port, nullptr, 10)) : status.localPort;
        const bool previewing = room.preview && room.previewRouter >= 0;
        const auto mapping = previewing ? netplay::portmap::Mapping{ .ok = room.previewRouter == 1,
            .externalIp = room.previewRouter == 1 ? "203.0.113.4" : "",
            .externalPort = port }
                                        : room.router.Get();
        const auto seen = previewing
                              ? online::stun::Result{ { room.previewRouter == 1 ? "203.0.113.4" : "198.51.100.7", 0 },
                                    { room.previewRouter == 3 ? "2001:db8::7" : "", 0 } }
                              : status.mapped;
        const bool pending = room.preview ? room.previewRouter == 0 : room.router.Pending();
        const Invite invite = InviteFor(mapping, seen, pending, room.preview ? room.automatic : room.activeAutomatic,
            room.localAddresses, port, room.lobby.Secret(), room.lobby.Tunnel());
        if (int(invite.reach) != room.loggedReach && !room.preview)
        {
            room.loggedReach = int(invite.reach);
            static constexpr const char* Reaches[] = { "asking the router", "a friend anywhere (router opened)",
                "a friend with IPv6 (router not opened)", "home only (address shared by the provider)",
                "home only (router refused)", "home, or a forwarded port (automatic opening off)" };
            SDL_Log("[online] room code: %s, %s", invite.code.empty() ? "not ready" : "ready",
                Reaches[size_t(invite.reach)]);
        }
        if (invite.code.empty())
        {
            ui::Text(ui::TextStyle::Caption, Tr("Getting your room code..."), ui::color::InkSoft, width);
        }
        else
        {
            ui::Text(ui::TextStyle::Body, Tr("Send your friend this room code:"), ui::color::InkSoft, width);
            const std::string shown = room.showAddress ? invite.code : MaskedCode(invite.code);
            // In an inset field. Long invitations wrap between groups so every character remains readable and copy
            // keeps the exact code.
            const float inside = width - 2 * ui::space::S;
            std::string wrapped;
            float lineWidth = 0;
            for (size_t at = 0; at < shown.size(); at += 5)
            {
                const std::string group = shown.substr(at, 5);
                const float groupWidth = ui::TextSize(ui::TextStyle::Label, group.c_str(), nullptr, true).x;
                if (lineWidth > 0 && lineWidth + groupWidth > inside)
                {
                    wrapped += '\n';
                    lineWidth = 0;
                }
                wrapped += group;
                lineWidth += groupWidth;
            }
            const ImVec2 field = ImGui::GetCursorScreenPos();
            const float textH = ui::TextSize(ui::TextStyle::Label, wrapped.c_str(), nullptr, true).y;
            const float fieldH = std::max(ui::height::Normal, textH + 2 * ui::space::XS);
            ImGui::GetWindowDrawList()->AddRectFilled(
                field, ImVec2(field.x + width, field.y + fieldH), ui::Col(ui::color::Inset), ui::radius::Control);
            ImGui::SetCursorScreenPos(ImVec2(field.x + ui::space::S, field.y + (fieldH - textH) / 2));
            ui::Text(ui::TextStyle::Label, wrapped.c_str(), ui::color::Ink, -1, true);
            ImGui::SetCursorScreenPos(field);
            ImGui::Dummy(ImVec2(width, fieldH));
            if (ui::Button(room.showAddress ? Tr("Hide") : Tr("Show"), { .size = ui::Size::Small }))
                room.showAddress = !room.showAddress;
            ImGui::SameLine(0, ui::space::XS);
            if (ui::Button(Tr("Copy"), { .size = ui::Size::Small }))
            {
                SDL_SetClipboardText(invite.code.c_str());
                Toast(Tr("Room code copied. Paste it in a message to your friend."));
            }
            // Only before a friend joins: a new code reopens the room.
            if (!status.haveRemote)
            {
                ImGui::SameLine(0, ui::space::XS);
                if (ui::Button(Tr("New code"), { .size = ui::Size::Small }) && !room.preview)
                    NewRoomCode();
            }
            TakeFocus(FocusTo::Page);
            ui::Text(ui::TextStyle::Caption, invite.paths.c_str(), ui::color::InkSoft, width);
            switch (invite.reach)
            {
            case Reach::Anywhere:
            {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ui::DrawIcon(ImGui::GetWindowDrawList(), ui::Icon::Success,
                    ImVec2(at.x + ui::icon::Small / 2, at.y + ui::CapMiddle(ui::TextStyle::Caption)), ui::icon::Small,
                    ui::Col(ui::color::Success));
                ImGui::SetCursorScreenPos(ImVec2(at.x + ui::icon::Small + ui::space::XS, at.y));
                ui::Text(ui::TextStyle::Caption, Tr("Your router lets friends in from anywhere."), ui::color::InkSoft,
                    width - ui::icon::Small - ui::space::XS);
                break;
            }
            case Reach::Ipv6:
            case Reach::Shared:
            case Reach::Refused:
            case Reach::Manual:
                ui::Text(ui::TextStyle::Caption, ReachText(invite.reach), ui::color::Warning, width);
                break;
            case Reach::Asking: break;
            }
            ui::ButtonOptions fix;
            fix.kind = ui::ButtonKind::Ghost;
            fix.size = ui::Size::Small;
            fix.trailing = room.showFix ? ui::Icon::ChevronUp : ui::Icon::ChevronDown;
            if (invite.reach != Reach::Anywhere && ui::Button(Tr("How to fix it"), fix))
                room.showFix = !room.showFix;
            if (room.showFix)
            {
                if (invite.reach == Reach::Refused || invite.reach == Reach::Manual)
                {
                    const std::string forward =
                        Tf("Open port {} (UDP) to this device in your router's settings: search the web for "
                           "your router's name and \"port forwarding\".",
                            port);
                    ui::Text(ui::TextStyle::Body, forward.c_str(), ui::color::InkSoft, width);
                }
                ui::Text(ui::TextStyle::Body,
                    Tr("No open port? Both of you can join one virtual network (Radmin VPN, ZeroTier or Tailscale): "
                       "this code then holds it by itself."),
                    ui::color::InkSoft, width);
            }
        }
        ui::Text(ui::TextStyle::Caption, Tr("The room code holds your addresses. Share it only with your friend."),
            ui::color::InkSoft, width);
        if (ui::Button(Tr("Details"), { .size = ui::Size::Small }))
            room.showDetails = !room.showDetails;
        if (room.showDetails)
        {
            ui::Text(ui::TextStyle::Label, Tr("Tunnel address"), ui::color::Ink, width);
            ui::Text(ui::TextStyle::Caption,
                Tr("A tunnel such as playit.gg gives an address and a port: enter them here and the room code holds "
                   "them too."),
                ui::color::InkSoft, width);
            ui::TextField(
                "##tunneladdress", room.otherAddress, sizeof room.otherAddress, { .hint = "tunnel.example:47640" });
        }
    }

    void App::DrawRoomPlayers(const online::Status& status)
    {
        using namespace online;
        auto& room = m_online;
        const Player& p1 = status.host ? room.inputs.player : status.remote;
        const Player& p2 = status.host ? status.remote : room.inputs.player;
        const float playerWidth = (ImGui::GetContentRegionAvail().x - ui::space::M) / 2;
        const float minHeight = room.cardHeight;
        const auto* game = collection::Catalogue::Get().FindGame(room.game.empty() ? m_s->game.id : room.game);
        // The pictures as the room's picker draws them (the game's Collection page and textures).
        const GameInfo* roomGame = FindGame(room.game.empty() ? m_s->game.id : room.game);
        CollectionPage* pictures = roomGame != nullptr ? SlotFor(*roomGame).collection.get() : nullptr;
        float tallest = 0;
        for (int i = 0; i < 2; ++i)
        {
            const bool local = i == (status.host ? 0 : 1);
            const bool present = local || status.haveRemote;
            const Player& player = i == 0 ? p1 : p2;
            ImGui::PushID(i);
            ui::BeginCard("##player", ImVec2(playerWidth, minHeight),
                { .inset = present,
                    .dashed = !present,
                    .padding = ui::space::M,
                    .flags = minHeight > 0 ? ImGuiChildFlags_None : ImGuiChildFlags_AutoResizeY });
            const float top = ImGui::GetCursorPosY();
            const float width = ImGui::GetContentRegionAvail().x;
            float natural = 0; // the content's own height when its buttons are moved to the card's foot
            if (present)
            {
                if (room.pictureBytes[i] != player.picture)
                {
                    if (room.pictures[i])
                        SDL_DestroyTexture(room.pictures[i]);
                    // From the network: a profile's picture is 256 px, refuse a bigger one before decoding it.
                    room.pictures[i] = player.picture.empty() ? nullptr : LoadPng(m_renderer, player.picture, 512);
                    room.pictureBytes[i] = player.picture;
                }
                const float size = ui::height::Large;
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const unsigned color = collection::ElementRgb(collection::Element(std::min<int>(player.color, 9)));
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->AddCircleFilled(ImVec2(at.x + size / 2, at.y + size / 2), size / 2, ui::Col(color));
                if (room.pictures[i])
                    draw->AddImageRounded(Ref(room.pictures[i]), at, ImVec2(at.x + size, at.y + size), ImVec2(0, 0),
                        ImVec2(1, 1), IM_COL32_WHITE, size / 2);
                else
                {
                    const std::string initials = profiles::Initials(player.pseudo);
                    ui::PushText(ui::TextStyle::Label, true);
                    const ImVec2 text = ImGui::CalcTextSize(initials.c_str());
                    ui::DrawText(draw,
                        ImVec2(at.x + (size - text.x) / 2, at.y + size / 2 - ui::CapMiddle(ui::TextStyle::Label, true)),
                        ui::Col(ui::InkOn(color, ui::color::Panel)), initials.c_str());
                    ui::PopText();
                }
                ImGui::Dummy(ImVec2(size, size));
                ImGui::SameLine(0, ui::space::M);
                const bool ready = local ? status.localReady : status.remoteReady;
                // A stuck link: the other card's last known state may be stale.
                const bool stalled = !local && status.stalled;
                const char* readiness = stalled ? Tr("Very slow") : ready ? Tr("Ready") : Tr("Not ready");
                const float pill = ui::StatusPillWidth(readiness);
                ImGui::BeginGroup();
                // Both players may keep the default name: the local card says which one is you.
                const std::string name = local ? Tf("{} (you)", player.pseudo) : player.pseudo;
                const float textWidth = ImGui::GetContentRegionAvail().x - pill - ui::space::S;
                ui::Text(ui::TextStyle::Label, name.c_str(), ui::color::Ink, textWidth, true);
                const char* role = i == 0 ? Tr("Player 1 · Host") : Tr("Player 2 · Guest");
                ui::Text(ui::TextStyle::Caption, role, ui::color::InkSoft, textWidth);
                ImGui::EndGroup();
                const ImVec2 under = ImGui::GetCursorScreenPos();
                ImGui::SetCursorScreenPos(ImVec2(at.x + width - pill, at.y + (size - ui::PillHeight) / 2));
                ui::StatusPill(stalled ? ui::Status::Warning
                               : ready ? ui::Status::Success
                                       : ui::Status::Neutral,
                    readiness);
                ImGui::SetCursorScreenPos(under);
                ui::Text(ui::TextStyle::Caption, local ? Tr("On your portal") : Tr("On their portal"),
                    ui::color::InkSoft, width);
                if (player.figures.empty())
                    ui::Text(ui::TextStyle::Body, Tr("No figures on the portal yet"), ui::color::Warning, width);
                const float token = ui::PillHeight;
                for (const auto& figure : player.figures)
                {
                    // The figure's picture in its medallion, as the picker shows it (a swapper's two halves joined),
                    // its name, then its seat.
                    const ImVec2 row = ImGui::GetCursorScreenPos(), centre(row.x + token / 2, row.y + token / 2);
                    // shortcut: reads the dumps again every frame (a few figures, sector 0 and stats only), keep the
                    // halves with the status if the room ever shows many figures.
                    std::array<collection::Figure, 2> halves;
                    for (size_t h = 0; h < halves.size() && (h + 1) * FigureDumpBytes <= figure.dump.size(); ++h)
                    {
                        FigureData tag{};
                        std::copy_n(figure.dump.begin() + h * FigureDumpBytes, FigureDumpBytes, tag.begin());
                        halves[h] = collection::FigureOf(tag);
                    }
                    if (pictures != nullptr && !figure.dump.empty())
                        pictures->DrawMedallion(draw,
                            { &halves[0], figure.dump.size() >= 2 * FigureDumpBytes ? &halves[1] : nullptr }, row,
                            token);
                    const auto* seat = game && figure.seat < game->seats.size() ? &game->seats[figure.seat] : nullptr;
                    const std::string where = "· " + (seat && seat->player == 0 ? SeatTagText(*seat)
                                                         : i == 0               ? std::string(Tr("Player 1"))
                                                                                : std::string(Tr("Player 2")));
                    const float whereW = ui::TextSize(ui::TextStyle::Caption, where.c_str()).x;
                    const float nameX = row.x + token + ui::space::XS;
                    const float nameRoom = width - token - ui::space::XS - ui::space::XS - whereW;
                    PutText(draw, ImVec2(nameX, centre.y - ui::CapMiddle(ui::TextStyle::Body)), ui::TextStyle::Body,
                        false, ui::color::Ink, figure.name, nameRoom);
                    ui::PushText(ui::TextStyle::Body);
                    const float nameW = std::min(nameRoom, ImGui::CalcTextSize(figure.name.c_str()).x);
                    ui::PopText();
                    PutText(draw,
                        ImVec2(nameX + nameW + ui::space::XS, centre.y - ui::CapMiddle(ui::TextStyle::Body) +
                                                                  ui::Baseline(ui::TextStyle::Body) -
                                                                  ui::Baseline(ui::TextStyle::Caption)),
                        ui::TextStyle::Caption, false, ui::color::InkSoft, where, whereW);
                    ImGui::Dummy(ImVec2(width, token));
                }
                if (local && status.state != State::Started)
                {
                    const bool inRoom = status.state == State::InRoom;
                    const ui::ButtonOptions choose{ .size = ui::Size::Small, .icon = ui::Icon::Chest };
                    const ui::ButtonOptions readyButton{
                        .kind = ready ? ui::ButtonKind::Secondary : ui::ButtonKind::Primary,
                        .size = ui::Size::Small,
                        .icon = ready ? ui::Icon::None : ui::Icon::Check,
                    };
                    const char* readyLabel = ready ? Tr("Not ready") : Tr("I'm ready");
                    // Side by side when they fit, else one under the other (a narrow window); at the card's foot when
                    // the other card is taller.
                    const bool oneLine = !inRoom || ui::ButtonWidth(Tr("Choose figures"), choose) + ui::space::S +
                                                            ui::ButtonWidth(readyLabel, readyButton) <=
                                                        width;
                    const float spacing = ImGui::GetStyle().ItemSpacing.y;
                    const float buttons = oneLine ? ui::height::Small : 2 * ui::height::Small + spacing;
                    natural = ImGui::GetCursorPosY() + ui::space::XS + buttons + spacing - top;
                    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY() + ui::space::XS,
                        top + minHeight - 2 * ui::space::M - spacing - buttons));
                    if (ui::Button(Tr("Choose figures"), choose))
                        OpenRoomPicker();
                    if (inRoom)
                    {
                        if (oneLine)
                            ImGui::SameLine(0, ui::space::S);
                        if (ui::Button(readyLabel, readyButton) && !room.preview)
                            room.lobby.SetReady(!ready);
                        TakeFocus(FocusTo::Page);
                    }
                }
            }
            else
                DrawRoomInvite(status);
            tallest = std::max(tallest, natural > 0 ? natural : ImGui::GetCursorPosY() - top);
            ui::EndCard();
            ImGui::PopID();
            if (i == 0)
                ImGui::SameLine(0, ui::space::M);
        }
        room.cardHeight = tallest + 2 * ui::space::M;
    }

    void App::DrawOnline()
    {
        using namespace online;
        auto& room = m_online;
        // Not a copy of the lobby's status each frame (it holds the host's save); the preview is copied because
        // CloseOnline resets it below while `status` is still read.
        const Status preview = room.preview ? *room.preview : Status{};
        const Status& status = room.preview ? preview : room.lobby.Get();
        BeginSettingsPage("##onlinecolumn", Tr("Online room"), GameTitle(m_s->game).c_str(), true, true);
        const bool idle = status.state == State::Idle || status.state == State::Ended;
        const bool connecting = status.state == State::Connecting || status.state == State::Greeting;
        if (!idle && !connecting && (status.host || status.haveSettings))
        {
            // The game both players run: the host's settings, above the room's card.
            const Settings& settings = status.host ? room.inputs.settings : status.settings;
            auto language = [](const std::string& code) {
                for (const auto& choice : AllLanguageChoices)
                    if (code == choice.value)
                        return std::string(Tr(choice.label));
                return code;
            };
            std::string line =
                settings.language.empty() ? Tf("Your game: {} FPS", settings.fpsLimit)
                : settings.voices.empty() || settings.voices == settings.language
                    ? Tf("Your game: {} FPS · text and voices in {}", settings.fpsLimit, language(settings.language))
                    : Tf("Your game: {} FPS · text in {}, voices in {}", settings.fpsLimit, language(settings.language),
                          language(settings.voices));
            if (settings.nightmareFromStart)
                line += std::string(" · ") + Tr("Nightmare from the start");
            if (settings.cheats != 0)
                line += std::string(" · ") + Tr("Cheats");
            ui::Text(ui::TextStyle::Caption, line.c_str(), ui::color::InkSoft);
        }
        BeginCard("##online", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
        const float width = ImGui::GetContentRegionAvail().x;
        const std::string inputError = room.error;
        if (idle)
        {
            ui::SectionHeader(room.mode == Mode::Host ? Tr("Your room") : Tr("Your friend's room"), nullptr, false);
            OnlineHelp help;
            if (!inputError.empty())
                help = { Tr("The room couldn't open"), { inputError }, OnlineHelp::Action::Retry };
            else if (status.error != Error::None)
                help = OnlineHelpFor(status.error, status.mismatch, room.inputs.hello, status.remoteHello);
            else
                help = { Tr("The room is closed"), { Tr("Open or join a room again to play.") },
                    OnlineHelp::Action::Retry };
            DrawOnlineHelp(help);
            ImGui::Dummy(ImVec2(0, ui::space::S));
            if (ui::Button(Tr("Back")))
            {
                CloseOnline();
                GoTo(Page::Play);
            }
        }
        else if (connecting)
        {
            ui::SectionHeader(Tr("Your friend's room"), nullptr, false);
            ui::Spinner();
            ImGui::SameLine(0, ui::space::S);
            ui::Text(ui::TextStyle::Body, Tr("Trying to reach your friend's room..."), ui::color::Ink, width);
            ImGui::Dummy(ImVec2(0, ui::space::S));
            if (ui::Button(Tr("Leave")))
            {
                CloseOnline();
                GoTo(Page::Play);
            }
            TakeFocus(FocusTo::Page);
        }
        else
        {
            DrawRoomPlayers(status);
            // The connection test's verdict once it is over, the live round trip after.
            const double measured = status.testRttMs >= 0 ? status.testRttMs : status.rttMs;
            const int verdict = ConnectionVerdict(measured, status.testJitterMs);
            if (status.haveRemote && status.rttMs >= 0 && ui::BeginSettings("##connection"))
            {
                const int ms = int(std::lround(status.rttMs));
                const std::string timing = status.inputDelay == 1
                                               ? Tf("{} ms round trip · input delay 1 frame", ms)
                                               : Tf("{} ms round trip · input delay {} frames", ms, status.inputDelay);
                ui::SettingRow(Tr("Connection"),
                    status.testDone ? timing.c_str() : Tr("Testing the connection with your friend..."));
                if (!status.testDone)
                {
                    ui::AlignRight(ui::type::Body);
                    ui::Spinner();
                }
                else
                {
                    static constexpr ui::Status Tones[] = { ui::Status::Success, ui::Status::Info, ui::Status::Warning,
                        ui::Status::Warning };
                    const char* quality = ConnectionText(status);
                    ui::AlignRight(ui::StatusPillWidth(quality));
                    ui::StatusPill(Tones[verdict], quality);
                }
                ui::EndSettings();
            }
            if (status.haveRemote && status.rttMs >= 0 && status.testDone)
            {
                if (status.testJitterMs >= 30)
                {
                    const std::string jitter = Tf("The round trip varies by {} ms: the input delay grows to absorb it.",
                        int(std::lround(status.testJitterMs)));
                    ui::Text(ui::TextStyle::Body, jitter.c_str(), ui::color::Warning, width);
                }
                // Past 250 ms the game feels slow to answer: said plainly, the start left to the players.
                if (verdict == 3)
                    ui::Text(ui::TextStyle::Body,
                        Tr("This connection is very slow: the game will be slow to answer your buttons."),
                        ui::color::Warning, width);
                // Both games go at the slower PC's pace: said when one of them is known to stay under 28 FPS.
                const Player& mine = room.inputs.player;
                const Player& theirs = status.remote;
                if (mine.fps != 0 && theirs.fps != 0 && std::min(mine.fps, theirs.fps) < 28)
                {
                    const std::string pace =
                        mine.fps <= theirs.fps
                            ? Tf("Your device played this game at about {} FPS: the session will go at that pace.",
                                  unsigned(mine.fps))
                            : Tf("{}'s device played this game at about {} FPS: the session will go at that pace.",
                                  theirs.pseudo, unsigned(theirs.fps));
                    ui::Text(ui::TextStyle::Body, pace.c_str(), ui::color::Warning, width);
                }
            }
            if (!inputError.empty())
                DrawOnlineHelp({ Tr("Something needs fixing"), { inputError },
                    inputError == online_page::InputError(InputError::Figure) ? OnlineHelp::Action::Collection
                                                                              : OnlineHelp::Action::None });
            if (status.lastRefusal.error != Error::None)
            {
                OnlineHelp refused =
                    OnlineHelpFor(status.lastRefusal.error, status.lastRefusal.mismatch, room.inputs.hello, {});
                refused.title = status.lastRefusal.error == Error::Left
                                    ? Tr("Your friend left the room.")
                                    : Tf("A player couldn't join: {}", refused.title);
                refused.action = OnlineHelp::Action::None;
                DrawOnlineHelp(refused);
            }
            const std::string& friendName = status.remote.pseudo;
            std::string waiting;
            if (!status.haveRemote)
                waiting = Tr("Waiting for player 2 to join.");
            else if (status.stalled)
                waiting = Tf("The connection with {} is very slow right now.", friendName);
            else if (!status.localReady)
                waiting = Tr("Press I'm ready when your figures are set.");
            else if (!status.remoteReady)
                waiting = Tf("Waiting for {} to be ready.", friendName);
            else if (status.host && !status.CanStart())
                waiting = Tf("Sending your save to {}...", friendName);
            else
                waiting =
                    status.host ? Tr("Everyone is ready: press Start.") : Tr("Everyone is ready: the host starts.");
            // Under a hairline: the sentence at the left, Leave and Start at the right.
            ImGui::Dummy(ImVec2(0, ui::space::XS));
            const ImVec2 rule = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(rule.x, rule.y + 0.5f), ImVec2(rule.x + width, rule.y + 0.5f),
                ui::Col(ui::color::Hairline), ui::stroke::Hairline);
            ImGui::Dummy(ImVec2(0, ui::space::M - ImGui::GetStyle().ItemSpacing.y));
            const ui::ButtonOptions start{ .kind = ui::ButtonKind::Primary,
                .disabled = !status.CanStart() || !room.error.empty() };
            const float buttons =
                ui::ButtonWidth(Tr("Leave")) + (status.host ? ui::space::S + ui::ButtonWidth(Tr("Start"), start) : 0);
            const float textWidth = width - buttons - ui::space::M;
            const float textH = ui::TextSize(ui::TextStyle::Body, waiting.c_str(), nullptr, false, textWidth).y;
            const float rowH = std::max(ui::height::Normal, textH);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + (rowH - textH) / 2));
            ui::Text(ui::TextStyle::Body, waiting.c_str(), status.stalled ? ui::color::Warning : ui::color::InkSoft,
                textWidth);
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - buttons, at.y + (rowH - ui::height::Normal) / 2));
            if (ui::Button(Tr("Leave")))
            {
                CloseOnline();
                GoTo(Page::Play);
            }
            TakeFocus(FocusTo::Page);
            if (status.host)
            {
                ImGui::SameLine(0, ui::space::S);
                if (ui::Button(Tr("Start"), start) && !room.preview)
                    StartRoom();
            }
        }
        EndCard();
        EndSettingsPage();
    }

}

namespace launcher_ui
{
    void App::TestOnlineScript(uint64_t now)
    {
        using namespace online;
        constexpr int ErrorCount = int(Error::Broken);
        constexpr int MismatchCount = int(Mismatch::Platform) + 1;
        constexpr const char* endReasons[] = { "quit", "timeout", "desync", "transport", "protocol", "game", "image",
            "runtime", "platform", "fps", "seats", "invalid" };
        constexpr int Rooms = 18, Inputs = 5, Extras = 5;
        if (m_testStep >= Rooms + ErrorCount + MismatchCount + Inputs + Extras + int(std::size(endReasons)))
        {
            m_running = false;
            return;
        }
        m_page = Page::Online;
        auto& room = m_online;
        room.preview = Status{};
        room.picker = false;
        m_afterRoomLeave = {};
        room.game.clear();
        m_toasts.Clear();
        auto& status = *room.preview;
        room.error.clear();
        room.mode = Mode::Host;
        room.previewRouter = -1;
        room.showFix = room.showDetails = false;
        room.localAddresses = { { "en0", "", "192.0.2.10" } };
        // Each figure's real tag, so its row shows its picture.
        auto dump = [](uint16_t type) {
            const FigureData tag = figures::CreateFigure(type);
            return std::vector<uint8_t>(tag.begin(), tag.end());
        };
        room.inputs.player = { "Spyro", "E000000000000001", 4, {}, { { 16, 0, 0, "Spyro", dump(16) } } };
        room.inputs.settings = { 60, "en", "fr", false, 0, 0 };
        room.inputs.hello = { LobbyProtocolVersion, true, "0.10.0", "ssa", std::string(64, 'a'), "0.9.16",
            "macos-arm64" };
        status.remoteHello = { LobbyProtocolVersion, false, "0.9.10", "giants", std::string(64, 'b'), "0.9.15",
            "windows-x64" };
        const Player kaos = { "Kaos", "E000000000000002", 7, {}, { { 7, 0, 0, "Gill Grunt", dump(7) } } };
        auto setMode = [&](const char* mode) {
            m_config[std::string(m_s->game.id) + ".online"]["mode"] = mode;
            m_config[std::string(m_s->game.id) + ".online"]["address"] =
                online::EncodeRoomCode(std::array{ online::net::Endpoint{ "203.0.113.4", online::DefaultPort } }, {});
            room.fieldsFor.clear();
        };
        int step = m_testStep;
        if (step >= 4)
            setMode("solo"); // only the tab's and the game page's shots show another mode
        if (step < Rooms)
        {
            if (step < 4)
            {
                static const char* const modes[] = { "solo", "host", "join", "host" };
                static const char* const shots[] = { "online-tab-solo", "online-tab-host", "online-tab-join",
                    "online-tab-details" };
                setMode(modes[step]);
                room.showDetails = step == 3;
                m_page = Page::GameSettings;
                m_gameTab = GameTab::Online;
                m_testShot = shots[step];
            }
            else if (step < 6)
            {
                status.host = true;
                status.state = State::Waiting;
                room.previewRouter = step == 4 ? 2 : 1;
                room.showFix = step == 4;
                room.showDetails = step == 4;
                room.localAddresses.push_back({ "radmin", "", "26.1.2.3" });
                room.localAddresses.push_back({ "tailscale0", "", "100.64.1.2" });
                room.localAddresses.push_back({ "zt0", "", "10.30.0.2" });
                m_testShot = step == 4 ? "online-02-waiting" : "online-waiting-open";
            }
            else if (step < 8)
            {
                status.host = step == 6;
                room.mode = status.host ? Mode::Host : Mode::Join;
                status.state = State::InRoom;
                status.haveRemote = true;
                status.remote = kaos;
                status.localReady = step == 6;
                status.remoteReady = true;
                status.haveSettings = true;
                status.settings = room.inputs.settings;
                status.rttMs = step == 6 ? 42 : 180;
                status.testDone = step == 6; // the host's verdict; the guest still testing
                status.inputDelay = step == 6 ? 3 : 1;
                m_testShot = step == 6 ? "online-03-ready" : "online-guest";
            }
            else if (step == 8)
            {
                room.mode = Mode::Join;
                status.state = State::Connecting;
                m_testShot = "online-connecting";
            }
            else
            {
                room.game = m_s->game.id;
                status.host = step != 10;
                status.state = State::InRoom;
                status.haveRemote = true;
                status.remote = kaos;
                status.remoteReady = step == 13 || step == 14;
                status.localReady = step == 14;
                status.haveSettings = true;
                status.settings = room.inputs.settings;
                if (step == 9 || step == 10)
                {
                    const std::string toy = collection::Create(16, 0, "room-picker.sky");
                    collection::Create(200, 0, "room-item.sky");
                    m_roomFigures.gameId = room.game;
                    m_roomFigures.Load();
                    m_roomFigures.SetSeat(0, toy);
                    OpenRoomPicker();
                    m_testShot = step == 9 ? "room-picker-host" : "room-picker-guest";
                }
                else if (step == 17)
                {
                    ConfirmRoomLeave([] {});
                    m_testShot = "room-leave-confirmation";
                }
                else
                {
                    m_page = Page::Home;
                    if (step == 11)
                    {
                        status.haveRemote = false;
                        status.state = State::Waiting;
                    }
                    if (step == 15)
                        status.state = State::Connecting;
                    if (step == 16)
                        status.state = State::Started;
                    m_testShot = fmt::format("room-sidebar-{}", step);
                }
            }
        }
        else if ((step -= Rooms) < ErrorCount)
        {
            status.state = State::Ended;
            status.error = Error(step + 1);
            room.mode = step % 2 ? Mode::Join : Mode::Host;
            m_testShot = fmt::format("online-error-{:02}", step + 1);
        }
        else if ((step -= ErrorCount) < MismatchCount)
        {
            status.state = State::Ended;
            status.error = Error::Mismatch;
            status.mismatch = Mismatch(step);
            m_testShot = fmt::format("online-mismatch-{:02}", step);
        }
        else if ((step -= MismatchCount) < Inputs)
        {
            const int inputError = step + 1;
            if (inputError <= 4)
                room.error = online_page::InputError(InputError(inputError));
            else
                room.error = Tr("Couldn't start the online game; check your game installation and try again.");
            m_testShot = fmt::format("online-input-{:02}", inputError);
        }
        else if ((step -= Inputs) < Extras)
        {
            if (step == 0)
            {
                status.host = true;
                status.state = State::Waiting;
                room.previewRouter = 1;
                status.lastRefusal.error = Error::WrongCode;
                m_testShot = "online-refusal";
            }
            else if (step < 3)
            {
                setMode(step == 1 ? "host" : "join");
                m_page = Page::Play;
                m_s->disc = DiscState::Ready;
                m_s->installed.runtime = "display-only";
                m_s->skipUpdate = true;
                m_openOnlineMenu = true; // Host and Join with their Online menu open
                m_testShot = step == 1 ? "online-game-host" : "online-game-join";
            }
            else
            {
                room.error =
                    step == 3
                        ? Tr("This port isn't valid; choose a number from 1 to 65535.")
                        : Tr("Couldn't restore the session's saves or figures; check the data folder and restart.");
                m_testShot = step == 3 ? "online-invalid-port" : "online-recovery-error";
            }
        }
        else
        {
            step -= Extras;
            setMode("solo");
            m_page = Page::Play;
            m_s->disc = DiscState::Ready;
            m_s->installed.runtime = "display-only";
            m_s->skipUpdate = true;
            const char* reason = endReasons[step];
            if (const std::string text = OnlineEndText(reason); !text.empty())
                Toast(text, ui::ToastKind::Error);
            m_testShot = fmt::format("online-ended-{}", reason);
        }
        if (status.haveRemote)
        {
            const uint8_t pixels[] = { 240, 240, 240, 255, 80, 80, 90, 255, 80, 80, 90, 255, 240, 240, 240, 255 };
            stbi_write_png_to_func(
                [](void* context, void* data, int size) {
                    auto& bytes = *static_cast<std::vector<uint8_t>*>(context);
                    auto* begin = static_cast<uint8_t*>(data);
                    bytes.insert(bytes.end(), begin, begin + size);
                },
                &status.remote.picture, 2, 2, 4, pixels, 8);
        }
        m_testAt = now + 150;
    }
}
