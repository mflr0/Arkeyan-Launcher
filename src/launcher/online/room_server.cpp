#include "launcher/online/room_server.h"
#include <SDL3/SDL_log.h>
#include <algorithm>
#include <array>
#include <utility>

namespace online
{
    namespace
    {
        constexpr uint64_t HelloTimeoutMs = 5000;

        bool Known(const toyboxlink::Message& message)
        {
            static constexpr std::array Plain = { "host", "leave", "start", "newcode" };
            static constexpr std::array Switches = { "ready", "router", "cross" };
            if (std::find(Plain.begin(), Plain.end(), message.verb) != Plain.end())
                return true;
            if (message.fields.empty())
                return false;
            return message.verb == "join" ||
                   (std::find(Switches.begin(), Switches.end(), message.verb) != Switches.end() &&
                       (message.fields[0] == "0" || message.fields[0] == "1"));
        }
    }

    std::string RoomServer::Open(const std::string& game)
    {
        Drop();
        if (m_listener == toyboxsocket::Invalid &&
            (!toyboxsocket::Startup() || (m_listener = toyboxsocket::Listen(m_port)) == toyboxsocket::Invalid))
        {
            SDL_Log("[online] the game's menu can't show the room: nothing can listen on this device");
            return {};
        }
        m_token = toyboxlink::NewToken();
        m_game = game;
        return roomlink::FormatAddress(m_port, m_token);
    }

    void RoomServer::Close()
    {
        Drop();
        if (m_listener != toyboxsocket::Invalid)
            toyboxsocket::Close(std::exchange(m_listener, toyboxsocket::Invalid));
    }

    void RoomServer::Drop()
    {
        if (m_client != toyboxsocket::Invalid)
            toyboxsocket::Close(std::exchange(m_client, toyboxsocket::Invalid));
        m_greeted = false;
        m_buffer = {};
        m_said.reset();
    }

    std::vector<toyboxlink::Message> RoomServer::Poll(uint64_t nowMs)
    {
        std::vector<toyboxlink::Message> asked;
        if (m_listener == toyboxsocket::Invalid)
            return asked;
        const toyboxsocket::Handle handles[] = { m_listener, m_client };
        const unsigned ready = toyboxsocket::Wait(handles, 2, 0);
        if ((ready & 2) != 0)
        {
            char data[4096];
            const long got = toyboxsocket::Receive(m_client, data, sizeof data);
            if (got <= 0)
            {
                Drop();
                return asked;
            }
            m_buffer.Append(data, size_t(got));
            std::string line;
            while (m_buffer.Next(line))
            {
                toyboxlink::Message message;
                if (!toyboxlink::Parse(line, message))
                    continue;
                if (m_greeted)
                {
                    if (Known(message))
                        asked.push_back(std::move(message));
                    continue;
                }
                const auto& f = message.fields;
                if (message.verb != "hello" || f.size() < 3 || f[0] != std::to_string(roomlink::Version) ||
                    f[1] != m_token || f[2] != m_game)
                {
                    SDL_Log("[online] the game's menu was refused (another version of the link, or another game)");
                    Send({ "refused", {} });
                    Drop();
                    return asked;
                }
                m_greeted = true;
            }
            if (m_buffer.Overflow())
                Drop();
        }
        if (m_client != toyboxsocket::Invalid && !m_greeted && nowMs - m_acceptedAt > HelloTimeoutMs)
            Drop();
        if ((ready & 1) != 0)
            if (const toyboxsocket::Handle next = toyboxsocket::Accept(m_listener); next != toyboxsocket::Invalid)
            {
                if (m_greeted) // one game at a time
                    toyboxsocket::Close(next);
                else
                {
                    Drop();
                    m_client = next;
                    m_acceptedAt = nowMs;
                }
            }
        return asked;
    }

    void RoomServer::Send(const toyboxlink::Message& message)
    {
        if (m_client != toyboxsocket::Invalid && !toyboxsocket::Send(m_client, toyboxlink::Format(message)))
            Drop();
    }

    void RoomServer::Say(const roomlink::Room& room)
    {
        if (!m_greeted || m_said == room)
            return;
        m_said = room;
        Send(roomlink::RoomMessage(room));
    }

    void RoomServer::Toast(const std::string& text)
    {
        if (m_greeted)
            Send({ "toast", { roomlink::OneLine(text) } });
    }

    void RoomServer::AskOpen()
    {
        if (m_greeted)
            Send({ "open", {} });
    }
}
