#include "launcher/online/punch.h"
#include "launcher/online/lobby.h"
#include <algorithm>
#include <SDL3/SDL.h>

namespace online
{
    namespace
    {
        // Constant time, so a forger cannot learn a tag byte by byte.
        bool SameTag(std::span<const uint8_t> expected, std::span<const uint8_t> got)
        {
            if (expected.size() < got.size())
                return false;
            uint8_t different = 0;
            for (size_t i = 0; i < got.size(); ++i)
                different |= expected[i] ^ got[i];
            return different == 0;
        }
    }

    Punch::Punch(uint64_t secret, bool host, uint64_t now, Send send, Tunnel tunnel)
        : m_host(host), m_started(now), m_next(now), m_send(std::move(send)), m_tunnel(std::move(tunnel))
    {
        Writer w;
        for (int i = 4; i >= 0; --i)
            w.U8(uint8_t(secret >> (8 * i)));
        constexpr std::string_view label = "arkeyan punch key";
        m_key = HmacSha256(w.Bytes(), { reinterpret_cast<const uint8_t*>(label.data()), label.size() });
        RandomBytes(m_nonce);
    }

    void Punch::Add(const std::vector<net::Endpoint>& candidates, uint64_t now)
    {
        const size_t before = m_candidates.size();
        for (const auto& endpoint : candidates)
            if (m_candidates.size() < 16 && endpoint.port && !net::Resolve(endpoint.ip, endpoint.port, true).empty() &&
                std::none_of(
                    m_candidates.begin(), m_candidates.end(), [&](const auto& c) { return c.first == endpoint; }))
                m_candidates.emplace_back(endpoint, now);
        if (before != m_candidates.size())
            SDL_Log("[online] punching: %zu candidates", m_candidates.size());
    }

    void Punch::Emit(const net::Endpoint& to, uint8_t type, const SessionKey& echoed)
    {
        Writer w;
        w.U32(0x33504b41);
        w.U8(type);
        w.U8(m_host ? 1 : 0);
        w.Raw(m_nonce);
        w.Raw(echoed);
        const auto tag = HmacSha256(m_key, w.Bytes());
        w.Raw(std::span(tag).first(TagBytes));
        m_send(to, w.Bytes());
    }

    void Punch::Poll(uint64_t now)
    {
        if (now < m_next)
            return;
        if (Connected())
        {
            if (now < m_confirmUntil)
                Emit(m_peer, 3, m_remote);
            m_next = now + EveryMs;
            return;
        }
        if (Expired(now))
            return;
        for (const auto& [endpoint, since] : m_candidates)
            if (now - since < TimeoutMs)
            {
                Emit(endpoint, 1, {});
                // Beside the probe, not in it: an older host drops this one and still answers the probe.
                if (!m_host && !m_rooms.empty())
                {
                    Writer w;
                    w.U32(0x33504b41);
                    w.U8(6);
                    w.U8(0);
                    w.Raw(m_nonce);
                    w.U64(m_rooms.front());
                    const auto tag = HmacSha256(m_key, w.Bytes());
                    w.Raw(std::span(tag).first(TagBytes));
                    m_send(endpoint, w.Bytes());
                }
            }
        m_next = now + EveryMs;
    }

    // The guest's code names this room (6, 46 bytes) and its tag fails: the host refuses (7, 22 bytes), keyed by the
    // guest's own nonce and that room's id. Nothing in it comes from the secret, so it gives no offline guess, and it is
    // smaller than the ask and goes only to its sender, so it cannot amplify.
    bool Punch::WrongCode(const net::Endpoint& from, std::span<const uint8_t> packet, uint64_t now)
    {
        Reader r(packet);
        if (r.U32() != 0x33504b41)
            return false;
        const uint8_t type = r.U8(), role = r.U8();
        const auto refusal = [](const SessionKey& nonce, uint64_t room) {
            Writer w;
            w.U32(0x33504b41);
            w.U8(7);
            w.U8(1);
            w.U64(room);
            const auto tag = HmacSha256(nonce, w.Bytes());
            std::vector<uint8_t> out(w.Bytes().begin(), w.Bytes().begin() + 6);
            out.insert(out.end(), tag.begin(), tag.begin() + TagBytes);
            return out;
        };
        if (m_host && type == 6 && role == 0 && packet.size() == 46)
        {
            SessionKey nonce{};
            r.Raw(nonce);
            const uint64_t room = r.U64();
            if (!SameTag(HmacSha256(m_key, packet.first(30)), packet.subspan(30)) &&
                std::find(m_rooms.begin(), m_rooms.end(), room) != m_rooms.end())
                m_send(from, refusal(nonce, room));
            return true;
        }
        if (!m_host && type == 7 && role == 1 && packet.size() == 22)
        {
            // Several, so that one ask damaged on the way (its tag then fails too) does not end the join.
            if (!m_rooms.empty() && !Connected() && !Expired(now) &&
                SameTag(refusal(m_nonce, m_rooms.front()), packet) && ++m_wrongCodes == 3)
                m_refused = ByeReason::Code;
            return true;
        }
        return false;
    }

    bool Punch::Receive(const net::Endpoint& from, std::span<const uint8_t> packet, uint64_t now, ByeReason refusal)
    {
        if (packet.size() == 46 || packet.size() == 22)
            return WrongCode(from, packet, now);
        if (packet.size() != 54)
            return false;
        const auto body = packet.first(38);
        if (!SameTag(HmacSha256(m_key, body), packet.subspan(38)))
            return false;
        Reader r(body);
        if (r.U32() != 0x33504b41)
            return false;
        const uint8_t type = r.U8(), role = r.U8();
        SessionKey nonce{}, echo{};
        r.Raw(nonce);
        r.Raw(echo);
        if (role > 1 || bool(role) == m_host || type < 1 || type > 5)
            return false;
        if (type == 1)
        {
            if (refusal == ByeReason::Full || refusal == ByeReason::Limited)
                Emit(from, refusal == ByeReason::Full ? 4 : 5, nonce);
            else if (!Connected() || from == m_peer)
            {
                Emit(from, 2, nonce);
                if (!m_host && !Connected())
                    Emit(from, 1, {});
            }
            return true;
        }
        if (refusal != ByeReason(0))
            return true;
        if (echo != m_nonce || (!m_host && now - m_started >= TimeoutMs))
            return false;
        if (type == 4 || type == 5)
        {
            if (!Connected())
                m_refused = type == 4 ? ByeReason::Full : ByeReason::Limited;
            return true;
        }
        if (Connected() && (from != m_peer || nonce != m_remote))
            return false;
        // The guest chooses one path so simultaneous IPv4 and IPv6 answers cannot select different peers.
        if ((m_host && type == 2) || (!m_host && type == 3 && !Connected()))
            return true;
        // A tunnel (Teredo) can answer first and then carry every packet through far relays: the guest waits a little
        // for a direct path, still answered every EveryMs, and takes the tunnel only when none comes.
        const bool tunnel = !Connected() && m_tunnel && m_tunnel(from);
        if (!m_host && tunnel && now - m_started < TunnelGraceMs)
            return true;
        if (type == 2)
            Emit(from, 3, nonce);
        if (!Connected())
        {
            m_confirmUntil = now + TimeoutMs;
            m_remote = nonce;
            m_peer = from;
            m_tunneled = tunnel;
            SDL_Log("[online] punched through (%s)", from.ip.find(':') == std::string::npos ? "IPv4"
                                                     : tunnel                               ? "IPv6, through a tunnel"
                                                                                            : "IPv6");
        }
        return true;
    }

    CipherKey Punch::StreamKey(bool fromHost) const
    {
        Writer w;
        w.Text("arkeyan UDP stream");
        w.U8(fromHost ? 1 : 0);
        w.Raw(m_host ? m_nonce : m_remote);
        w.Raw(m_host ? m_remote : m_nonce);
        return HmacSha256(m_key, w.Bytes());
    }
}
