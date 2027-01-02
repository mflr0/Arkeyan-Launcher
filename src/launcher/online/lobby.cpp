#include "launcher/online/lobby.h"
#include "launcher/online/room_code.h"
#include <limits>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include "shared/portmap.h"
#include "shared/secure_random.h"

namespace online
{
    bool (*g_randomSource)(std::span<uint8_t> out) = securerandom::Fill;

    bool RandomBytes(std::span<uint8_t> out)
    {
        if (g_randomSource(out))
            return true;
        SDL_Log("[online] the system gave no secure random bytes");
        return false;
    }

    namespace
    {
        // The other player's text, for the log: a version or a system, never a line of its own.
        std::string Plain(std::string text)
        {
            text.resize(std::min<size_t>(text.size(), 40));
            for (char& c : text)
                if (std::isalnum(static_cast<unsigned char>(c)) == 0 &&
                    std::string_view("._+-").find(c) == std::string_view::npos)
                    c = '?';
            return text;
        }
    }

    std::string PathOf(const net::Endpoint& peer, bool tunnel)
    {
        uint32_t ip = 0;
        if (netplay::portmap::ParseIpv4(peer.ip, ip))
            return netplay::portmap::IsPublicIpv4(ip) ? "ipv4" : "lan";
        if (tunnel)
            return "tunnel";
        const auto starts = [&](std::string_view start) { return peer.ip.starts_with(start); };
        return peer.ip == "::1" || starts("fe8") || starts("fe9") || starts("fea") || starts("feb") || starts("fc") ||
                       starts("fd")
                   ? "lan"
                   : "ipv6";
    }

    std::string Lobby::After(uint64_t since) const
    {
        char text[32];
        snprintf(text, sizeof text, " after %.1f s", double(Now() - since) / 1000.0);
        return text;
    }

    bool Status::CanStart() const { return host && state == State::InRoom && localReady && remoteReady && haveRemote; }

    Lobby::Lobby(Clock clock, std::shared_ptr<net::DatagramIo> io)
        : m_clock(std::move(clock)), m_io(io ? std::move(io) : std::make_shared<net::DatagramIo>())
    {}

    Lobby::~Lobby() { Leave(); }

    uint64_t Lobby::Now() const { return m_clock ? m_clock() : SDL_GetTicks(); }

    namespace
    {
        void CountSave(Settings& settings, const std::vector<SaveFile>& save)
        {
            settings.saveFiles = uint16_t(save.size());
            settings.saveBytes = 0;
            for (const SaveFile& file : save)
                settings.saveBytes += uint32_t(file.bytes.size());
        }
    }

    bool Lobby::Host(HostOptions options)
    {
        Leave();
        m_status = {};
        m_status.host = true;
        m_openedAt = Now();
        m_stunSilent = false;
        m_rooms.clear();
        m_secret = options.secret;
        bool random = true;
        while (random && m_secret == RoomSecret{})
            random = RandomBytes(m_secret);
        if (!random || !RandomBytes(options.hello.nonce))
        {
            End(Error::Broken);
            return false;
        }
        m_roomKey = RoomKey(m_secret);
        options.hello.host = true;
        CountSave(options.settings, options.save);
        std::string error;
        m_socket = m_io->Bind(options.port, error);
        if (m_socket == net::Invalid)
        {
            m_status.state = State::Ended;
            m_status.error = Error::PortInUse;
            SDL_Log("[online] cannot open port %u: %s", options.port, error.c_str());
            return false;
        }
        m_mine = options.hello;
        m_player = options.player;
        m_hostOptions = std::move(options);
        m_status.state = State::Waiting;
        m_status.localPort = m_io->Port(m_socket);
        if (!NewPunch(true))
            return false;
        m_discovery.Start(m_hostOptions.discover);
        SDL_Log("[online] room open on port %u: game %s %s, %s, %u FPS, other systems %s", m_hostOptions.port,
            m_mine.gameId.c_str(), m_mine.gameVersion.c_str(), m_mine.platform.c_str(),
            unsigned(m_hostOptions.settings.fpsLimit), m_mine.crossPlatform ? "allowed" : "not allowed");
        return true;
    }

    bool Lobby::Join(JoinOptions options)
    {
        Leave();
        m_status = {};
        m_openedAt = Now();
        m_stunSilent = false;
        options.hello.host = false;
        if (!RandomBytes(options.hello.nonce))
        {
            End(Error::Broken);
            return false;
        }
        std::string host, error;
        uint16_t port = 0;
        std::vector<net::Endpoint> endpoints;
        if (!DecodeRoomCode(options.address, endpoints, m_secret))
        {
            End(net::ParseAddress(options.address, DefaultPort, host, port) ? Error::CodeRequired : Error::BadAddress);
            return false;
        }
        m_roomKey = RoomKey(m_secret);
        m_socket = m_io->Bind(0, error);
        if (m_socket == net::Invalid)
        {
            SDL_Log("[online] cannot reach the room: %s", error.c_str());
            End(Error::CannotConnect);
            return false;
        }
        m_mine = options.hello;
        m_player = options.player;
        m_joinOptions = std::move(options);
        m_status.peer = endpoints.front().ip;
        m_status.localPort = m_io->Port(m_socket);
        if (!NewPunch(false))
            return false;
        m_discovery.Start(m_joinOptions.discover);
        m_rooms = { RoomId(endpoints) };
        m_punch->Rooms(m_rooms);
        SDL_Log("[online] joining: game %s %s, %s, other systems %s; the room code is valid, %zu addresses to try",
            m_mine.gameId.c_str(), m_mine.gameVersion.c_str(), m_mine.platform.c_str(),
            m_mine.crossPlatform ? "allowed" : "not allowed", endpoints.size());
        m_punch->Add(endpoints, Now());
        m_status.state = State::Connecting;
        m_startedAt = Now();
        return true;
    }

    void Lobby::Send(MessageType type, const std::vector<uint8_t>& payload)
    {
        // Close before the sequence can wrap and reuse a cipher nonce.
        if (m_sendSequence == std::numeric_limits<uint32_t>::max())
        {
            Fail(Error::Broken);
            return;
        }
        const auto frame = Frame(type, m_sendSequence++, payload, m_haveKeys ? &m_keys : nullptr, m_status.host);
        m_out.insert(m_out.end(), frame.begin(), frame.end());
    }

    void Lobby::SendBye(ByeReason reason) { Send(MessageType::Bye, { uint8_t(reason) }); }

    void Lobby::Flush()
    {
        if (!m_stream)
            return;
        if (m_outStart < m_out.size())
        {
            if (!m_stream->Write(std::span(m_out).subspan(m_outStart)))
            {
                Fail(Error::Broken);
                return;
            }
            m_out.clear();
            m_outStart = 0;
        }
        m_stream->Poll(Now());
    }

    void Lobby::CloseConnection()
    {
        m_stream.reset();
        m_connected = false;
        m_reader = {};
        m_out.clear();
        m_outStart = 0;
        m_haveKeys = false;
        m_sendSequence = m_receiveSequence = 0;
        m_step = Step::AwaitHello;
        m_startQueued = false;
        m_guestStartAt = 0;
        m_knockAt = 0;
        m_failure.reset();
    }

    const char* ErrorName(Error error)
    {
        switch (error)
        {
        case Error::None: return "none";
        case Error::PortInUse: return "the port is in use";
        case Error::BadAddress: return "not a room code or an address";
        case Error::CannotConnect: return "nothing answered";
        case Error::Timeout: return "the other side stopped answering";
        case Error::Mismatch: return "the two sides do not match";
        case Error::WrongCode: return "wrong room code";
        case Error::CodeRequired: return "a room code is required";
        case Error::RoomFull: return "the room is full";
        case Error::Left: return "the other player left";
        case Error::Broken: return "unexpected or malformed messages";
        }
        return "unknown";
    }

    std::string Lobby::MismatchDetail(Mismatch mismatch) const
    {
        const Hello& mine = m_mine;
        const Hello& theirs = m_status.remoteHello;
        const auto both = [](const char* what, const std::string& a, const std::string& b) {
            return std::string(" (") + what + ": " + a + " here, " + b + " there)";
        };
        switch (mismatch)
        {
        case Mismatch::None: return "";
        case Mismatch::Protocol:
            return both("room protocol", std::to_string(mine.protocol), std::to_string(theirs.protocol));
        case Mismatch::Launcher: return both("launcher", mine.launcherVersion, Plain(theirs.launcherVersion));
        case Mismatch::Game: return both("game", mine.gameId, Plain(theirs.gameId));
        case Mismatch::Disc: return " (disc editions differ)";
        case Mismatch::GameVersion: return both("game version", mine.gameVersion, Plain(theirs.gameVersion));
        case Mismatch::Platform: return both("system", mine.platform, Plain(theirs.platform));
        }
        return "";
    }

    bool Lobby::SaveCrossed() const
    {
        if (m_status.host) // every byte of the room's opening acknowledged (pings and pongs may still be in flight)
            return m_stream && m_stream->Acknowledged() >= m_openingEnd;
        return m_status.haveSettings && m_status.saveReceived == m_status.settings.saveBytes &&
               m_status.save.size() == m_status.settings.saveFiles;
    }

    void Lobby::FinishTest()
    {
        m_status.testDone = true;
        m_status.testSamples = uint32_t(m_testSamples.size());
        if (m_testSamples.empty())
            return;
        std::vector<double> sorted = m_testSamples;
        std::sort(sorted.begin(), sorted.end());
        m_status.testRttMs = sorted[sorted.size() / 2];
        m_status.testJitterMs = sorted[std::min(sorted.size() - 1, sorted.size() * 9 / 10)] - m_status.testRttMs;
        SDL_Log("[online] connection test: %zu round trips, median %.0f ms, jitter %.0f ms", sorted.size(),
            m_status.testRttMs, m_status.testJitterMs);
    }

    void Lobby::End(Error error, Mismatch mismatch)
    {
        if (error != Error::None)
            SDL_Log("[online] room ended%s: %s%s", After(m_openedAt).c_str(), ErrorName(error),
                MismatchDetail(mismatch).c_str());
        CloseConnection();
        m_io->Release(m_socket);
        m_socket = net::Invalid;
        m_punch.reset();
        m_discovery.Close();
        m_status.error = error;
        m_status.mismatch = mismatch;
        if (m_status.state != State::Started)
            m_status.state = State::Ended;
    }

    // The host's room stays open for the next guest; what this one got wrong is kept for the room's notice.
    void Lobby::DropGuest(Error error, Mismatch mismatch)
    {
        SDL_Log("[online] a guest was turned away, the room stays open: %s%s", ErrorName(error),
            MismatchDetail(mismatch).c_str());
        m_status.lastRefusal = { error, mismatch, m_status.peer, Now() };
        CloseConnection();
        const Refusal refusal = m_status.lastRefusal;
        const auto port = m_status.localPort;
        const auto mapped = m_status.mapped;
        m_status = {};
        m_status.host = true;
        m_status.localPort = port;
        m_status.mapped = mapped;
        m_status.state = State::Waiting;
        m_status.lastRefusal = refusal;
        if (!NewPunch(true))
            return;
        m_punch->Rooms(m_rooms);
        m_discovery.Start(m_hostOptions.discover);
    }

    bool Lobby::NewPunch(bool host)
    {
        m_punch = std::make_unique<Punch>(
            m_roomKey, host, Now(), [this](const auto& to, auto bytes) { m_io->Send(m_socket, bytes, to); },
            [this](const auto& to) { return m_io->Tunnel(to); });
        if (m_punch->Ready())
            return true;
        End(Error::Broken);
        return false;
    }

    void Lobby::Published(std::string_view code)
    {
        std::vector<net::Endpoint> endpoints;
        RoomSecret secret{};
        if (!m_status.host || !DecodeRoomCode(code, endpoints, secret) || secret != m_secret)
            return;
        const uint64_t id = RoomId(endpoints);
        if (std::find(m_rooms.begin(), m_rooms.end(), id) != m_rooms.end())
            return;
        if (m_rooms.size() >= 16)
            m_rooms.erase(m_rooms.begin());
        m_rooms.push_back(id);
        if (m_punch)
            m_punch->Rooms(m_rooms);
    }

    void Lobby::Fail(Error error, Mismatch mismatch)
    {
        if (!m_status.host || m_status.state == State::Started)
        {
            End(error, mismatch);
            return;
        }
        if (!m_stream || error == Error::Timeout || error == Error::Left || error == Error::None)
        {
            DropGuest(error, mismatch);
            return;
        }
        if (!m_failure)
        {
            m_failure = { error, mismatch };
            const ByeReason reason = error == Error::WrongCode  ? ByeReason::Code
                                     : error == Error::Mismatch ? ByeReason::Mismatch
                                                                : ByeReason::Protocol;
            SendBye(reason);
        }
    }

    void Lobby::Leave()
    {
        if (m_socket != net::Invalid && m_status.state != State::Started)
            SDL_Log("[online] you left the room%s", After(m_openedAt).c_str());
        if (m_stream && m_connected && m_status.state != State::Started)
        {
            SendBye(ByeReason::Left);
            Flush();
        }
        CloseConnection();
        m_io->Release(m_socket);
        m_socket = net::Invalid;
        m_punch.reset();
        m_discovery.Close();
        m_probes.clear();
        if (m_status.state != State::Idle)
            m_status.state = State::Ended;
    }

    bool Lobby::UpdatePlayer(const Player& player)
    {
        if (m_startQueued || m_guestStartAt || m_status.state == State::Started)
            return false;
        m_player = player;
        m_status.localReady = false;
        if (m_status.state == State::InRoom)
        {
            Send(MessageType::Player, Encode(m_player));
            Send(MessageType::Ready, { 0 });
        }
        return true;
    }

    void Lobby::Refresh(const Player& player, Settings settings, std::vector<SaveFile> save)
    {
        if (!m_status.host || m_startQueued || m_status.state != State::InRoom)
            return;
        CountSave(settings, save);
        const bool same =
            Encode(player) == Encode(m_player) && Encode(settings) == Encode(m_hostOptions.settings) &&
            std::equal(save.begin(), save.end(), m_hostOptions.save.begin(), m_hostOptions.save.end(),
                [](const SaveFile& a, const SaveFile& b) { return a.path == b.path && a.bytes == b.bytes; });
        if (same)
            return;
        SDL_Log("[online] the save or the figures changed since the room opened: sent again");
        m_player = player;
        m_hostOptions.settings = std::move(settings);
        m_hostOptions.save = std::move(save);
        SendRoomOpening();
    }

    void Lobby::SetReady(bool ready)
    {
        if (m_startQueued || m_guestStartAt || m_status.state != State::InRoom || m_status.localReady == ready)
            return;
        m_status.localReady = ready;
        SDL_Log("[online] you are %s", ready ? "ready" : "no longer ready");
        Send(MessageType::Ready, { uint8_t(ready ? 1 : 0) });
    }

    bool Lobby::StartGame()
    {
        if (!m_status.CanStart() || m_startQueued)
            return false;
        Start start;
        if (!RandomBytes(start.sessionKey))
        {
            Fail(Error::Broken);
            return false;
        }
        const double frameMs = 1000.0 / m_hostOptions.settings.fpsLimit;
        // The connection test's median: a few late answers lift the running average (rttMs) for seconds, not it.
        const double rttMs = m_status.testRttMs >= 0 ? m_status.testRttMs : m_status.rttMs;
        start.inputDelay = rttMs >= 0 ? InputDelayFor(rttMs, frameMs) : 2;
        start.port = m_hostOptions.port;
        Send(MessageType::Start, Encode(start));
        Flush();
        m_status.start = start;
        m_status.inputDelay = start.inputDelay;
        m_startQueued = true;
        SDL_Log("[online] starting: input delay %u frames, round trip %.0f ms, %u FPS, save %u bytes in %u files",
            start.inputDelay, rttMs, m_hostOptions.settings.fpsLimit, m_hostOptions.settings.saveBytes,
            unsigned(m_hostOptions.settings.saveFiles));
        return true;
    }

    void Lobby::SendRoomOpening()
    {
        Send(MessageType::Player, Encode(m_player));
        if (!m_status.host)
            return;
        Send(MessageType::Settings, Encode(m_hostOptions.settings));
        for (const SaveFile& file : m_hostOptions.save)
        {
            size_t offset = 0;
            do
            {
                SaveChunk chunk;
                chunk.file = file.path;
                chunk.fileBytes = uint32_t(file.bytes.size());
                chunk.offset = uint32_t(offset);
                const size_t size = std::min(SaveChunkBytes, file.bytes.size() - offset);
                chunk.bytes.assign(
                    file.bytes.begin() + ptrdiff_t(offset), file.bytes.begin() + ptrdiff_t(offset + size));
                Send(MessageType::SaveChunk, Encode(chunk));
                offset += size;
            } while (offset < file.bytes.size());
        }
        m_openingEnd = (m_stream ? m_stream->Written() : 0) + (m_out.size() - m_outStart);
    }

    void Lobby::HandleHello(const Received& frame)
    {
        if (!m_status.host && frame.type == MessageType::Bye && frame.payload.size() == 1 &&
            ByeReason(frame.payload[0]) == ByeReason::Full)
        {
            End(Error::RoomFull);
            return;
        }
        Hello theirs;
        // Another protocol's hello holds only its number: no side to check, the mismatch below says to update.
        if (frame.type != MessageType::Hello || !Decode(frame.payload, theirs) ||
            (theirs.protocol == LobbyProtocolVersion && theirs.host == m_status.host))
        {
            Fail(Error::Broken);
            return;
        }
        m_status.remoteHello = theirs;
        SDL_Log("[online] the other player: launcher %s, game %s %s, %s", Plain(theirs.launcherVersion).c_str(),
            Plain(theirs.gameId).c_str(), Plain(theirs.gameVersion).c_str(), Plain(theirs.platform).c_str());
        if (m_status.host)
            Send(MessageType::Hello, Encode(m_mine)); // the guest can then say exactly what differs
        const Mismatch mismatch = Compare(m_mine, theirs);
        if (mismatch != Mismatch::None)
        {
            if (m_status.host)
            {
                Fail(Error::Mismatch, mismatch);
            }
            else
                End(Error::Mismatch, mismatch);
            return;
        }
        const Nonce& hostNonce = m_status.host ? m_mine.nonce : theirs.nonce;
        const Nonce& guestNonce = m_status.host ? theirs.nonce : m_mine.nonce;
        constexpr std::string_view label = "arkeyan room mark";
        std::vector<uint8_t> both(hostNonce.begin(), hostNonce.end());
        both.insert(both.end(), guestNonce.begin(), guestNonce.end());
        const auto mark = HmacSha256({ reinterpret_cast<const uint8_t*>(label.data()), label.size() }, both);
        char text[9];
        snprintf(text, sizeof text, "%02x%02x%02x%02x", mark[0], mark[1], mark[2], mark[3]);
        m_status.mark = text;
        SDL_Log(
            "[online] same launcher, game, version and disc edition; room %s (the same in both players' logs)", text);
        m_keys = DeriveKeys(m_roomKey, hostNonce, guestNonce);
        m_haveKeys = true;
        m_step = Step::AwaitProof;
        // The guest proves first; the host answers only to a guest that knows the code.
        if (!m_status.host)
        {
            const Tag proof = ProofOf(m_keys, false);
            Send(MessageType::Proof, std::vector<uint8_t>(proof.begin(), proof.end()));
        }
    }

    void Lobby::HandleProof(const Received& frame)
    {
        const bool fromHost = !m_status.host;
        const Tag expected = ProofOf(m_keys, fromHost);
        uint8_t difference = 0;
        if (frame.payload.size() == expected.size())
            for (size_t i = 0; i < expected.size(); ++i)
                difference |= uint8_t(expected[i] ^ frame.payload[i]);
        else
            difference = 1;
        if (frame.type != MessageType::Proof || difference != 0)
        {
            Fail(Error::WrongCode);
            return;
        }
        if (m_status.host)
        {
            const Tag proof = ProofOf(m_keys, true);
            Send(MessageType::Proof, std::vector<uint8_t>(proof.begin(), proof.end()));
        }
        m_step = Step::Room;
        m_status.state = State::InRoom;
        m_status.lastRefusal = {};
        m_nextPing = Now();
        m_pingAt.reset();
        m_status.stalled = false;
        m_saveCrossed = false;
        m_testSamples.clear();
        SDL_Log("[online] %s in the room%s", m_status.host ? "guest" : "host", After(m_openedAt).c_str());
        SendRoomOpening();
    }

    void Lobby::HandleRoom(const Received& frame)
    {
        bool ok = true;
        switch (frame.type)
        {
        case MessageType::Player:
        {
            Player player;
            ok = Decode(frame.payload, player);
            if (ok)
            {
                m_status.remote = std::move(player);
                m_status.haveRemote = true;
            }
            break;
        }
        case MessageType::Settings:
            // Again when the host starts from its game's menu: the save it goes with replaces the first one.
            ok = !m_status.host && Decode(frame.payload, m_status.settings);
            m_status.haveSettings = ok;
            m_status.save.clear();
            m_status.saveReceived = 0;
            break;
        case MessageType::SaveChunk:
        {
            SaveChunk chunk;
            ok = !m_status.host && m_status.haveSettings && Decode(frame.payload, chunk) &&
                 m_status.saveReceived + chunk.bytes.size() <= m_status.settings.saveBytes;
            if (!ok)
                break;
            if (chunk.offset == 0)
            {
                ok = m_status.save.size() < m_status.settings.saveFiles;
                if (ok)
                    m_status.save.push_back({ chunk.file, {} });
            }
            else
                ok = !m_status.save.empty() && m_status.save.back().path == chunk.file &&
                     m_status.save.back().bytes.size() == chunk.offset;
            if (ok)
            {
                auto& bytes = m_status.save.back().bytes;
                bytes.insert(bytes.end(), chunk.bytes.begin(), chunk.bytes.end());
                m_status.saveReceived += uint32_t(chunk.bytes.size());
            }
            break;
        }
        case MessageType::Ping:
            ok = frame.payload.size() == 8;
            if (ok)
                Send(MessageType::Pong, frame.payload);
            break;
        case MessageType::Pong:
        {
            Reader r(frame.payload);
            const uint64_t stamp = r.U64();
            ok = r.AtEnd() && stamp <= Now();
            if (ok)
                m_pingAt.reset();
            // A ping sent before the save crossed waited behind it: its round trip is the transfer's, not the link's.
            if (ok && m_saveCrossed && stamp >= m_testStart)
            {
                const double sample = double(Now() - stamp);
                m_status.rttMs = m_status.rttMs < 0 ? sample : 0.75 * m_status.rttMs + 0.25 * sample;
                if (!m_status.testDone && m_testSamples.size() < 1000)
                    m_testSamples.push_back(sample);
                const uint8_t fps = m_status.host ? m_hostOptions.settings.fpsLimit
                                                  : (m_status.haveSettings ? m_status.settings.fpsLimit : 30);
                m_status.inputDelay = InputDelayFor(m_status.rttMs, 1000.0 / fps);
                if (Now() >= m_nextRttLog)
                {
                    SDL_Log("[online] round trip %.0f ms (last %.0f ms), input delay %u frames", m_status.rttMs, sample,
                        m_status.inputDelay);
                    m_nextRttLog = Now() + RttLogEveryMs;
                }
            }
            break;
        }
        case MessageType::Ready:
            ok = frame.payload.size() == 1 && frame.payload[0] <= 1;
            if (ok && m_status.remoteReady != (frame.payload[0] == 1))
            {
                m_status.remoteReady = frame.payload[0] == 1;
                SDL_Log("[online] the other player is %s", m_status.remoteReady ? "ready" : "no longer ready");
            }
            break;
        case MessageType::Start:
        {
            Start start;
            const bool wholeSave = m_status.haveSettings && m_status.saveReceived == m_status.settings.saveBytes &&
                                   m_status.save.size() == m_status.settings.saveFiles;
            ok = !m_status.host && wholeSave && Decode(frame.payload, start);
            if (ok)
            {
                m_status.start = start;
                m_status.inputDelay = start.inputDelay;
                m_guestStartAt = Now() + UdpStream::MaxRto;
                SDL_Log("[online] the host starts: input delay %u frames, round trip %.0f ms", start.inputDelay,
                    m_status.rttMs);
                return;
            }
            break;
        }
        case MessageType::Bye: Fail(Error::Left); return;
        default: ok = false;
        }
        if (!ok)
        {
            SendBye(ByeReason::Protocol);
            Flush();
            Fail(Error::Broken);
        }
    }

    void Lobby::Handle(Received frame)
    {
        if (m_receiveSequence == std::numeric_limits<uint32_t>::max() || frame.sequence != m_receiveSequence++)
        {
            Fail(Error::Broken);
            return;
        }
        if (m_step != Step::AwaitHello && !OpenFrame(frame, m_keys, !m_status.host))
        {
            if (m_step == Step::AwaitProof)
                Fail(Error::WrongCode);
            else
                Fail(Error::Broken);
            return;
        }
        switch (m_step)
        {
        case Step::AwaitHello:
            // The host may answer a guest it refuses with an unauthenticated Bye right after its hello.
            HandleHello(frame);
            break;
        case Step::AwaitProof: HandleProof(frame); break;
        case Step::Room: HandleRoom(frame); break;
        }
    }

    bool Lobby::ReadAll()
    {
        if (!m_stream)
            return true;
        const auto bytes = m_stream->Read();
        m_reader.Feed(bytes);
        while (m_stream && !m_failure)
        {
            auto frame = m_reader.Next();
            if (!frame)
                break;
            Handle(*frame);
        }
        if (!m_failure && m_reader.Broken())
            Fail(Error::Broken);
        return true;
    }

    void Lobby::Discover(uint64_t now)
    {
        if (!m_punch)
            return;
        if (!m_stunSilent && !m_probes.empty() && m_status.mapped.v4.ip.empty() && m_status.mapped.v6.ip.empty() &&
            std::all_of(m_probes.begin(), m_probes.end(),
                [&](const Probe& probe) { return probe.attempts >= 3 && now >= probe.next; }))
        {
            m_stunSilent = true;
            SDL_Log("[online] public address (STUN): no answer from %zu servers", m_probes.size());
        }
        const auto servers = m_discovery.StunServers();
        if (m_probes.empty() && !servers.empty())
            for (const auto& server : servers)
            {
                Probe probe{};
                probe.server = server;
                if (RandomBytes(probe.id)) // a probe without an id is left out: the room works without it
                    m_probes.push_back(probe);
            }
        for (auto& probe : m_probes)
        {
            if (probe.attempts >= 3 && now >= probe.next + 20000 && RandomBytes(probe.id))
                probe.attempts = 0;
            if (probe.attempts < 3 && now >= probe.next)
            {
                m_io->Send(m_socket, stun::BindingRequest(probe.id), probe.server);
                probe.next = now + 500;
                ++probe.attempts;
            }
        }
    }

    void Lobby::Connected(uint64_t now)
    {
        m_connected = true;
        if (!m_status.host)
            m_discovery.Close();
        m_status.endpoint = m_punch->Peer();
        m_status.peer = m_status.endpoint.ip;
        m_status.state = State::Greeting;
        m_status.path = PathOf(m_status.endpoint, m_punch->Tunneled());
        SDL_Log("[online] connected%s, path: %s", After(m_openedAt).c_str(), m_status.path.c_str());
        m_startedAt = now;
        m_stream = std::make_unique<UdpStream>(now, m_punch->StreamKey(m_status.host),
            m_punch->StreamKey(!m_status.host), [this](auto bytes) { m_io->Send(m_socket, bytes, m_status.endpoint); });
        if (m_status.host)
        {
            if (!RandomBytes(m_mine.nonce))
                Fail(Error::Broken);
        }
        else
            Send(MessageType::Hello, Encode(m_mine));
    }

    void Lobby::Poll()
    {
        if (m_socket == net::Invalid)
            return;
        const uint64_t now = Now();
        Discover(now);
        m_punch->Poll(now);
        // Bound work per window tick, even if a stranger floods the socket.
        for (size_t packets = 0; packets < 256; ++packets)
        {
            uint8_t buffer[2048];
            net::Endpoint from;
            const long got = m_io->Receive(m_socket, buffer, sizeof buffer, from);
            if (got == -1)
                break;
            if (got < 0) // Windows: a packet too big, or an earlier send that found no one; the next ones still wait
                continue;
            const auto packet = std::span(buffer, size_t(got));
            bool stunAnswer = false;
            for (const auto& probe : m_probes)
                if (from == probe.server)
                {
                    stun::Endpoint mapped;
                    if (stun::ParseBindingResponse(packet, probe.id, mapped))
                    {
                        auto& seen = mapped.ip.find(':') == std::string::npos ? m_status.mapped.v4 : m_status.mapped.v6;
                        if (seen.ip != mapped.ip || seen.port != mapped.port)
                        {
                            seen = mapped;
                            SDL_Log("[online] public address (STUN): %s found%s",
                                mapped.ip.find(':') == std::string::npos ? "IPv4"
                                : net::Ipv6Tunnel(mapped.ip)             ? "IPv6, a tunnel's (Teredo or 6to4)"
                                                                         : "IPv6",
                                After(m_openedAt).c_str());
                        }
                        stunAnswer = true;
                        break;
                    }
                }
            if (stunAnswer)
                continue;
            const bool other = m_connected && from != m_status.endpoint;
            const bool full = m_status.host && other && m_knockAt && m_stream && m_stream->LastHeard() >= m_knockAt;
            const ByeReason refuse = full ? ByeReason::Full : ByeReason(0);
            if (m_punch->Receive(from, packet, now, refuse))
            {
                if (!m_connected && m_punch->Connected())
                    Connected(now);
                continue;
            }
            if (m_stream && from == m_status.endpoint)
                m_stream->Receive(packet, now);
        }
        if (const ByeReason refused = m_punch->Refused(); refused != ByeReason(0))
        {
            End(refused == ByeReason::Full ? Error::RoomFull : Error::WrongCode);
            return;
        }
        // Someone else with the code knocks while a guest is in: the room is full only if that guest still answers.
        // One gone without its goodbye (a lost Bye, a crashed launcher) would hold it until its silence timeout.
        if (m_punch->TakeKnock() && m_status.host && m_connected && !m_knockAt)
            m_knockAt = now;
        if (m_knockAt && m_stream)
        {
            const bool answered = m_stream->LastHeard() >= m_knockAt;
            if (!answered && now - m_knockAt >= StalledMs)
            {
                SDL_Log("[online] the guest stopped answering and another one knocks: the room opens again");
                Fail(Error::Timeout);
                return;
            }
            if (answered && now - m_knockAt >= Punch::TimeoutMs) // the next knock is checked again
                m_knockAt = 0;
        }
        if (!m_stream)
        {
            if (m_punch->Expired(now))
            {
                SDL_Log("[online] no path to the host after 10 s");
                End(Error::CannotConnect);
            }
            return;
        }
        m_stream->Poll(now);
        ReadAll();
        if (!m_stream)
            return;
        if (m_failure)
        {
            Flush();
            if (m_stream && (m_stream->Drained() || m_stream->Closed()))
            {
                const auto [error, mismatch] = *m_failure;
                DropGuest(error, mismatch);
            }
            return;
        }
        if (m_stream->Closed())
        {
            Fail(Error::Timeout);
            return;
        }
        if (m_status.state == State::Greeting && now - m_startedAt >= ConnectTimeoutMs)
        {
            Fail(Error::Timeout);
            return;
        }
        if (m_status.state == State::InRoom && !m_saveCrossed && SaveCrossed())
        {
            m_saveCrossed = true;
            m_testStart = now;
            m_nextPing = now;
            m_status.rttMs = -1;
            SDL_Log("[online] the host's save has crossed%s", After(m_startedAt).c_str());
        }
        if (m_status.state == State::InRoom && !m_startQueued && !m_guestStartAt && !m_pingAt && now >= m_nextPing)
        {
            Writer w;
            w.U64(now);
            Send(MessageType::Ping, w.Bytes());
            m_pingAt = now;
            const bool testing = m_saveCrossed && !m_status.testDone && now - m_testStart < TestMs;
            m_nextPing = now + (testing ? TestPingEveryMs : PingEveryMs);
            if (m_saveCrossed && !testing && !m_status.testDone)
                FinishTest();
        }
        // Before the save has crossed, a ping waits behind it: only the time since the crossing counts.
        const bool stalled = m_status.state == State::InRoom && m_saveCrossed && m_pingAt &&
                             now - std::max(*m_pingAt, m_testStart) >= StalledMs;
        if (stalled != m_status.stalled)
        {
            m_status.stalled = stalled;
            SDL_Log(
                "[online] %s", stalled ? "no answer for 3 s: the connection is stuck" : "the connection answers again");
        }
        Flush();
        if (m_stream && ((m_startQueued && m_stream->Drained()) || (m_guestStartAt && now >= m_guestStartAt)))
        {
            m_status.state = State::Started;
            CloseConnection();
            m_io->Release(m_socket);
            m_socket = net::Invalid;
            m_discovery.Close();
        }
    }
}
