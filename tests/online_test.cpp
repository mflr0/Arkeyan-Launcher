// ArkeyanLauncherTest's checks for the online room (launcher/online/): the messages and their limits, the keyed tags,
// addresses, then whole rooms over the loopback address: a guest that joins, gets the host's settings and save, and both
// start; a wrong room code, another disc, a full room, a guest that leaves, a silent one. Returns the number of failures.
#include "launcher/launcher_log.h"
#include "launcher/online/lobby.h"
#include "launcher/report.h"
#include "shared/cheats.h"
#include "test_env.h"
#include "datagram_fake.h"
#include <algorithm>
#include <limits>
#include "launcher/online/room_code.h"
#include "launcher/online/local_addresses.h"
#include "launcher/online/room_inputs.h"
#include "launcher/online/room_server.h"
#include "launcher/online/stun.h"
#include "launcher/online/session_launch.h"
#include "launcher/ui/collection_model.h"
#include "shared/collection/datadir.h"
#include "shared/collection/save_backup.h"
#include "shared/secure_random.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace online;

namespace
{
    int g_failures = 0;

    // Another secret, one bit apart, when `flip`.
    RoomSecret Flipped(RoomSecret secret, bool flip = true)
    {
        secret.back() ^= uint8_t(flip);
        return secret;
    }

#define ONLINE_EXPECT(condition)                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__, __LINE__, #condition);                                  \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    std::string Hex(std::span<const uint8_t> bytes)
    {
        std::string out;
        char two[3];
        for (const uint8_t b : bytes)
        {
            snprintf(two, sizeof(two), "%02x", b);
            out += two;
        }
        return out;
    }

    std::span<const uint8_t> Bytes(std::string_view text)
    {
        return { reinterpret_cast<const uint8_t*>(text.data()), text.size() };
    }

    Hello SampleHello()
    {
        Hello hello;
        hello.launcherVersion = "0.10.0";
        hello.gameId = "giants";
        hello.xexSha256 = std::string(64, 'a');
        hello.gameVersion = "0.8.16";
        hello.platform = "macos-arm64";
        return hello;
    }

    Player SamplePlayer(const char* pseudo, uint8_t figureByte)
    {
        Player player;
        player.pseudo = pseudo;
        player.xuid = "E0000000000000AB";
        player.color = 3;
        player.picture = { 0x89, 'P', 'N', 'G' };
        Figure figure;
        figure.toyType = 14;
        figure.name = "Spyro";
        figure.dump.assign(FigureDumpBytes, figureByte);
        player.figures.push_back(figure);
        return player;
    }

    void CipherChecks()
    {
        CipherKey key{};
        for (size_t i = 0; i < key.size(); ++i)
            key[i] = uint8_t(i);
        CipherNonce nonce{ 0, 0, 0, 9, 0, 0, 0, 0x4a, 0, 0, 0, 0 };
        // RFC 8439 sections 2.3.2 and 2.4.2.
        ONLINE_EXPECT(Hex(ChaCha20Block(key, nonce, 1)) ==
                      "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
                      "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e");
        nonce[3] = 0;
        const std::string plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
                                  "future, sunscreen would be it.";
        std::vector<uint8_t> bytes(plain.begin(), plain.end());
        ONLINE_EXPECT(ChaCha20Xor(key, nonce, 1, bytes));
        ONLINE_EXPECT(Hex(bytes) == "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b"
                                    "f91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
                                    "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab7793736"
                                    "5af90bbf74a35be6b40b8eedf2785e42874d");
        ONLINE_EXPECT(ChaCha20Xor(key, nonce, 1, bytes) && std::string(bytes.begin(), bytes.end()) == plain);
        ONLINE_EXPECT(!ChaCha20Xor(key, nonce, std::numeric_limits<uint32_t>::max(), bytes));
        ONLINE_EXPECT(std::string(bytes.begin(), bytes.end()) == plain);
    }

    void MessageChecks()
    {
        // RFC 4231, test case 2.
        ONLINE_EXPECT(Hex(HmacSha256(Bytes("Jefe"), Bytes("what do ya want for nothing?"))) ==
                      "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
        // A key longer than a block is hashed first (RFC 4231, test case 6).
        const std::vector<uint8_t> longKey(131, 0xAA);
        ONLINE_EXPECT(Hex(HmacSha256(longKey, Bytes("Test Using Larger Than Block-Size Key - Hash Key First"))) ==
                      "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

        Hello hello = SampleHello();
        hello.host = true;
        hello.crossPlatform = true;
        hello.nonce[5] = 9;
        Hello back;
        ONLINE_EXPECT(Decode(Encode(hello), back) && back.host && back.crossPlatform && back.gameId == "giants" &&
                      back.nonce[5] == 9 && back.platform == "macos-arm64");
        auto truncated = Encode(hello);
        truncated.pop_back();
        ONLINE_EXPECT(!Decode(truncated, back));
        auto longer = Encode(hello);
        longer.push_back(0);
        ONLINE_EXPECT(!Decode(longer, back));
        // A newer protocol is read far enough to say so.
        std::vector<uint8_t> future = { uint8_t(LobbyProtocolVersion + 1), 0, 0xFF };
        ONLINE_EXPECT(Decode(future, back) && back.protocol == LobbyProtocolVersion + 1);

        Player player = SamplePlayer("Kaos", 7), playerBack;
        ONLINE_EXPECT(Decode(Encode(player), playerBack) && playerBack.pseudo == "Kaos" &&
                      playerBack.figures.size() == 1 && playerBack.figures[0].dump[1023] == 7);
        player.xuid = "nothex0000000000";
        ONLINE_EXPECT(!Decode(Encode(player), playerBack));
        player = SamplePlayer("Kaos", 7);
        player.figures[0].dump.resize(1000);
        ONLINE_EXPECT(!Decode(Encode(player), playerBack));
        player = SamplePlayer("Kaos", 7);
        player.figures.assign(MaxFigures + 1, player.figures[0]);
        ONLINE_EXPECT(!Decode(Encode(player), playerBack));

        Settings settings{ 60, "fr", "en", true, uint8_t(cheats::Gold | cheats::Gates), 1234, 2 }, settingsBack;
        ONLINE_EXPECT(Decode(Encode(settings), settingsBack) && settingsBack.fpsLimit == 60 &&
                      settingsBack.language == "fr" && settingsBack.nightmareFromStart && settingsBack.saveFiles == 2 &&
                      settingsBack.cheats == (cheats::Gold | cheats::Gates));
        settings.cheats = 0x40; // a cheat this launcher does not know
        ONLINE_EXPECT(!Decode(Encode(settings), settingsBack));
        settings.cheats = 0;
        settings.fpsLimit = 45;
        ONLINE_EXPECT(!Decode(Encode(settings), settingsBack));

        ONLINE_EXPECT(SafeSavePath("slot0/save.bin") && SafeSavePath("Skylanders Giants.sav"));
        ONLINE_EXPECT(!SafeSavePath("../x") && !SafeSavePath("/etc/x") && !SafeSavePath("a//b") &&
                      !SafeSavePath("a/./b") && !SafeSavePath("a\\b") && !SafeSavePath("") && !SafeSavePath("a/"));
        SaveChunk chunk{ "slot0/save.bin", 10, 8, { 1, 2 } }, chunkBack;
        ONLINE_EXPECT(Decode(Encode(chunk), chunkBack) && chunkBack.offset == 8);
        chunk.offset = 9;
        ONLINE_EXPECT(!Decode(Encode(chunk), chunkBack));
        chunk = { "../x", 2, 0, { 1, 2 } };
        ONLINE_EXPECT(!Decode(Encode(chunk), chunkBack));

        Start start, startBack;
        start.sessionKey[0] = 42;
        start.inputDelay = 3;
        ONLINE_EXPECT(Decode(Encode(start), startBack) && startBack.sessionKey[0] == 42 && startBack.inputDelay == 3);
        start.inputDelay = 9;
        ONLINE_EXPECT(!Decode(Encode(start), startBack));

        Hello a = SampleHello(), b = SampleHello();
        ONLINE_EXPECT(Compare(a, b) == Mismatch::None);
        b.xexSha256[0] = 'b';
        ONLINE_EXPECT(Compare(a, b) == Mismatch::Disc);
        b = SampleHello();
        b.gameId = "ssa";
        ONLINE_EXPECT(Compare(a, b) == Mismatch::Game);
        b = SampleHello();
        b.gameVersion = "0.8.15";
        ONLINE_EXPECT(Compare(a, b) == Mismatch::GameVersion);
        b = SampleHello();
        b.platform = "windows-x64";
        ONLINE_EXPECT(Compare(a, b) == Mismatch::Platform);
        a.crossPlatform = b.crossPlatform = true;
        ONLINE_EXPECT(Compare(a, b) == Mismatch::None);

        Nonce n1{}, n2{};
        n1[0] = 1;
        n2[0] = 2;
        // The room key pinned, since both players must derive the same one.
        const auto hex = [](const CipherKey& key) {
            std::string out;
            for (const uint8_t byte : key)
                out += { "0123456789abcdef"[byte >> 4], "0123456789abcdef"[byte & 15] };
            return out;
        };
        const RoomSecret counting{ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
        ONLINE_EXPECT(hex(RoomKey(counting)) == "df287501c498e03fabffb405d601721930da3eb37b26580f5f9c00f0ead18588");
        ONLINE_EXPECT(RoomKey(counting) != RoomKey(Flipped(counting)));

        const CipherKey r1{ 1 }, r2{ 2 };
        const Keys k1 = DeriveKeys(r1, n1, n2), k2 = DeriveKeys(r1, n1, n2), k3 = DeriveKeys(r2, n1, n2),
                   k4 = DeriveKeys(r1, n2, n1);
        ONLINE_EXPECT(k1.hostToGuest == k2.hostToGuest && k1.hostToGuest != k3.hostToGuest &&
                      k1.hostToGuest != k4.hostToGuest && k1.hostToGuest != k1.guestToHost);
        ONLINE_EXPECT(ProofOf(k1, true) != ProofOf(k1, false));

        // Frames: whole ones out of bytes fed one at a time; the tag binds type, sequence and payload.
        const std::vector<uint8_t> payload = { 1, 2, 3 };
        const auto frame = Frame(MessageType::Ready, 7, payload, &k1, true);
        FrameReader reader;
        int count = 0;
        for (const uint8_t byte : frame)
        {
            reader.Feed(std::span(&byte, 1));
            while (auto got = reader.Next())
            {
                ++count;
                ONLINE_EXPECT(got->type == MessageType::Ready && got->sequence == 7 && got->payload != payload);
                ONLINE_EXPECT(CheckTag(*got, k1.hostToGuest) && !CheckTag(*got, k1.guestToHost));
                got->payload[0] ^= 1;
                ONLINE_EXPECT(!CheckTag(*got, k1.hostToGuest));
                got->payload[0] ^= 1;
                got->sequence++;
                ONLINE_EXPECT(!CheckTag(*got, k1.hostToGuest));
                got->sequence--;
                ONLINE_EXPECT(OpenFrame(*got, k1, true) && got->payload == payload);
            }
        }
        ONLINE_EXPECT(count == 1 && !reader.Broken());
        FrameReader oversized;
        const uint8_t huge[] = { 0xFF, 0xFF, 0xFF, 0x7F, 0 };
        oversized.Feed(huge);
        ONLINE_EXPECT(!oversized.Next() && oversized.Broken());
        FrameReader tiny;
        const uint8_t small[] = { 2, 0, 0, 0, 0, 0 };
        tiny.Feed(small);
        ONLINE_EXPECT(!tiny.Next() && tiny.Broken());

        // Random bytes never crash a decoder (the sanitizers build watches the reads).
        std::srand(5);
        for (int i = 0; i < 20000; ++i)
        {
            std::vector<uint8_t> noise(size_t(std::rand() % 64));
            for (auto& byte : noise)
                byte = uint8_t(std::rand());
            Hello h;
            Player p;
            Settings s;
            SaveChunk c;
            Start st;
            Decode(noise, h);
            Decode(noise, p);
            Decode(noise, s);
            Decode(noise, c);
            Decode(noise, st);
            FrameReader r;
            r.Feed(noise);
            while (r.Next())
            {}
        }

        ONLINE_EXPECT(InputDelayFor(0, 33.3) == 1 && InputDelayFor(60, 33.3) == 2 && InputDelayFor(100, 33.3) == 3 &&
                      InputDelayFor(100, 16.7) == 4 && InputDelayFor(5000, 16.7) == 8);

        std::string host;
        uint16_t port = 0;
        ONLINE_EXPECT(
            net::ParseAddress(" 203.0.113.7:5000 ", 47640, host, port) && host == "203.0.113.7" && port == 5000);
        ONLINE_EXPECT(net::ParseAddress("203.0.113.7", 47640, host, port) && port == 47640);
        ONLINE_EXPECT(
            net::ParseAddress("[2001:db8::1]:6000", 47640, host, port) && host == "2001:db8::1" && port == 6000);
        ONLINE_EXPECT(net::ParseAddress("2001:db8::1", 47640, host, port) && host == "2001:db8::1" && port == 47640);
        ONLINE_EXPECT(net::ParseAddress("my-pc.local:7", 47640, host, port) && host == "my-pc.local" && port == 7);
        ONLINE_EXPECT(!net::ParseAddress("", 1, host, port) && !net::ParseAddress("a:0", 1, host, port) &&
                      !net::ParseAddress("a:70000", 1, host, port) && !net::ParseAddress("a:", 1, host, port) &&
                      !net::ParseAddress("[::1", 1, host, port) && !net::ParseAddress("a b:1", 1, host, port));

        constexpr RoomSecret secret{ 0x98, 0x76, 0x54, 0x32, 0x10, 0xfe, 0xdc, 0xba, 1, 2, 3, 4, 5, 6, 7, 8 };
        RoomSecret decoded{};
        const std::vector<net::Endpoint> one{ { "203.0.113.4", DefaultPort } };
        const std::string shortCode = EncodeRoomCode(one, secret);
        ONLINE_EXPECT(shortCode.size() == 49 && shortCode[4] == '-');
        std::vector<net::Endpoint> endpoints;
        ONLINE_EXPECT(DecodeRoomCode(shortCode, endpoints, decoded) && endpoints == one && decoded == secret);
        const std::vector<net::Endpoint> six{ { "203.0.113.4", 5000 }, { "192.168.1.20", 5000 },
            { "2001:db8::7", 47641 }, { "26.1.2.3", 5000 }, { "100.64.1.2", DefaultPort }, { "2001:db8::8", 6000 } };
        for (size_t count = 1; count <= six.size(); ++count)
        {
            const auto input = std::span(six).first(count);
            const auto code = EncodeRoomCode(input, secret);
            ONLINE_EXPECT(DecodeRoomCode(code, endpoints, decoded) &&
                          endpoints == std::vector<net::Endpoint>(input.begin(), input.end()) && decoded == secret);
            for (size_t i = 0; i < code.size(); ++i)
            {
                if (code[i] == '-')
                    continue;
                auto typo = code;
                typo[i] = code[i] == '0' ? '1' : '0';
                ONLINE_EXPECT(!DecodeRoomCode(typo, endpoints, decoded));
            }
        }
        std::vector<net::Endpoint> allV6;
        for (uint16_t i = 0; i < 6; ++i)
            allV6.push_back({ "2001:db8::" + std::to_string(i + 1), uint16_t(5000 + i) });
        const auto longest = EncodeRoomCode(allV6, secret);
        ONLINE_EXPECT(longest.size() == 259 && DecodeRoomCode(longest, endpoints, decoded) && endpoints == allV6);
        const auto home =
            EncodeRoomCode(std::array{ one.front(), net::Endpoint{ "192.168.1.20", DefaultPort } }, secret);
        ONLINE_EXPECT(home.size() == 54);
        const std::string withPort = EncodeRoomCode(std::array{ net::Endpoint{ "203.0.113.4", 5000 } }, secret);
        ONLINE_EXPECT(withPort.size() == 54);
        const std::string v6 = EncodeRoomCode(std::array{ net::Endpoint{ "2001:db8::7", 47641 } }, secret);
        ONLINE_EXPECT(v6.size() == 74);
        ONLINE_EXPECT(EncodeRoomCode({}, secret).empty());
        auto tooMany = six;
        tooMany.push_back(one.front());
        ONLINE_EXPECT(EncodeRoomCode(tooMany, secret).empty());
        for (const auto invalid :
            { net::Endpoint{ "tunnel.invalid", 1 }, net::Endpoint{ "", 1 }, net::Endpoint{ "203.0.113.4", 0 } })
            ONLINE_EXPECT(EncodeRoomCode(std::array{ invalid }, secret).empty());
        std::string loose;
        for (const char c : shortCode)
            if (c != '-')
                loose += char(c == '0' ? 'o' : c == '1' ? 'l' : (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
        ONLINE_EXPECT(DecodeRoomCode(" " + loose.substr(0, 4) + " " + loose.substr(4) + "\n", endpoints, decoded) &&
                      endpoints == one);
        ONLINE_EXPECT(EncodeRoomCode(one, Flipped(secret)) != shortCode);
        // "2C7C-N1J2-0SC0-7210-6VQT": the same address with a 40-bit secret, a code of launchers before protocol 4.
        for (const auto invalid : { std::string{}, std::string("K7QD-M2XU"), shortCode.substr(1), shortCode + "0000",
                 std::string(209, '0'), std::string(20, 'Z'), std::string("2C7C-N1J2-0SC0-7210-6VQT") })
            ONLINE_EXPECT(!DecodeRoomCode(invalid, endpoints, decoded));
        ONLINE_EXPECT(net::ParseAddress(withPort, DefaultPort, host, port) && host == "203.0.113.4" && port == 5000);
        ONLINE_EXPECT(net::ParseAddress(v6, DefaultPort, host, port) && host == "2001:db8::7" && port == 47641);

        // A PC's pace from its game log: the median of the last "[perf]" lines, and whether the GPU held it back.
        {
            std::string log = "[gpu] boot\n";
            for (int i = 0; i < 30; ++i)
                log +=
                    "[perf] 19.5 fps; frame median 51.0 ms, p95 56.0 ms; per frame: 59 draws taking 0.7 ms, GPU wait "
                    "20.0 ms, present 0.0 ms\n";
            const PerfHint slow = ReadPerfHint(log);
            ONLINE_EXPECT(slow.fps == 20 && slow.gpuBound);
            ONLINE_EXPECT(SessionScale(slow, 2) == 1 && SessionScale(slow, 1) == 0);
            const PerfHint cpu = ReadPerfHint("[perf] 19.0 fps; frame median 52.0 ms, p95 60.0 ms; per frame: 59 draws "
                                              "taking 0.7 ms, GPU wait 2.0 ms, present 0.0 ms\n");
            ONLINE_EXPECT(cpu.fps == 19 && !cpu.gpuBound && SessionScale(cpu, 2) == 0);
            ONLINE_EXPECT(ReadPerfHint("no perf here").fps == 0 && SessionScale({}, 3) == 0);
            Player paced = SamplePlayer("Pace", 3);
            paced.fps = 20;
            paced.gpuBound = true;
            Player back;
            ONLINE_EXPECT(Decode(Encode(paced), back) && back.fps == 20 && back.gpuBound);
        }

        // STUN: the request's header, and the XOR-mapped address of an answer (IPv4, IPv6), the plain one as a fallback.
        const stun::Id id{ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
        const auto request = stun::BindingRequest(id);
        ONLINE_EXPECT(request.size() == 20 && request[0] == 0 && request[1] == 1 && request[2] == 0 &&
                      request[3] == 0 && request[4] == 0x21 && request[5] == 0x12 && request[6] == 0xA4 &&
                      request[7] == 0x42 && request[8] == 1 && request[19] == 12);
        const auto answer = [&](uint16_t type, std::vector<uint8_t> value) {
            std::vector<uint8_t> packet = { 0x01, 0x01, 0, uint8_t(4 + value.size()), 0x21, 0x12, 0xA4, 0x42 };
            packet.insert(packet.end(), id.begin(), id.end());
            packet.push_back(uint8_t(type >> 8));
            packet.push_back(uint8_t(type));
            packet.push_back(0);
            packet.push_back(uint8_t(value.size()));
            packet.insert(packet.end(), value.begin(), value.end());
            return packet;
        };
        stun::Endpoint mapped;
        // 203.0.113.4:5000 XORed with the magic cookie.
        const auto v4 = answer(0x0020, { 0, 1, uint8_t((5000 ^ 0x2112) >> 8), uint8_t((5000 ^ 0x2112) & 0xFF),
                                           0xCB ^ 0x21, 0x00 ^ 0x12, 0x71 ^ 0xA4, 0x04 ^ 0x42 });
        ONLINE_EXPECT(stun::ParseBindingResponse(v4, id, mapped) && mapped.ip == "203.0.113.4" && mapped.port == 5000);
        std::vector<uint8_t> v6Value = { 0, 2, 0x00 ^ 0x21, 0x50 ^ 0x12 };
        const uint8_t address6[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7 };
        const uint8_t key[16] = { 0x21, 0x12, 0xA4, 0x42, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
        for (int i = 0; i < 16; ++i)
            v6Value.push_back(uint8_t(address6[i] ^ key[i]));
        ONLINE_EXPECT(stun::ParseBindingResponse(answer(0x0020, v6Value), id, mapped) && mapped.ip == "2001:db8::7" &&
                      mapped.port == 0x50);
        ONLINE_EXPECT(stun::ParseBindingResponse(answer(0x0001, { 0, 1, 0x13, 0x88, 198, 51, 100, 7 }), id, mapped) &&
                      mapped.ip == "198.51.100.7" && mapped.port == 5000);
        stun::Id other = id;
        other[0] = 9;
        ONLINE_EXPECT(!stun::ParseBindingResponse(v4, other, mapped));
        auto cut = v4;
        cut.resize(cut.size() - 2);
        ONLINE_EXPECT(!stun::ParseBindingResponse(cut, id, mapped));
        auto error = v4;
        error[1] = 0x11;
        ONLINE_EXPECT(!stun::ParseBindingResponse(error, id, mapped));
    }

    // Two rooms' worth of polling on one thread, on a clock the test moves.
    bool realSockets = false;
    struct Room
    {
        std::shared_ptr<net::DatagramIo> io =
            realSockets ? std::make_shared<net::DatagramIo>() : std::make_shared<online_tests::DatagramFake>();
        uint64_t now = 1000;
        bool ticking = false; // each reading of the clock a millisecond later, as a real clock moves during a poll
        Lobby host{ [this] { return ticking ? now++ : now; }, io };
        Lobby guest{ [this] { return ticking ? now++ : now; }, io };
        uint16_t port = 0;
        std::function<void()> extra;

        bool Open(std::vector<SaveFile> save = {}, Hello hello = SampleHello())
        {
            HostOptions options;
            options.discover = false;
            options.hello = hello;
            options.player = SamplePlayer("Host", 1);
            options.settings.fpsLimit = 30;
            options.settings.language = "fr";
            options.save = std::move(save);
            // A port of this test's own, away from the default the player's launcher may hold.
            for (uint16_t candidate = 47700; candidate < 47760; ++candidate)
            {
                options.port = candidate;
                if (host.Host(options))
                {
                    port = candidate;
                    return true;
                }
            }
            return false;
        }

        void Join(Lobby& who, bool wrong = false, Hello hello = SampleHello())
        {
            JoinOptions options;
            options.discover = false;
            options.address =
                EncodeRoomCode(std::array{ net::Endpoint{ "127.0.0.1", port } }, Flipped(host.Secret(), wrong));
            options.hello = hello;
            options.player = SamplePlayer("Guest", 2);
            options.player.xuid = "E0000000000000CD";
            who.Join(options);
        }

        // Polls both until `done` or 3000 rounds (each a few ms of the test clock).
        template <typename Done>
        bool Until(Done done, Lobby* other = nullptr, int rounds = 3000)
        {
            for (int i = 0; i < rounds; ++i)
            {
                if (extra)
                    extra();
                host.Poll();
                guest.Poll();
                if (other)
                    other->Poll();
                if (done())
                    return true;
                now += 5;
                if (realSockets)
                    SDL_Delay(1);
            }
            return false;
        }
    };

    struct WireGuest
    {
        net::Handle socket = net::Invalid;
        FrameReader reader;
        Keys keys;
        std::vector<uint8_t> wire;
        std::unique_ptr<Punch> punch;
        std::unique_ptr<UdpStream> stream;
        Room* room = nullptr;
        ~WireGuest()
        {
            if (room)
                room->extra = {};
            if (room)
                room->io->Release(socket);
        }

        bool Send(const std::vector<uint8_t>& frame)
        {
            if (!stream || !stream->Write(frame))
                return false;
            stream->Poll(room->now);
            return true;
        }

        void Read()
        {
            punch->Poll(room->now);
            for (;;)
            {
                uint8_t bytes[2048];
                net::Endpoint from;
                const long got = room->io->Receive(socket, bytes, sizeof bytes, from);
                if (got < 0)
                    break;
                const auto packet = std::span(bytes, size_t(got));
                if (punch->Receive(from, packet, room->now))
                {
                    if (punch->Connected() && !stream)
                        stream = std::make_unique<UdpStream>(room->now, punch->StreamKey(false), punch->StreamKey(true),
                            [this](auto data) { room->io->Send(socket, data, punch->Peer()); });
                }
                else if (stream && from == punch->Peer())
                    stream->Receive(packet, room->now);
            }
            if (!stream)
                return;
            stream->Poll(room->now);
            const auto bytes = stream->Read();
            wire.insert(wire.end(), bytes.begin(), bytes.end());
            reader.Feed(bytes);
        }

        bool Enter(Room& target, bool wrongProof = false)
        {
            room = &target;
            std::string error;
            socket = room->io->Bind(0, error);
            if (socket == net::Invalid)
                return false;
            punch = std::make_unique<Punch>(RoomKey(room->host.Secret()), false, room->now,
                [this](const auto& to, auto bytes) { room->io->Send(socket, bytes, to); });
            punch->Add({ { "127.0.0.1", room->port } }, room->now);
            room->extra = [this] { Read(); };
            if (!room->Until([&] { return bool(stream); }))
                return false;
            Hello hello = SampleHello();
            if (!RandomBytes(hello.nonce))
                return false;
            if (!Send(Frame(MessageType::Hello, 0, Encode(hello), nullptr)))
                return false;
            std::optional<Received> reply;
            if (!room->Until([&] {
                    reply = reader.Next();
                    return bool(reply);
                }))
                return false;
            Hello hostHello;
            if (reply->type != MessageType::Hello || !Decode(reply->payload, hostHello))
                return false;
            keys = DeriveKeys(RoomKey(Flipped(room->host.Secret(), wrongProof)), hostHello.nonce, hello.nonce);
            const auto proof = ProofOf(keys, false);
            if (!Send(Frame(MessageType::Proof, 1, proof, &keys, false)))
                return false;
            return room->Until([&] {
                return wrongProof ? room->host.Get().state == State::Waiting : room->host.Get().state == State::InRoom;
            });
        }
    };

    void SecurityChecks()
    {
        {
            Room room;
            ONLINE_EXPECT(room.Open());
            const auto secret = room.host.Secret();
            ONLINE_EXPECT(std::any_of(secret.begin() + 5, secret.end(), [](uint8_t byte) { return byte != 0; }));
            ONLINE_EXPECT(room.Open() && room.host.Secret() != secret);
            JoinOptions plain;
            plain.address = "127.0.0.1:" + std::to_string(room.port);
            ONLINE_EXPECT(!room.guest.Join(plain) && room.guest.Get().error == Error::CodeRequired);
            room.host.Poll();
            ONLINE_EXPECT(room.host.Get().state == State::Waiting);
        }
        {
            // Wrong proofs (only a peer with the secret gets this far) turn each away; none pauses the room.
            Room room;
            ONLINE_EXPECT(room.Open());
            for (int attempt = 0; attempt < 5; ++attempt)
            {
                WireGuest guest;
                ONLINE_EXPECT(guest.Enter(room, true));
                ONLINE_EXPECT(room.host.Get().lastRefusal.error == Error::WrongCode);
            }
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
        }
        const std::string saveText = "stand-in save bytes that must stay private";
        for (int attack = 0; attack < 5; ++attack)
        {
            Room room;
            ONLINE_EXPECT(room.Open({ { "slot0/save.bin", std::vector<uint8_t>(saveText.begin(), saveText.end()) } }));
            WireGuest guest;
            if (!guest.Enter(room))
            {
                ONLINE_EXPECT(false);
                continue;
            }
            bool receivedSave = false, receivedPlayer = false, receivedProof = false;
            ONLINE_EXPECT(room.Until([&] {
                guest.Read();
                while (auto frame = guest.reader.Next())
                {
                    ONLINE_EXPECT(OpenFrame(*frame, guest.keys, true));
                    if (frame->type == MessageType::SaveChunk)
                    {
                        SaveChunk chunk;
                        ONLINE_EXPECT(Decode(frame->payload, chunk) &&
                                      std::string(chunk.bytes.begin(), chunk.bytes.end()) == saveText);
                        receivedSave = true;
                    }
                    if (frame->type == MessageType::Player)
                    {
                        Player player;
                        ONLINE_EXPECT(Decode(frame->payload, player) && player.pseudo == "Host");
                        receivedPlayer = true;
                    }
                    if (frame->type == MessageType::Proof)
                    {
                        const auto expected = ProofOf(guest.keys, true);
                        ONLINE_EXPECT(
                            std::equal(frame->payload.begin(), frame->payload.end(), expected.begin(), expected.end()));
                        receivedProof = true;
                    }
                }
                return receivedSave && receivedPlayer && receivedProof;
            }));
            const auto contains = [&](std::string_view plain) {
                return std::search(guest.wire.begin(), guest.wire.end(), plain.begin(), plain.end()) !=
                       guest.wire.end();
            };
            ONLINE_EXPECT(!contains("Host") && !contains(saveText));
            std::vector<uint8_t> payload{ 1 };
            MessageType type = MessageType::Ready;
            if (attack == 2)
            {
                type = MessageType::Player;
                Player large = SamplePlayer("Guest", 2);
                large.pseudo.assign(65, 'x');
                payload = Encode(large);
            }
            else if (attack == 3)
            {
                type = MessageType::SaveChunk;
                payload = Encode(SaveChunk{ "slot0/save.bin", 1, 1, { 2 } });
            }
            else if (attack == 4)
                type = MessageType(255);
            auto frame = Frame(type, 2, payload, &guest.keys, false);
            if (attack == 0)
            {
                frame[9] ^= 1;
                FrameReader check;
                check.Feed(frame);
                auto changed = check.Next();
                ONLINE_EXPECT(changed && !OpenFrame(*changed, guest.keys, false));
            }
            if (attack == 1)
            {
                ONLINE_EXPECT(guest.Send(frame));
                ONLINE_EXPECT(room.Until([&] { return room.host.Get().remoteReady; }));
            }
            ONLINE_EXPECT(guest.Send(frame));
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().state == State::Waiting; }));
            ONLINE_EXPECT(room.host.Get().lastRefusal.error == Error::Broken);
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
        }
    }

    // A 1 Mbit/s uplink with 30 ms each way: the host's 1 MB save takes about 8 s to cross, and the stream keeps its
    // link's queue full meanwhile. The connection test starts once the save has crossed, so it measures the link and
    // not the save's wait (before, most of its ten seconds of pings waited behind the save: seconds of "round trip").
    void SlowLinkChecks()
    {
        Room room;
        auto fake = std::static_pointer_cast<online_tests::DatagramFake>(room.io);
        fake->clock = &room.now;
        fake->bytesPerMs = 125;
        fake->delayMs = 30;
        std::vector<uint8_t> bytes(1024 * 1024);
        for (size_t i = 0; i < bytes.size(); ++i)
            bytes[i] = uint8_t(i * 13);
        ONLINE_EXPECT(room.Open({ { "slot.bin", bytes } }));
        room.Join(room.guest);
        bool earlyRoundTrip = false;
        uint64_t crossedAt = 0;
        ONLINE_EXPECT(room.Until(
            [&] {
                const Status &h = room.host.Get(), &g = room.guest.Get();
                if (g.saveReceived < bytes.size())
                    earlyRoundTrip = earlyRoundTrip || h.rttMs >= 0 || g.rttMs >= 0;
                else if (!crossedAt)
                    crossedAt = room.now;
                return h.testDone && g.testDone;
            },
            nullptr, 8000));
        const Status &h = room.host.Get(), &g = room.guest.Get();
        ONLINE_EXPECT(crossedAt >= 1000 + 7000); // the save took most of the old test's ten seconds
        ONLINE_EXPECT(!earlyRoundTrip);
        ONLINE_EXPECT(h.testSamples >= 50 && g.testSamples >= 50);
        ONLINE_EXPECT(h.testRttMs >= 60 && h.testRttMs < 100 && g.testRttMs >= 60 && g.testRttMs < 100);
        ONLINE_EXPECT(h.inputDelay <= 3 && g.inputDelay <= 3);
    }

    // A few late answers after the connection test lift the running round trip for seconds: the game starts from the
    // test's median, not from them.
    void LateAnswersStartChecks()
    {
        Room room;
        auto fake = std::static_pointer_cast<online_tests::DatagramFake>(room.io);
        fake->clock = &room.now;
        fake->delayMs = 30;
        ONLINE_EXPECT(room.Open());
        room.Join(room.guest);
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().testDone && room.guest.Get().testDone; }, nullptr, 4000));
        const double median = room.host.Get().testRttMs;
        ONLINE_EXPECT(median >= 60 && median < 100);
        fake->delayMs = 150;
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().rttMs > 150; }, nullptr, 4000));
        room.host.SetReady(true);
        room.guest.SetReady(true);
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().CanStart(); }));
        ONLINE_EXPECT(room.host.StartGame());
        ONLINE_EXPECT(room.host.Get().start.inputDelay == InputDelayFor(median, 1000.0 / 30));
        ONLINE_EXPECT(room.host.Get().start.inputDelay < InputDelayFor(room.host.Get().rttMs, 1000.0 / 30));
    }

    void LossyRoomChecks()
    {
        Room room;
        std::static_pointer_cast<online_tests::DatagramFake>(room.io)->impaired = true;
        std::vector<uint8_t> bytes(5 * 1024 * 1024);
        for (size_t i = 0; i < bytes.size(); ++i)
            bytes[i] = uint8_t(i * 31);
        ONLINE_EXPECT(room.Open({ { "slot.bin", bytes } }));
        room.Join(room.guest);
        ONLINE_EXPECT(room.Until(
            [&] {
                return room.guest.Get().saveReceived == bytes.size() && room.host.Get().haveRemote &&
                       room.guest.Get().haveRemote;
            },
            nullptr, 60000));
        const auto localPort = room.guest.Get().localPort;
        ONLINE_EXPECT(!room.guest.Get().save.empty() && room.guest.Get().save[0].bytes == bytes);
        ONLINE_EXPECT(localPort != 0 && room.host.Get().endpoint.port == localPort);
        room.host.SetReady(true);
        room.guest.SetReady(true);
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().CanStart(); }));
        ONLINE_EXPECT(room.host.StartGame());
        ONLINE_EXPECT(room.host.Get().state != State::Started);
        ONLINE_EXPECT(room.Until(
            [&] { return room.host.Get().state == State::Started && room.guest.Get().state == State::Started; }));
        ONLINE_EXPECT(room.host.Get().start.sessionKey == room.guest.Get().start.sessionKey);
        std::string error;
        const auto reboundHost = room.io->Bind(room.port, error), reboundGuest = room.io->Bind(localPort, error);
        ONLINE_EXPECT(reboundHost != net::Invalid && reboundGuest != net::Invalid);
        room.io->Release(reboundHost);
        room.io->Release(reboundGuest);
    }

    // A lossy 32 kbit/s link with 1 s each way: a Ready pressed 20 s after it worsened reaches the other side within
    // seconds (the connection test's pings once piled up in front of it), and a stuck link is said to be stuck.
    void SlowLossyReadyChecks()
    {
        Room room;
        auto fake = std::static_pointer_cast<online_tests::DatagramFake>(room.io);
        fake->clock = &room.now;
        fake->delayMs = 30;
        ONLINE_EXPECT(room.Open({ { "slot.bin", std::vector<uint8_t>(4096, 7) } }));
        room.Join(room.guest);
        ONLINE_EXPECT(room.Until([&] {
            return room.guest.Get().saveReceived == 4096 && room.host.Get().haveRemote && room.guest.Get().haveRemote;
        }));
        // The link worsens once the room is open, as a player's did (round trip from 5 to 77 s).
        fake->impaired = true;
        fake->delayMs = 1000;
        fake->bytesPerMs = 4;
        room.Until([] { return false; }, nullptr, 4000); // 20 s
        room.guest.SetReady(true);
        const uint64_t pressed = room.now;
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().remoteReady; }, nullptr, 12000));
        printf("online: a Ready over a lossy 32 kbit/s link took %llu ms\n", (unsigned long long)(room.now - pressed));
        ONLINE_EXPECT(room.now - pressed < 5000);
        // Without loss a 2 s round trip answers in time; at 12 s both rooms say the link is stuck, until it answers.
        fake->impaired = false;
        fake->bytesPerMs = 125;
        fake->delayMs = 1000;
        ONLINE_EXPECT(room.Until([&] { return !room.host.Get().stalled && !room.guest.Get().stalled; }, nullptr, 4000));
        fake->delayMs = 6000;
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().stalled && room.guest.Get().stalled; }, nullptr, 4000));
        fake->delayMs = 30;
        ONLINE_EXPECT(room.Until([&] { return !room.host.Get().stalled && !room.guest.Get().stalled; }, nullptr, 4000));
        ONLINE_EXPECT(room.host.Get().state == State::InRoom && room.guest.Get().state == State::InRoom);
    }

    void LocalAddressChecks()
    {
        const std::vector<LocalAddress> interfaces{ { "radmin", "", "26.1.2.3" }, { "tailscale0", "", "100.64.1.2" },
            { "zt0", "ZeroTier", "10.30.0.2" }, { "en0", "", "192.168.8.2" }, { "ham0", "Hamachi", "25.2.3.4" } };
        const auto chosen = SelectLocalAddresses(interfaces);
        ONLINE_EXPECT(
            chosen.size() == 4 && chosen[0].address == "192.168.8.2" && NetworkFor(chosen[1]) == LocalNetwork::Radmin &&
            NetworkFor(chosen[2]) == LocalNetwork::Tailscale && NetworkFor(chosen[3]) == LocalNetwork::ZeroTier);
        ONLINE_EXPECT(NetworkFor(interfaces.back()) == LocalNetwork::Hamachi);
        ONLINE_EXPECT(NetworkFor({ "tap0", "", "10.20.0.2" }) == LocalNetwork::Virtual);
        auto bridges = interfaces;
        bridges.resize(1);
        for (const auto name : { "docker0", "br-ab", "veth0", "vmnet1", "vboxnet0", "bridge0", "VirtualBox", "VMware",
                 "Hyper-V", "vEthernet (WSL)", "vEthernet (Default Switch)" })
        {
            bridges.push_back({ name, "", "10.20.0.3" });
            bridges.push_back({ "adapter", name, "10.20.0.4" });
        }
        bridges.push_back({ "down", "", "192.168.8.3", false });
        bridges.push_back({ "lo", "", "127.2.3.4" });
        bridges.push_back({ "link", "", "169.254.1.2" });
        bridges.push_back({ "v6", "", "2001:db8::1" });
        bridges.push_back({ "empty", "", "" });
        bridges.push_back(interfaces.front());
        ONLINE_EXPECT(SelectLocalAddresses(bridges) == std::vector<LocalAddress>{ interfaces.front() });
        const auto preferred = SelectLocalAddresses(interfaces, "192.168.8.2");
        ONLINE_EXPECT(preferred == chosen);
        auto joined = interfaces;
        joined.erase(joined.begin());
        ONLINE_EXPECT(SelectLocalAddresses(joined).size() == 4);
    }

    std::string Variable(const GameLaunch& launch, const std::string& name);

    void ThirdEndpointChecks(const std::filesystem::path& scratch)
    {
        Room room;
        std::static_pointer_cast<online_tests::DatagramFake>(room.io)->address = "192.0.2.44";
        ONLINE_EXPECT(room.Open());
        const std::vector<net::Endpoint> endpoints{ { "192.0.2.1", room.port }, { "2001:db8::1", room.port },
            { "192.0.2.44", room.port } };
        ONLINE_EXPECT(room.guest.Join(
            { EncodeRoomCode(endpoints, room.host.Secret()), SampleHello(), SamplePlayer("Guest", 2), false }));
        ONLINE_EXPECT(room.Until(
            [&] { return room.guest.Get().state == State::InRoom && room.host.Get().state == State::InRoom; }));
        ONLINE_EXPECT(room.guest.Get().endpoint == endpoints[2] && room.guest.Get().peer == endpoints[2].ip);
        ONLINE_EXPECT(room.host.Get().endpoint.port == room.guest.Get().localPort);
        room.host.SetReady(true);
        room.guest.SetReady(true);
        ONLINE_EXPECT(room.Until([&] { return room.host.Get().CanStart(); }));
        ONLINE_EXPECT(room.host.StartGame());
        ONLINE_EXPECT(room.Until(
            [&] { return room.host.Get().state == State::Started && room.guest.Get().state == State::Started; }));
        ONLINE_EXPECT(room.guest.Get().endpoint == endpoints[2] && room.guest.Get().localPort != 0);
        const auto* game = collection::Catalogue::Get().FindGame("giants");
        ONLINE_EXPECT(game);
        if (!game)
            return;
        for (const bool hosting : { true, false })
        {
            const auto& status = hosting ? room.host.Get() : room.guest.Get();
            SessionPlan plan;
            plan.host = hosting;
            plan.hostAddress = status.endpoint.ip;
            plan.peerEndpoint = net::Address(status.endpoint);
            plan.localPort = status.localPort;
            plan.start = status.start;
            if (!hosting)
                plan.start.port = status.endpoint.port;
            plan.hostPlayer = SamplePlayer("Host", 1);
            plan.guestPlayer = SamplePlayer("Guest", 2);
            plan.room = status.mark + " " + status.path;
            GameLaunch launch;
            std::string error;
            ONLINE_EXPECT(status.mark.size() == 8 && status.mark == room.host.Get().mark);
            ONLINE_EXPECT(
                PrepareSession(*game, plan, scratch / (hosting ? "third-host" : "third-guest"), launch, error));
            ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_ROOM") == plan.room);
            if (hosting)
                ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_PEER") == net::Address(room.host.Get().endpoint));
            else
            {
                ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_JOIN") == net::Address(endpoints[2]));
                ONLINE_EXPECT(
                    Variable(launch, "ARKEYAN_NETPLAY_LOCAL_PORT") == std::to_string(room.guest.Get().localPort));
            }
        }
    }

    // A system that gives no secure random bytes: no room opens and none is joined (the room's error, not a crash).
    void NoRandomChecks()
    {
        Room room;
        ONLINE_EXPECT(room.Open());
        g_randomSource = [](std::span<uint8_t>) { return false; };
        Room other;
        ONLINE_EXPECT(!other.Open());
        ONLINE_EXPECT(other.host.Get().state == State::Ended && other.host.Get().error == Error::Broken);
        room.Join(room.guest);
        ONLINE_EXPECT(room.guest.Get().state == State::Ended && room.guest.Get().error == Error::Broken);
        g_randomSource = securerandom::Fill;
    }

    // The launcher's end of the room in the game's menu (online/room_server.h), with a game's end of the test.
    void RoomServerChecks()
    {
        using Lines = std::vector<toyboxlink::Message>;
        RoomServer server;
        int port = 0;
        std::string token;
        const auto connect = [&](const std::string& with, const std::string& game, const std::string& more = {}) {
            const toyboxsocket::Handle handle = toyboxsocket::Connect(port, 1000);
            toyboxsocket::Send(
                handle, toyboxlink::Format({ "hello", { std::to_string(roomlink::Version), with, game } }) + more);
            return handle;
        };
        const auto poll = [&](auto done) {
            Lines all;
            for (int i = 0; i < 300 && !done(all); ++i)
            {
                for (auto& each : server.Poll(uint64_t(i) * 5))
                    all.push_back(std::move(each));
                SDL_Delay(5);
            }
            return all;
        };
        ONLINE_EXPECT(server.Poll(0).empty() && !server.Connected()); // nothing listens before a game starts
        ONLINE_EXPECT(roomlink::ParseAddress(server.Open("ssa"), port, token));
        for (const auto& [with, game] : { std::pair<std::string, std::string>{ "wrong", "ssa" }, { token, "giants" } })
        {
            const auto refused = connect(with, game, toyboxlink::Format({ "host", {} }));
            ONLINE_EXPECT(poll([&](const Lines&) { return toyboxsocket::Wait(&refused, 1, 0) != 0; }).empty());
            ONLINE_EXPECT(!server.Connected());
            toyboxsocket::Close(refused);
        }
        const auto game = connect(token, "ssa",
            toyboxlink::Format({ "host", {} }) + toyboxlink::Format({ "format", { "c" } }) +
                toyboxlink::Format({ "ready", { "2" } }) + toyboxlink::Format({ "join", {} }) +
                toyboxlink::Format({ "ready", { "1" } }) + toyboxlink::Format({ "join", { "ABCD" } }));
        const Lines asked = poll([](const Lines& all) { return all.size() >= 3; });
        ONLINE_EXPECT(server.Connected() && asked.size() == 3 && asked[0].verb == "host" && asked[1].verb == "ready" &&
                      asked[2].verb == "join" && asked[2].fields[0] == "ABCD"); // a verb or a value of its own: dropped
        roomlink::Room room;
        room.state = roomlink::Room::State::Open;
        room.code = "ABCD-EFGH";
        server.Say(room);
        server.Say(room); // the same: not sent twice
        server.Toast("Sam\tis ready");
        toyboxlink::LineBuffer buffer;
        Lines got;
        for (int i = 0; i < 300 && got.size() < 2; ++i)
        {
            char data[1024];
            if (toyboxsocket::Wait(&game, 1, 10) != 0)
                if (const long size = toyboxsocket::Receive(game, data, sizeof data); size > 0)
                    buffer.Append(data, size_t(size));
            std::string line;
            toyboxlink::Message message;
            while (buffer.Next(line))
                if (toyboxlink::Parse(line, message))
                    got.push_back(message);
        }
        roomlink::Room read;
        ONLINE_EXPECT(got.size() == 2 && roomlink::ParseRoom(got[0], read) && read == room && got[1].verb == "toast" &&
                      got[1].fields[0] == "Sam is ready");
        toyboxsocket::Close(game);
        poll([&](const Lines&) { return !server.Connected(); });
        ONLINE_EXPECT(!server.Connected());
        int again = 0;
        std::string other;
        ONLINE_EXPECT(roomlink::ParseAddress(server.Open("ssa"), again, other) && again == port && other != token);
    }

    void RoomChecks()
    {
        {
            // Packets too big for the room, ahead of the guest's: each skipped, not one read per window tick.
            Room room;
            ONLINE_EXPECT(room.Open());
            std::string error;
            const net::Handle stray = room.io->Bind(0, error);
            for (int i = 0; i < 1000; ++i)
                room.io->Send(stray, std::vector<uint8_t>(4000, 1), { "127.0.0.1", room.port });
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until(
                [&] { return room.host.Get().state == State::InRoom && room.guest.Get().state == State::InRoom; },
                nullptr, 800)); // before: one bad packet a poll, 1000 polls
            room.io->Release(stray);
        }
        {
            // The connection test: ten pings a second for ten seconds once both are in, then the median and jitter.
            Room room;
            ONLINE_EXPECT(room.Open());
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until(
                [&] { return room.host.Get().state == State::InRoom && room.guest.Get().state == State::InRoom; }));
            ONLINE_EXPECT(!room.host.Get().testDone);
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().testDone && room.guest.Get().testDone; }));
            ONLINE_EXPECT(room.host.Get().testSamples >= 50 && room.host.Get().testRttMs >= 0);
            ONLINE_EXPECT(ConnectionVerdict(40, 5) == 0 && ConnectionVerdict(120, 20) == 1 &&
                          ConnectionVerdict(200, 30) == 2 && ConnectionVerdict(300, 0) == 3);
        }
        {
            // The clock moves between the start of a poll and the bytes it reads: not a silence.
            Room room;
            room.ticking = true;
            ONLINE_EXPECT(room.Open());
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until(
                [&] { return room.host.Get().state == State::InRoom && room.guest.Get().state == State::InRoom; }));
            ONLINE_EXPECT(room.host.Get().lastRefusal.error == Error::None);
        }
        {
            std::vector<SaveFile> save = { { "slot0/save.bin", std::vector<uint8_t>(150000) },
                { "options.cfg", { 1, 2 } } };
            for (size_t i = 0; i < save[0].bytes.size(); ++i)
                save[0].bytes[i] = uint8_t(i * 7);
            Room room;
            ONLINE_EXPECT(room.Open(save) && room.host.Get().state == State::Waiting);
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] {
                const Status& g = room.guest.Get();
                return g.state == State::InRoom && g.haveRemote && g.saveReceived == 150002 &&
                       room.host.Get().haveRemote && room.host.Get().rttMs >= 0;
            }));
            const Status& g = room.guest.Get();
            ONLINE_EXPECT(g.remote.pseudo == "Host" && room.host.Get().remote.pseudo == "Guest" &&
                          room.host.Get().remote.xuid == "E0000000000000CD");
            ONLINE_EXPECT(g.settings.language == "fr" && g.save.size() == 2 && g.save[0].bytes == save[0].bytes &&
                          g.save[1].path == "options.cfg");
            ONLINE_EXPECT(!room.host.StartGame()); // nobody is ready
            room.host.SetReady(true);
            room.guest.SetReady(true);
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().CanStart() && room.guest.Get().remoteReady; }));
            // A figure changed: that player is no longer ready, and the other side sees the new figure.
            Player changed = SamplePlayer("Guest", 9);
            changed.xuid = "E0000000000000CD";
            room.guest.UpdatePlayer(changed);
            ONLINE_EXPECT(room.Until(
                [&] { return !room.host.Get().remoteReady && room.host.Get().remote.figures[0].dump[0] == 9; }));
            ONLINE_EXPECT(!room.host.StartGame());
            room.guest.SetReady(true);
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().CanStart(); }));
            ONLINE_EXPECT(room.host.StartGame());
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::Started; }));
            ONLINE_EXPECT(room.host.Get().state == State::Started &&
                          room.host.Get().start.sessionKey == room.guest.Get().start.sessionKey &&
                          room.guest.Get().start.port == room.port &&
                          room.host.Get().start.inputDelay == room.guest.Get().start.inputDelay);
            room.host.Leave();
            room.guest.Leave();
            ONLINE_EXPECT(room.host.Get().state != State::Started && room.guest.Get().state != State::Started);
        }
        {
            // The host starts from its game's menu: the save it just wrote replaces the one sent when the room opened, and
            // nobody has to say Ready again.
            Room room;
            ONLINE_EXPECT(room.Open({ { "slot0/save.bin", std::vector<uint8_t>(90000, 1) }, { "old.cfg", { 1 } } }));
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().saveReceived == 90001; }));
            room.host.SetReady(true);
            room.guest.SetReady(true);
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().CanStart(); }));
            Settings settings;
            settings.fpsLimit = 60;
            settings.language = "de";
            room.host.Refresh(
                SamplePlayer("Host", 5), settings, { { "slot0/save.bin", std::vector<uint8_t>(120000, 2) } });
            ONLINE_EXPECT(room.host.Get().CanStart() && room.host.StartGame());
            ONLINE_EXPECT(room.Until(
                [&] { return room.guest.Get().state == State::Started && room.host.Get().state == State::Started; }));
            const Status& g = room.guest.Get();
            ONLINE_EXPECT(g.save.size() == 1 && g.save[0].bytes == std::vector<uint8_t>(120000, 2) &&
                          g.saveReceived == 120000 && g.settings.language == "de" && g.settings.fpsLimit == 60 &&
                          g.remote.figures[0].dump[0] == 5);
        }
        {
            Room room;
            ONLINE_EXPECT(room.Open());
            room.Join(room.guest, true);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::Ended; }));
            ONLINE_EXPECT(room.guest.Get().error == Error::CannotConnect);
            ONLINE_EXPECT(room.host.Get().lastRefusal.error == Error::None);
            ONLINE_EXPECT(room.host.Get().state == State::Waiting);
            // The room stays open: the right code gets in after a wrong one.
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
        }
        {
            Room room;
            ONLINE_EXPECT(room.Open());
            room.host.Published(
                EncodeRoomCode(std::array{ net::Endpoint{ "127.0.0.1", room.port } }, room.host.Secret()));
            const uint64_t start = room.now;
            room.Join(room.guest, true);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::Ended; }));
            ONLINE_EXPECT(room.guest.Get().error == Error::WrongCode && room.now - start < 1000);
            ONLINE_EXPECT(room.host.Get().state == State::Waiting);
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
        }
        {
            Room room;
            ONLINE_EXPECT(room.Open());
            Hello other = SampleHello();
            other.xexSha256 = std::string(64, 'b');
            room.Join(room.guest, false, other);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::Ended; }));
            ONLINE_EXPECT(room.guest.Get().error == Error::Mismatch && room.guest.Get().mismatch == Mismatch::Disc);
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().lastRefusal.mismatch == Mismatch::Disc; }));
        }
        {
            // A host on another protocol: the guest, too, is asked to update, not told the connection failed.
            Room room;
            Hello older = SampleHello();
            older.protocol = LobbyProtocolVersion - 1;
            ONLINE_EXPECT(room.Open({}, older));
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::Ended; }));
            ONLINE_EXPECT(room.guest.Get().error == Error::Mismatch && room.guest.Get().mismatch == Mismatch::Protocol);
        }
        {
            Room room;
            ONLINE_EXPECT(room.Open());
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
            Lobby third([&room] { return room.now; }, room.io);
            room.Join(third);
            ONLINE_EXPECT(room.Until([&] { return third.Get().state == State::Ended; }, &third));
            ONLINE_EXPECT(third.Get().error == Error::RoomFull && room.guest.Get().state == State::InRoom);
            room.guest.Leave();
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().state == State::Waiting; }));
            ONLINE_EXPECT(room.host.Get().lastRefusal.error == Error::Left);
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.host.Get().haveRemote; }));
            ONLINE_EXPECT(room.host.Get().lastRefusal.error == Error::None);
        }
        {
            // The guest vanished without its goodbye (a lost Bye, a crashed launcher) and joins again at once: it
            // gets in, not "the room is full" until the host's link to its old address times out.
            Room room;
            ONLINE_EXPECT(room.Open());
            Lobby gone([&room] { return room.now; }, room.io);
            room.Join(gone);
            ONLINE_EXPECT(
                room.Until([&] { return gone.Get().state == State::InRoom && room.host.Get().haveRemote; }, &gone));
            const uint64_t start = room.now;
            room.Join(room.guest); // `gone` is never polled again
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state != State::Connecting; }));
            ONLINE_EXPECT(room.guest.Get().error == Error::None && room.now - start < UdpStream::SilenceMs / 2);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
        }
        {
            Room room;
            ONLINE_EXPECT(room.Open());
            room.Join(room.guest);
            ONLINE_EXPECT(room.Until([&] { return room.guest.Get().state == State::InRoom; }));
            // The host stops answering (its window froze): the guest gives up after the silence timeout.
            for (int i = 0; i < 40 && room.guest.Get().state == State::InRoom; ++i)
            {
                room.now += 500;
                room.guest.Poll();
            }
            ONLINE_EXPECT(room.guest.Get().state == State::Ended && room.guest.Get().error == Error::Timeout);
        }
        {
            Lobby guest;
            JoinOptions options;
            options.address = "not an address";
            options.hello = SampleHello();
            options.player = SamplePlayer("Guest", 2);
            ONLINE_EXPECT(!guest.Join(options) && guest.Get().error == Error::BadAddress);
        }
    }
}

namespace
{
    std::string ReadText(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    std::string Variable(const GameLaunch& launch, const std::string& name)
    {
        std::string value = "<unset>";
        int count = 0;
        for (const auto& [key, v] : launch.variables)
            if (key == name)
            {
                value = v;
                ++count;
            }
        return count > 1 ? "<twice>" : value;
    }

    void SessionChecks(const std::filesystem::path& scratch)
    {
        namespace fs = std::filesystem;
        const collection::Game* game = collection::Catalogue::Get().FindGame("giants");
        ONLINE_EXPECT(game != nullptr);
        if (!game)
            return;
        size_t p1 = 99, p2 = 99, shared = 99;
        for (size_t i = 0; i < game->seats.size(); ++i)
        {
            if (game->seats[i].player == 1 && p1 == 99)
                p1 = i;
            else if (game->seats[i].player == 2 && p2 == 99)
                p2 = i;
            else if (game->seats[i].player == 0 && shared == 99)
                shared = i;
        }
        ONLINE_EXPECT(p1 != 99 && p2 != 99);

        Player host = SamplePlayer("Host", 1), guest = SamplePlayer("Guest", 2);
        guest.xuid = "E0000000000000CD";
        guest.figures[0].seat = uint8_t(p1); // the guest's own player 1 seat
        Figure onTheirP2 = guest.figures[0];
        onTheirP2.seat = uint8_t(p2); // a guest's own player-2 figure has no place: Player 2 is the guest
        guest.figures.push_back(onTheirP2);
        host.figures[0].seat = uint8_t(p1);
        if (shared != 99)
        {
            Figure item = host.figures[0];
            item.seat = uint8_t(shared);
            host.figures.push_back(item);
            Figure guestItem = guest.figures[0];
            guestItem.seat = uint8_t(shared);
            guest.figures.push_back(guestItem);
        }
        const auto seats = SessionSeats(*game, host, guest);
        ONLINE_EXPECT(seats[p1] == "p1-0.sky" && seats[p2] == "p2-0.sky");
        if (shared != 99)
            ONLINE_EXPECT(seats[shared] == "p1-1.sky");
        ONLINE_EXPECT(std::count_if(seats.begin(), seats.end(), [](const std::string& s) { return !s.empty(); }) ==
                      (shared != 99 ? 3 : 2));

        const fs::path root = scratch / "online-session", realSaves = scratch / "online-real-saves",
                       collectionDir = scratch / "online-collection";
        std::error_code ec;
        fs::remove_all(realSaves, ec);
        fs::remove_all(savebackup::BackupRoot(realSaves), ec);
        fs::remove_all(collectionDir, ec);
        fs::create_directories(realSaves / "slot0");
        fs::create_directories(collectionDir);
        std::ofstream(realSaves / "slot0" / "save.bin", std::ios::binary) << "old save";
        const std::string realPortal = "0 /figures/Spyro.sky\n";
        std::ofstream(realSaves / "portal.txt", std::ios::binary) << realPortal;
        std::ofstream(collectionDir / "Spyro.sky", std::ios::binary) << std::string(FigureDumpBytes, char(1));

        SessionPlan plan;
        plan.host = true;
        plan.peerEndpoint = "198.51.100.7:50000";
        plan.localPort = 50001;
        plan.start.port = 47641;
        plan.start.inputDelay = 3;
        plan.start.sessionKey[0] = 0xAB;
        plan.hostPlayer = host;
        plan.guestPlayer = guest;
        plan.settings.fpsLimit = 60;
        plan.settings.language = "fr";
        plan.save = { { "slot0/save.bin", { 'n', 'e', 'w' } }, { "portal.txt", { '0', '\n' } } };
        plan.localFigureFiles = { datadir::Text(collectionDir / "Spyro.sky") };
        plan.crossPlatform = true;
        GameLaunch launch;
        launch.variables = { { "ARKEYAN_SAVE_DIR", "/elsewhere" }, { "ARKEYAN_PORTAL", "hid" },
            { "ARKEYAN_PORTAL_PLACE", "x" }, { "ARKEYAN_VOICE_LANGUAGE", "de" },
            { "ARKEYAN_NETPLAY_CROSS_PLATFORM", "0" } };
        std::string error;
        ONLINE_EXPECT(PrepareSession(*game, plan, root, launch, error));
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_SAVE_DIR") == datadir::Text(root / "saves"));
        // The player's own choice: the game reads a real portal beside the session's emulated one.
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_PORTAL") == "hid");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_PORTAL_PLACE") == "<unset>" &&
                      Variable(launch, "ARKEYAN_VOICE_LANGUAGE") == "<unset>");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_PLAYER_NAME") == "Host" &&
                      Variable(launch, "ARKEYAN_PLAYER2_NAME") == "Guest" &&
                      Variable(launch, "ARKEYAN_PLAYER2_XUID") == "E0000000000000CD");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_HOST") == "47641" &&
                      Variable(launch, "ARKEYAN_NETPLAY_JOIN") == "<unset>");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_PEER") == "198.51.100.7:50000" &&
                      Variable(launch, "ARKEYAN_NETPLAY_LOCAL_PORT") == "<unset>");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_DELAY") == "3" &&
                      Variable(launch, "ARKEYAN_NETPLAY_FPS") == "60" && Variable(launch, "ARKEYAN_LANGUAGE") == "fr" &&
                      Variable(launch, "ARKEYAN_NETPLAY_SCHEDULE") == "cooperative");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_CROSS_PLATFORM") == "1");
        ONLINE_EXPECT(Variable(launch, "ARKEYAN_NETPLAY_PASSWORD").size() == 32 &&
                      Variable(launch, "ARKEYAN_NETPLAY_PASSWORD").starts_with("ab"));
        ONLINE_EXPECT(ReadText(root / "saves" / "slot0" / "save.bin") == "new");
        ONLINE_EXPECT(ReadText(root / "pictures" / "p2.png").size() == 4);
        // The seats as the game reads them: "<slot> <path>" lines (the stand-in dumps are not real figures, so the
        // launcher's own reader, which reads each figure, would not seat them).
        const std::string portal = ReadText(root / "saves" / "portal.txt");
        const auto line = [&](size_t seat, const char* name) {
            return std::to_string(launcher_ui::SeatFirstSlot(*game, seat)) + " " +
                   datadir::Text(root / "figures" / name) + "\n";
        };
        ONLINE_EXPECT(portal.find(line(p1, "p1-0.sky")) != std::string::npos &&
                      portal.find(line(p2, "p2-0.sky")) != std::string::npos);

        // The game played: the save and the host's figure changed in the session folder.
        std::ofstream(root / "saves" / "slot0" / "save.bin", std::ios::binary | std::ios::trunc) << "played";
        fs::create_directories(root / "saves" / "slot1");
        std::ofstream(root / "saves" / "slot1" / "save.bin", std::ios::binary) << "first save";
        std::ofstream(root / "saves" / "online-ended.txt") << "reason=quit\n";
        std::ofstream(root / "saves" / "online-replay.txt") << "replay\n";
        std::ofstream(root / "figures" / "p1-0.sky", std::ios::binary | std::ios::trunc)
            << std::string(FigureDumpBytes, char(5));
        std::ofstream(root / "figures" / "p2-0.sky", std::ios::binary | std::ios::trunc)
            << std::string(FigureDumpBytes, char(6));
        // The same game running on the real saves (its saves' lock): nothing written back, the session kept for later.
        {
            savebackup::SavesLock held;
            ONLINE_EXPECT(held.Acquire(realSaves));
            ONLINE_EXPECT(!FinishSession(root, realSaves, error));
            ONLINE_EXPECT(ReadText(realSaves / "slot0" / "save.bin") == "old save" && fs::exists(root / "session.txt"));
        }
        ONLINE_EXPECT(FinishSession(root, realSaves, error));
        ONLINE_EXPECT(ReadText(realSaves / "slot0" / "save.bin") == "played");
        ONLINE_EXPECT(ReadText(realSaves / "slot1" / "save.bin") == "first save");
        ONLINE_EXPECT(!fs::exists(realSaves / "online-replay.txt"));
        ONLINE_EXPECT(!fs::exists(realSaves / "online-ended.txt") && ReadText(realSaves / "portal.txt") == realPortal);
        // The save it replaced is a dated backup, the one Restore lists.
        const auto backedUp = [&](const savebackup::Entry& entry) {
            return ReadText(savebackup::BackupRoot(realSaves) / entry.stamp / "slot0" / "save.bin");
        };
        std::vector<savebackup::Entry> backups = savebackup::List(realSaves);
        ONLINE_EXPECT(backups.size() == 1 && backedUp(backups[0]) == "old save");
        ONLINE_EXPECT(ReadText(collectionDir / "Spyro.sky") == std::string(FigureDumpBytes, char(5)));
        ONLINE_EXPECT(!fs::exists(root / "session.txt"));
        ONLINE_EXPECT(FinishSession(root, realSaves, error)); // nothing left to do

        // A second session keeps its own backup beside the first, even within the same second.
        ONLINE_EXPECT(PrepareSession(*game, plan, root, launch, error));
        std::ofstream(root / "saves" / "slot0" / "save.bin", std::ios::binary | std::ios::trunc) << "played twice";
        ONLINE_EXPECT(FinishSession(root, realSaves, error));
        ONLINE_EXPECT(ReadText(realSaves / "slot0" / "save.bin") == "played twice");
        backups = savebackup::List(realSaves);
        ONLINE_EXPECT(backups.size() == 2 && backedUp(backups[0]) == "played" && backedUp(backups[1]) == "old save");

        // The guest: the host's save stays out of its own saves; its own figure goes back.
        plan.host = false;
        plan.hostAddress = "2001:db8::7";
        plan.localFigureFiles = { datadir::Text(collectionDir / "Spyro.sky") };
        plan.crossPlatform = false;
        GameLaunch guestLaunch;
        guestLaunch.variables = { { "ARKEYAN_NETPLAY_CROSS_PLATFORM", "1" } };
        ONLINE_EXPECT(PrepareSession(*game, plan, root, guestLaunch, error));
        ONLINE_EXPECT(Variable(guestLaunch, "ARKEYAN_NETPLAY_JOIN") == "[2001:db8::7]:47641" &&
                      Variable(guestLaunch, "ARKEYAN_NETPLAY_HOST") == "<unset>");
        ONLINE_EXPECT(Variable(guestLaunch, "ARKEYAN_NETPLAY_LOCAL_PORT") == "50001" &&
                      Variable(guestLaunch, "ARKEYAN_NETPLAY_PEER") == "<unset>");
        ONLINE_EXPECT(Variable(guestLaunch, "ARKEYAN_NETPLAY_CROSS_PLATFORM") == "<unset>");
        std::ofstream(root / "saves" / "slot0" / "save.bin", std::ios::binary | std::ios::trunc) << "guest played";
        std::ofstream(root / "figures" / "p2-0.sky", std::ios::binary | std::ios::trunc)
            << std::string(FigureDumpBytes, char(7));
        ONLINE_EXPECT(FinishSession(root, realSaves, error));
        ONLINE_EXPECT(ReadText(realSaves / "slot0" / "save.bin") == "played twice");
        ONLINE_EXPECT(ReadText(collectionDir / "Spyro.sky") == std::string(FigureDumpBytes, char(7)));

        // Swap Force: each player's swapper, both halves, in the two slots of its seat.
        if (const collection::Game* swap = collection::Catalogue::Get().FindGame("swapforce"))
        {
            Player swapHost = SamplePlayer("Host", 1), swapGuest = SamplePlayer("Guest", 2);
            swapHost.figures.resize(1);
            swapGuest.figures.resize(1);
            swapHost.figures[0].seat = swapGuest.figures[0].seat = 0;
            swapHost.figures[0].dump.assign(2 * FigureDumpBytes, 3);
            swapGuest.figures[0].dump.assign(2 * FigureDumpBytes, 4);
            SessionPlan swapPlan = plan;
            swapPlan.hostPlayer = swapHost;
            swapPlan.guestPlayer = swapGuest;
            swapPlan.localFigureFiles.clear();
            GameLaunch swapLaunch;
            ONLINE_EXPECT(PrepareSession(*swap, swapPlan, root, swapLaunch, error));
            const std::string swapPortal = ReadText(root / "saves" / "portal.txt");
            const auto at = [&](int slot, const char* name) {
                return swapPortal.find(std::to_string(slot) + " " + datadir::Text(root / "figures" / name) + "\n") !=
                       std::string::npos;
            };
            ONLINE_EXPECT(
                at(0, "p1-0.sky") && at(1, "p1-0-bottom.sky") && at(2, "p2-0.sky") && at(3, "p2-0-bottom.sky"));
            ONLINE_EXPECT(FinishSession(root, realSaves, error));
        }
        else
            ONLINE_EXPECT(false);

        // "Play online" in the game's F3 menu: the game's id once, then nothing; a stray file is removed too.
        const fs::path saves = scratch / "online-open-saves";
        fs::create_directories(saves);
        ONLINE_EXPECT(TakeOpenOnline(saves).empty());
        std::ofstream(saves / "open-online.txt") << "giants\n";
        ONLINE_EXPECT(TakeOpenOnline(saves) == "giants" && !fs::exists(saves / "open-online.txt"));
        ONLINE_EXPECT(TakeOpenOnline(saves).empty());
        std::ofstream(saves / "open-online.txt") << "../x\n";
        ONLINE_EXPECT(TakeOpenOnline(saves).empty() && !fs::exists(saves / "open-online.txt"));
    }
}

namespace
{
    // The room's lines reach logs/launcher.log, the run before kept as launcher.prev.log.
    void LogFileChecks(const std::filesystem::path& scratch)
    {
        namespace fs = std::filesystem;
        const fs::path folder = scratch / "launcher-log";
        fs::remove_all(folder);
        launcherlog::Start(folder);
        SDL_Log("[online] attempt: first run");
        launcherlog::Start(folder);
        SDL_Log("[online] second run");
        // While the launcher runs; a run without a room does not hide the one before.
        ONLINE_EXPECT(launcherlog::LastOnline(folder).find("first run") != std::string::npos);
        SDL_Log("[online] attempt: third run");
        ONLINE_EXPECT(launcherlog::LastOnline(folder).find("third run") != std::string::npos);
        launcherlog::Stop();
        const auto read = [](const fs::path& path) {
            std::ifstream file(path);
            return std::string(std::istreambuf_iterator<char>(file), {});
        };
        const std::string current = read(folder / "launcher.log"), previous = read(folder / "launcher.prev.log");
        ONLINE_EXPECT(
            current.find("[online] second run") != std::string::npos && current.find("first run") == std::string::npos);
        ONLINE_EXPECT(previous.find("[online] attempt: first run") != std::string::npos);
        ONLINE_EXPECT(launcherlog::LastOnline(scratch / "no-such-folder").empty());
    }

    // Rooms that open, refuse, fail and end, with values that tell who and where the players are: none reaches the
    // launcher's log or the report made from it.
    void LogPrivacyChecks(const std::filesystem::path& scratch)
    {
        namespace fs = std::filesystem;
        const fs::path folder = scratch / "online-privacy";
        fs::remove_all(folder);
        launcherlog::Start(folder);
        SDL_Log("[online] attempt: an older one");
        SDL_Log("[online] attempt: opening a room");
        std::string code;
        const auto visit = [&](Hello hello, bool wrong) {
            Room room;
            std::static_pointer_cast<online_tests::DatagramFake>(room.io)->address = "198.51.100.44";
            ONLINE_EXPECT(room.Open());
            code = EncodeRoomCode(
                std::array{ net::Endpoint{ "198.51.100.44", room.port }, net::Endpoint{ "2001:db8::44", room.port } },
                Flipped(room.host.Secret(), wrong));
            Player player = SamplePlayer("Zebulon", 2);
            player.xuid = "E0000000000000CD";
            ONLINE_EXPECT(room.guest.Join({ code, hello, player, false }));
            room.Until([&] { return room.guest.Get().state == State::InRoom; }, nullptr, 4000);
            room.guest.Leave();
            room.Until([] { return false; }, nullptr, 20);
        };
        visit(SampleHello(), false);
        visit(SampleHello(), true);
        Hello odd = SampleHello();
        odd.gameVersion = "198.51.100.44";
        visit(odd, false);
        Room typo;
        ONLINE_EXPECT(!typo.guest.Join({ code + "X", SampleHello(), SamplePlayer("Zebulon", 2), false }));
        SDL_Log("[online] a system error about 198.51.100.44:50123 and [2001:db8::44]:47640");
        launcherlog::Stop();
        std::ifstream file(folder / "launcher.log");
        const std::string log(std::istreambuf_iterator<char>(file), {});
        launcher_report::Sources sources;
        sources.settingsFile = folder / "launcher.ini";
        sources.runtimeFolder = sources.logFolder = folder;
        const std::string last = launcherlog::LastOnline(folder), report = launcher_report::BuildReport(sources);
        for (const std::string* text : { &log, &last, &report })
        {
            ONLINE_EXPECT(text->find("[online] connected after ") != std::string::npos);
            ONLINE_EXPECT(text->find("[online] you left the room after ") != std::string::npos);
            ONLINE_EXPECT(text->find("game version") != std::string::npos);
            for (const std::string& secret : { std::string("198.51.100"), std::string("2001:db8"), std::string("50123"),
                     std::string("Zebulon"), code, code.substr(0, 14), std::string("E0000000000000CD") })
                ONLINE_EXPECT(text->find(secret) == std::string::npos);
        }
        ONLINE_EXPECT(last.find("an older one") == std::string::npos && log.find("an older one") != std::string::npos);
        ONLINE_EXPECT(PathOf({ "192.168.1.4", 1 }, false) == "lan" && PathOf({ "8.8.8.8", 1 }, false) == "ipv4");
        ONLINE_EXPECT(PathOf({ "fe80::1", 1 }, false) == "lan" && PathOf({ "2600::1", 1 }, false) == "ipv6");
        ONLINE_EXPECT(PathOf({ "2001::1", 1 }, true) == "tunnel");
    }
}

int UdpChecks();
int PortMapChecks(); // tests/portmap_test.cpp

int OnlineChecks(const std::filesystem::path& scratch)
{
    g_failures = 0;
    LogFileChecks(scratch);
    LogPrivacyChecks(scratch);
    CipherChecks();
    MessageChecks();
    g_failures += UdpChecks();
    g_failures += PortMapChecks();
    LocalAddressChecks();
    ThirdEndpointChecks(scratch);
    NoRandomChecks();
    RoomServerChecks();
    RoomChecks();
    SecurityChecks();
    LossyRoomChecks();
    LateAnswersStartChecks();
    SlowLinkChecks();
    SlowLossyReadyChecks();
    std::string error;
    const auto probe = net::BindUdp(0, error);
    if (probe == net::Invalid)
        fprintf(stderr, "SKIP online loopback checks: UDP bind refused: %s\n", error.c_str());
    else
    {
        net::Close(probe);
        realSockets = true;
        RoomChecks();
        SecurityChecks();
    }
    SessionChecks(scratch);
    if (g_failures == 0)
        printf("online room checks: all passed\n");
    return g_failures;
}
