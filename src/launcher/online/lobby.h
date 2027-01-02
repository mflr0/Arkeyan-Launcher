#pragma once

// The online room (docs/online.md): the host opens it on a port, one guest joins with the room code; both
// see each other's profile and figures, the round trip and the input delay, and the host's settings and save go to the
// guest. Each player says Ready; the host starts, and both launchers then start the game with what the room agreed
// (online/session_launch.h). Polled from the window's loop: nothing here waits.
#include "launcher/online/lobby_protocol.h"
#include "launcher/online/net_socket.h"
#include "launcher/online/udp_stream.h"
#include "launcher/online/punch.h"
#include "launcher/online/discovery.h"
#include "launcher/online/stun.h"
#include <memory>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace online
{
    struct SaveFile
    {
        std::string path; // relative, '/'-separated (SafeSavePath)
        std::vector<uint8_t> bytes;
    };

    struct HostOptions
    {
        uint16_t port = DefaultPort;
        Hello hello; // this launcher and its game (host and nonce are filled in)
        Player player;
        Settings settings; // saveBytes and saveFiles are filled in from `save`
        std::vector<SaveFile> save;
        RoomSecret
            secret{}; // the room code's secret; all zeros draws a fresh one ("Play together again" keeps the last)
        bool discover = true;
    };

    struct JoinOptions
    {
        std::string address; // as pasted: "host:port"
        Hello hello;
        Player player;
        bool discover = true;
    };

    enum class State
    {
        Idle,
        Waiting,    // host: the room is open, nobody in it
        Connecting, // guest: reaching the host
        Greeting,   // hellos and proofs
        InRoom,
        Started,    // both start the game: Status::start holds what they agreed
        Ended,      // Status::error says why
    };

    enum class Error
    {
        None,
        PortInUse,     // host: the port cannot be opened
        CodeRequired,  // an address without the room secret
        BadAddress,    // guest: the address is not one
        CannotConnect, // guest: nothing answered there
        Timeout,       // the other side stopped answering
        Mismatch,      // not the same game, disc, version or system: Status::mismatch
        WrongCode,
        RoomFull,
        Left,   // the other player left
        Broken, // malformed or unexpected messages
    };

    // A guest the host turned away while its room stays open (for the room's notice).
    struct Refusal
    {
        Error error = Error::None;
        Mismatch mismatch = Mismatch::None;
        std::string peer;
        uint64_t atMs = 0;
    };

    struct Status
    {
        State state = State::Idle;
        Error error = Error::None;
        Mismatch mismatch = Mismatch::None;
        bool host = false;
        std::string peer; // the reached endpoint, kept local for the game
        // For the logs: the room's mark, the same on both sides and made from the hellos' random numbers alone, and how
        // the other player is reached ("lan", "ipv4", "ipv6", "tunnel").
        std::string mark, path;
        net::Endpoint endpoint;
        uint16_t localPort = 0;
        stun::Result mapped;
        Hello remoteHello;
        bool haveRemote = false;
        Player remote;
        bool localReady = false, remoteReady = false;
        double rttMs = -1; // -1 until the first pong
        // The connection test: ten seconds of ten pings a second once both players are in and the host's save has
        // crossed (the pings wait behind it, and a slow uplink queues it), then the median round trip, its jitter (the
        // 90th percentile above the median) and whether the test is over. rttMs too waits for the save.
        double testRttMs = -1, testJitterMs = 0;
        uint32_t testSamples = 0;
        bool testDone = false;
        uint8_t inputDelay = 2;
        // A ping unanswered for StalledMs once the save has crossed: the link is stuck, and the room says so instead
        // of showing what it last heard.
        bool stalled = false;
        // The guest's copy of the host's settings and save (the host's own are its options).
        bool haveSettings = false;
        Settings settings;
        uint32_t saveReceived = 0; // bytes
        std::vector<SaveFile> save;
        Refusal lastRefusal;
        Start start; // State::Started
        bool CanStart() const; // host: both ready, the guest has the save
    };

    class Lobby
    {
    public:
        using Clock = std::function<uint64_t()>; // milliseconds, increasing
        static constexpr uint64_t ConnectTimeoutMs = 10000;
        static constexpr uint64_t SilenceTimeoutMs = 15000; // no byte at all from the other side
        static constexpr uint64_t PingEveryMs = 1000;
        static constexpr uint64_t RttLogEveryMs = 10000;
        static constexpr uint64_t TestMs = 10000, TestPingEveryMs = 100;
        static constexpr uint64_t StalledMs = 3000;

        explicit Lobby(Clock clock = {}, std::shared_ptr<net::DatagramIo> io = {});
        ~Lobby();
        Lobby(const Lobby&) = delete;
        Lobby& operator=(const Lobby&) = delete;

        bool Host(HostOptions options);
        bool Join(JoinOptions options);
        // The local player's figures or profile changed: sent again, and this side is no longer ready.
        bool UpdatePlayer(const Player& player);
        // Host only, in the room: the save, the settings and the figures as they are now, sent again if they changed since
        // the room opened. Nobody has to say Ready again: the host starts right after, and the guest gets both in order.
        void Refresh(const Player& player, Settings settings, std::vector<SaveFile> save);
        void SetReady(bool ready);
        // Host only, when Status::CanStart(): tells the guest and moves both to State::Started.
        bool StartGame();
        void Leave();
        void Poll();
        const Status& Get() const { return m_status; }
        const RoomSecret& Secret() const { return m_secret; }
        // The host: a room code shown for this room, so a guest with its addresses and another secret is told at once.
        void Published(std::string_view code);
        void ResolveTunnel(const std::string& address, uint16_t port) { m_discovery.ResolveTunnel(address, port); }
        net::Endpoint Tunnel() { return m_discovery.Tunnel(); }

    private:
        enum class Step
        {
            AwaitHello,
            AwaitProof,
            Room,
        };
        void Send(MessageType type, const std::vector<uint8_t>& payload);
        void SendBye(ByeReason reason);
        void Flush();
        bool ReadAll();
        void Handle(Received frame);
        void HandleHello(const Received& frame);
        void HandleProof(const Received& frame);
        void HandleRoom(const Received& frame);
        void SendRoomOpening();
        void DropGuest(Error error, Mismatch mismatch = Mismatch::None);
        // A new hole punch; false (the room ended) when it got no random nonce.
        bool NewPunch(bool host);
        void End(Error error, Mismatch mismatch = Mismatch::None);
        // The host turns the guest away and keeps its room open; the guest ends.
        void Fail(Error error, Mismatch mismatch = Mismatch::None);
        void CloseConnection();
        uint64_t Now() const;
        std::string MismatchDetail(Mismatch mismatch) const; // both sides' values, for the log
        std::string After(uint64_t since) const; // " after 1.2 s", for the log

        RoomSecret m_secret{};
        CipherKey m_roomKey{}; // RoomKey(m_secret)
        Clock m_clock;
        std::shared_ptr<net::DatagramIo> m_io;
        Status m_status;
        HostOptions m_hostOptions;
        JoinOptions m_joinOptions;
        Hello m_mine;
        Player m_player;
        net::Handle m_socket = net::Invalid;
        std::unique_ptr<UdpStream> m_stream;
        std::unique_ptr<Punch> m_punch;
        std::vector<uint64_t> m_rooms; // see Punch::Rooms
        Discovery m_discovery;
        struct Probe
        {
            stun::Id id;
            net::Endpoint server;
            uint64_t next = 0;
            int attempts = 0;
        };
        std::vector<Probe> m_probes;
        uint64_t m_openedAt = 0; // Host or Join, for the log's times
        bool m_stunSilent = false; // "no answer" is in the log
        bool m_startQueued = false;
        std::optional<std::pair<Error, Mismatch>> m_failure;
        uint64_t m_guestStartAt = 0;
        void Discover(uint64_t now);
        void Connected(uint64_t now);
        bool m_connected = false;
        uint64_t m_knockAt = 0; // host: when someone else with the code knocked while a guest is in
        FrameReader m_reader;
        std::vector<uint8_t> m_out;
        size_t m_outStart = 0;
        Keys m_keys{};
        bool m_haveKeys = false;
        uint32_t m_sendSequence = 0, m_receiveSequence = 0;
        Step m_step = Step::AwaitHello;
        uint64_t m_startedAt = 0, m_nextPing = 0, m_nextRttLog = 0, m_testStart = 0;
        // The ping in flight: one at a time, or on a slow link they queue in the stream in front of Ready and Start.
        std::optional<uint64_t> m_pingAt;
        bool m_saveCrossed = false;
        uint64_t m_openingEnd = 0; // the host: the stream's byte count once the room's opening (with the save) is in
        std::vector<double> m_testSamples;
        bool SaveCrossed() const;
        void FinishTest();
    };

    // How a peer is reached, from its address (Status::path).
    std::string PathOf(const net::Endpoint& peer, bool tunnel);

    // What went wrong, in words, for the log.
    const char* ErrorName(Error error);

    // A fresh random secret, nonce or session key from the system's generator; false when it gives none (the room
    // then does not open).
    [[nodiscard]] bool RandomBytes(std::span<uint8_t> out);
    // The source RandomBytes reads (shared/secure_random.h); tests swap it for one that fails.
    extern bool (*g_randomSource)(std::span<uint8_t> out);
}
