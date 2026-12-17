#pragma once

#include "launcher/online/net_socket.h"
#include <algorithm>
#include <deque>
#include <map>

namespace online_tests
{
    class DatagramFake : public online::net::DatagramIo
    {
    public:
        using Handle = online::net::Handle;
        using Endpoint = online::net::Endpoint;
        bool impaired = false;
        std::string address = "127.0.0.1";
        // A slow link on the test's clock: each socket's uplink sends `bytesPerMs` (28 bytes of headers a datagram),
        // then `delayMs` to the other side. Off while `clock` is null.
        const uint64_t* clock = nullptr;
        uint64_t bytesPerMs = 125, delayMs = 0;
        Handle Bind(uint16_t port, std::string& error) override
        {
            if (!port)
                port = ++m_ephemeral;
            for (const auto& [id, socket] : m_sockets)
                if (socket.port == port)
                {
                    error = "port in use";
                    return online::net::Invalid;
                }
            const Handle handle = ++m_next;
            m_sockets.emplace(handle, Socket{ port, {}, 0 });
            return handle;
        }
        uint16_t Port(Handle handle) override { return m_sockets.at(handle).port; }
        long Receive(Handle handle, uint8_t* bytes, size_t size, Endpoint& from) override
        {
            // The first packet already arrived: a reordered one ahead of it in the queue does not hold it back.
            auto& packets = m_sockets.at(handle).packets;
            const auto arrived =
                std::find_if(packets.begin(), packets.end(), [&](const Packet& p) { return !clock || p.at <= *clock; });
            if (arrived == packets.end())
                return -1;
            auto packet = std::move(*arrived);
            packets.erase(arrived);
            if (packet.bytes.size() > size)
                return -2;
            std::copy(packet.bytes.begin(), packet.bytes.end(), bytes);
            from = packet.from;
            return long(packet.bytes.size());
        }
        long Send(Handle handle, std::span<const uint8_t> bytes, const Endpoint& to) override
        {
            uint64_t at = 0;
            if (clock)
            {
                auto& sender = m_sockets.at(handle);
                sender.linkFree = std::max(*clock, sender.linkFree) + (bytes.size() + 28 + bytesPerMs - 1) / bytesPerMs;
                at = sender.linkFree + delayMs;
            }
            for (auto& [id, socket] : m_sockets)
                if (socket.port == to.port && to.ip == address)
                {
                    if (impaired && Random() % 5 == 0)
                        continue;
                    Packet packet{ { address, Port(handle) }, { bytes.begin(), bytes.end() }, at };
                    if (impaired && Random() % 2 == 0)
                        socket.packets.push_front(packet);
                    else
                        socket.packets.push_back(packet);
                    if (impaired && Random() % 10 == 0)
                        socket.packets.push_front(packet);
                }
            return long(bytes.size());
        }
        void Release(Handle handle) override { m_sockets.erase(handle); }

    private:
        uint32_t Random()
        {
            m_random ^= m_random << 13;
            m_random ^= m_random >> 17;
            m_random ^= m_random << 5;
            return m_random;
        }
        uint32_t m_random = 97653;
        struct Packet
        {
            Endpoint from;
            std::vector<uint8_t> bytes;
            uint64_t at = 0; // when it reaches the other side, on a slow link
        };
        struct Socket
        {
            uint16_t port;
            std::deque<Packet> packets;
            uint64_t linkFree = 0; // when this socket's uplink has sent all it was given
        };
        std::map<Handle, Socket> m_sockets;
        Handle m_next = 0;
        uint16_t m_ephemeral = 50000;
    };
}
