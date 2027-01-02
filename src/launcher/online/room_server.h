#pragma once

// The launcher's end of the online room's link (shared/room_link.h, docs/online.md "The room in the game's menu"): the game
// this launcher started shows the room in its own F3 menu; the launcher keeps the room itself. Listens on the loopback
// while a game it started runs. Polled from the window's loop: nothing here waits.
#include "shared/room_link.h"
#include "shared/toybox_socket.h"
#include <optional>
#include <string>
#include <vector>

namespace online
{
    class RoomServer
    {
    public:
        RoomServer() = default;
        ~RoomServer() { Close(); }
        RoomServer(const RoomServer&) = delete;
        RoomServer& operator=(const RoomServer&) = delete;

        // Before a game starts: what its ARKEYAN_ROOM_LINK holds, with a token of its own; empty when nothing can listen.
        std::string Open(const std::string& game);
        void Close();
        bool Connected() const { return m_greeted; }
        // What the player asked for since the last call, in order; the room's own verbs only.
        std::vector<toyboxlink::Message> Poll(uint64_t nowMs);
        void Say(const roomlink::Room& room); // sent when it changed
        void Toast(const std::string& text);
        void AskOpen(); // the game opens its Online page

    private:
        void Drop();
        void Send(const toyboxlink::Message& message);
        toyboxsocket::Handle m_listener = toyboxsocket::Invalid, m_client = toyboxsocket::Invalid;
        int m_port = 0;
        std::string m_token, m_game;
        bool m_greeted = false;
        uint64_t m_acceptedAt = 0;
        toyboxlink::LineBuffer m_buffer;
        std::optional<roomlink::Room> m_said;
    };
}
