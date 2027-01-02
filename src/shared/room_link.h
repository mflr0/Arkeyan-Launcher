#pragma once

// The online room's link: the messages between a running game's F3 > Online page and the launcher that started it, which
// keeps the room (docs/runtime/host/netplay.md, "The room in the game's menu"). Lines as the Toy Box link's
// (host/toybox_link.h), on the loopback (host/toybox_socket.h), but here the launcher listens: it gives the game its port
// and a token in ARKEYAN_ROOM_LINK. The same file is the launcher's (src/shared/room_link.h).
//
//   game -> launcher                        launcher -> game
//   hello <version> <token> <game id>       room <state> <flags> <code> <friend> <figures> <connection> <note>
//   host | join <code> | leave              toast <text>
//   ready <0|1> | start | newcode           open        (show the Online page: the room is being set up again)
//   router <0|1> | cross <0|1>              refused     (then it closes)
#include "toybox_link.h"
#include <string>
#include <string_view>

namespace roomlink
{
    constexpr int Version = 1;
    constexpr const char* Variable = "ARKEYAN_ROOM_LINK"; // "<port> <token>"

    // What the page shows. The sentences are the launcher's, in its own language.
    struct Room
    {
        enum class State
        {
            Closed,
            Connecting, // guest: reaching the friend's room
            Open,
            Starting, // the games close, then start together
            Count
        } state = State::Closed;
        bool host = false;       // this player opened it
        bool friendHere = false; // the other player is in
        bool ready = false, friendReady = false;
        bool canStart = false; // host: both ready
        bool router = true;    // asks the router to let friends in
        bool cross = false;    // plays with another system
        std::string code;      // host: the room code once it has one; closed: the friend's code, used last
        std::string friendName, friendFigures;
        std::string connection; // "Perfect, 24 ms"
        std::string note;       // what went wrong, or what to do; empty: nothing
        bool operator==(const Room&) const = default;
    };
    toyboxlink::Message RoomMessage(const Room& room);
    // False when `message` is not a well-formed room line.
    bool ParseRoom(const toyboxlink::Message& message, Room& room);

    // A text for a line: tabs and line breaks become spaces (toyboxlink::Format refuses them).
    std::string OneLine(std::string text);

    std::string FormatAddress(int port, std::string_view token);
    bool ParseAddress(std::string_view text, int& port, std::string& token);
}
