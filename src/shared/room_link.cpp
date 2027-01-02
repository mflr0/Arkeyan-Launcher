#include "room_link.h"
#include <charconv>

namespace roomlink
{
    std::string OneLine(std::string text)
    {
        for (char& c : text)
            if (c == '\t' || c == '\n' || c == '\r')
                c = ' ';
        return text;
    }

    toyboxlink::Message RoomMessage(const Room& room)
    {
        std::string flags;
        for (const bool flag :
            { room.host, room.friendHere, room.ready, room.friendReady, room.canStart, room.router, room.cross })
            flags += flag ? '1' : '0';
        return { "room", { std::to_string(int(room.state)), flags, OneLine(room.code), OneLine(room.friendName),
                             OneLine(room.friendFigures), OneLine(room.connection), OneLine(room.note) } };
    }

    bool ParseRoom(const toyboxlink::Message& message, Room& room)
    {
        const std::vector<std::string>& f = message.fields;
        if (message.verb != "room" || f.size() < 7 || f[0].size() != 1 || f[0][0] < '0' ||
            f[0][0] >= '0' + int(Room::State::Count) || f[1].size() < 7 ||
            f[1].find_first_not_of("01") != std::string::npos)
            return false;
        Room read;
        read.state = Room::State(f[0][0] - '0');
        bool* const flags[] = { &read.host, &read.friendHere, &read.ready, &read.friendReady, &read.canStart,
            &read.router, &read.cross };
        for (size_t i = 0; i < std::size(flags); i++)
            *flags[i] = f[1][i] == '1';
        read.code = f[2];
        read.friendName = f[3];
        read.friendFigures = f[4];
        read.connection = f[5];
        read.note = f[6];
        room = std::move(read);
        return true;
    }

    std::string FormatAddress(int port, std::string_view token)
    {
        return std::to_string(port) + " " + std::string(token);
    }

    bool ParseAddress(std::string_view text, int& port, std::string& token)
    {
        const size_t space = text.find(' ');
        if (space == std::string_view::npos || space + 1 == text.size())
            return false;
        int read = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + space, read);
        if (error != std::errc() || end != text.data() + space || read < 1 || read > 65535)
            return false;
        port = read;
        token = text.substr(space + 1);
        return true;
    }
}
