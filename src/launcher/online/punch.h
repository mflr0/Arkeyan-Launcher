#pragma once

#include "launcher/online/net_socket.h"
#include "launcher/online/lobby_protocol.h"
#include <functional>
#include <utility>

namespace online
{
    class Punch
    {
    public:
        using Send = std::function<void(const net::Endpoint&, std::span<const uint8_t>)>;
        using Tunnel = std::function<bool(const net::Endpoint&)>; // net::TunnelRoute, or a test's stand-in
        // The guest's head start for direct paths over an IPv6 tunnel that answers first.
        static constexpr uint64_t EveryMs = 100, TimeoutMs = 10000, TunnelGraceMs = 2000;
        Punch(const CipherKey& roomKey, bool host, uint64_t now, Send send, Tunnel tunnel = {});
        // False when the system gave no random bytes for its nonce: it must not be used.
        bool Ready() const { return m_ready; }
        void Add(const std::vector<net::Endpoint>& candidates, uint64_t now);
        void Poll(uint64_t now);
        bool Receive(
            const net::Endpoint& from, std::span<const uint8_t> packet, uint64_t now, ByeReason refusal = ByeReason(0));
        bool Connected() const { return !m_peer.ip.empty(); }
        bool Expired(uint64_t now) const { return !m_host && !Connected() && now - m_started >= TimeoutMs; }
        ByeReason Refused() const { return m_refused; } // Full, or Code (the host's code has another secret)
        // Someone else with the code probed while a guest is in; cleared by the call.
        bool TakeKnock() { return std::exchange(m_knock, false); }
        // The host: the RoomId of each code shown for this room; the guest: its code's. A host answers a guest whose
        // code has another secret only for these, so another launcher at the same LAN address never says the code is
        // wrong.
        void Rooms(std::vector<uint64_t> rooms) { m_rooms = std::move(rooms); }
        const net::Endpoint& Peer() const { return m_peer; }
        bool Tunneled() const { return m_tunneled; } // the path goes through an IPv6 tunnel
        CipherKey StreamKey(bool fromHost) const;

    private:
        using SessionKey = std::array<uint8_t, 16>;
        void Emit(const net::Endpoint& to, uint8_t type, const SessionKey& echoed);
        bool WrongCode(const net::Endpoint& from, std::span<const uint8_t> packet, uint64_t now);
        using Candidate = std::pair<net::Endpoint, uint64_t>;
        // Kept separate from the lobby nonces so reconnects cannot accept an earlier stream.
        CipherKey m_key;
        SessionKey m_nonce{}, m_remote{};
        bool m_ready = false;
        bool m_host;
        uint64_t m_started, m_next, m_confirmUntil = 0;
        Send m_send;
        Tunnel m_tunnel;
        bool m_tunneled = false;
        std::vector<Candidate> m_candidates;
        net::Endpoint m_peer;
        ByeReason m_refused = ByeReason(0);
        std::vector<uint64_t> m_rooms;
        int m_wrongCodes = 0;
        bool m_knock = false;
    };
}
