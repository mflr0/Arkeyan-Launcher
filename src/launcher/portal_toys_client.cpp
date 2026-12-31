#include "launcher/portal_toys_client.h"
#include "launcher/game_run.h"
#include "launcher/launcher.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>

// The forge's portal code asks this; ARKEYAN_PORTAL_LOG=1 traces the portal's traffic, as in a game.
bool PortalLogEnabled() { return SDL_getenv("ARKEYAN_PORTAL_LOG") != nullptr; }

namespace portaltoys
{
    namespace
    {
        bool FromHex(const std::string& hex, FigureData& data)
        {
            if (hex.size() != data.size() * 2)
                return false;
            for (size_t i = 0; i < data.size(); i++)
            {
                char byte[3] = { hex[2 * i], hex[2 * i + 1], 0 };
                char* end = nullptr;
                data[i] = uint8_t(strtoul(byte, &end, 16));
                if (*end != 0)
                    return false;
            }
            return true;
        }
    }

    bool Apply(const std::string& line, State& state)
    {
        std::vector<std::pair<std::string, std::string>> fields;
        if (line.empty() || line[0] != '{' || !ParseJsonLine(line, fields) || fields.empty())
            return false;
        auto get = [&](const char* key) {
            for (const auto& [name, value] : fields)
                if (name == key)
                    return value;
            return std::string();
        };
        const std::string& key = fields.front().first;
        const int slot = atoi(fields.front().second.c_str());
        auto drop = [&] {
            std::erase_if(state.toys, [&](const Toy& toy) { return toy.slot == slot; });
            state.changes++;
        };
        if (key == "portal")
            state.portal = fields.front().second;
        else if (key == "error" && state.portal.empty())
            state.failed = true;
        else if (key == "placed" || key == "unreadable")
        {
            Toy toy{ slot, key == "unreadable" };
            if (!toy.unreadable && !FromHex(get("data"), toy.data))
                return false;
            drop();
            state.toys.push_back(toy);
            std::sort(state.toys.begin(), state.toys.end(), [](const Toy& a, const Toy& b) { return a.slot < b.slot; });
        }
        else if (key == "lifted")
            drop();
        else if (key == "wrote")
        {
            Written written{ slot, get("ok") == "true" };
            written.known = FromHex(get("data"), written.data);
            state.written.push_back(written);
            for (Toy& toy : state.toys)
                if (toy.slot == slot && written.known)
                    toy.data = written.data;
        }
        else if (key == "status")
            state.statusSeen = fields.front().second == "true";
        else if (key != "connected" && key != "error")
            return false;
        return true;
    }

    std::string WriteCommand(int slot, const FigureData& image)
    {
        static const char digits[] = "0123456789abcdef";
        std::string line = "write " + std::to_string(slot) + " ";
        for (uint8_t byte : image)
            line += { digits[byte >> 4], digits[byte & 15] };
        return line + "\n";
    }

    Watch CheckStatus(uint64_t startedMs, uint64_t nowMs, const State& state, int restarts)
    {
        if (!state.failed && (state.statusSeen || nowMs - startedMs < StatusWaitMs))
            return Watch::Keep;
        return restarts < MaxRestarts ? Watch::Restart : Watch::GiveUp;
    }

    bool Client::Start(const std::string& runtime)
    {
        Stop();
        const char* argv[] = { runtime.c_str(), "--portal-toys", nullptr };
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
#if defined(_WIN32)
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true); // no console window
#endif
        SDL_Environment* environment = CreateGameEnvironment();
        if (environment != nullptr)
            SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
        m_process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (environment != nullptr)
            SDL_DestroyEnvironment(environment);
        m_runtime = runtime;
        {
            std::lock_guard lock(m_mutex);
            const uint64_t changes = m_state.changes; // kept counting: the page compares it with the last one it saw
            m_state = {};
            m_state.changes = changes + 1;
            m_state.failed = m_process == nullptr;
        }
        if (m_process == nullptr)
        {
            SDL_Log("portal toys: cannot start %s: %s", runtime.c_str(), SDL_GetError());
            return false;
        }
        m_reader = std::thread([this] { Read(); });
        SDL_Log("portal toys: started");
        return true;
    }

    void Client::Stop(const char* why)
    {
        if (m_process == nullptr)
            return;
        SDL_Log("portal toys: stopped (%s)", why);
        // Closing its input ends it too (an older runtime that never read it is killed below).
        if (SDL_IOStream* input = SDL_GetProcessInput(m_process))
        {
            SDL_WriteIO(input, "quit\n", 5);
            SDL_FlushIO(input);
        }
        const uint64_t until = SDL_GetTicks() + 2000;
        while (!SDL_WaitProcess(m_process, false, nullptr) && SDL_GetTicks() < until)
            SDL_Delay(10);
        if (!SDL_WaitProcess(m_process, false, nullptr))
        {
            SDL_KillProcess(m_process, true);
            SDL_WaitProcess(m_process, true, nullptr);
        }
        if (m_reader.joinable())
            m_reader.join();
        SDL_DestroyProcess(m_process);
        m_process = nullptr;
        std::lock_guard lock(m_mutex);
        m_state.toys.clear();
        m_state.changes++;
    }

    void Client::Read()
    {
        SDL_IOStream* output = SDL_GetProcessOutput(m_process);
        std::string pending;
        char buffer[4096];
        for (;;)
        {
            const size_t size = output != nullptr ? SDL_ReadIO(output, buffer, sizeof(buffer)) : 0;
            if (size == 0)
            {
                if (output == nullptr || SDL_GetIOStatus(output) == SDL_IO_STATUS_EOF ||
                    SDL_GetIOStatus(output) == SDL_IO_STATUS_ERROR)
                    break;
                SDL_Delay(5);
                continue;
            }
            pending.append(buffer, size);
            for (size_t end; (end = pending.find('\n')) != std::string::npos;)
            {
                std::string line = pending.substr(0, end);
                pending.erase(0, end + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                std::lock_guard lock(m_mutex);
                if (!Apply(line, m_state) &&
                    !line.empty()) // the runtime's own lines: why a toy was not read or written
                    SDL_Log("portal toys: %s", line.c_str());
            }
        }
        std::lock_guard lock(m_mutex);
        m_state.failed = true; // ended: a game too old for --portal-toys, no transport, or stopped
        m_state.toys.clear();
        m_state.changes++;
    }

    State Client::Current() const
    {
        std::lock_guard lock(m_mutex);
        State state = m_state;
        state.written.clear();
        return state;
    }

    std::vector<Written> Client::TakeWritten()
    {
        std::lock_guard lock(m_mutex);
        return std::exchange(m_state.written, {});
    }

    uint64_t Client::Changes() const
    {
        std::lock_guard lock(m_mutex);
        return m_state.changes;
    }

    bool Client::Write(int slot, const FigureData& image)
    {
        SDL_IOStream* input = m_process != nullptr ? SDL_GetProcessInput(m_process) : nullptr;
        if (input == nullptr)
            return false;
        const std::string line = WriteCommand(slot, image);
        // No SDL_FlushIO: the pipe is unbuffered, and on macOS its flush (F_FULLFSYNC) fails on a pipe after the write.
        return SDL_WriteIO(input, line.data(), line.size()) == line.size();
    }
}
