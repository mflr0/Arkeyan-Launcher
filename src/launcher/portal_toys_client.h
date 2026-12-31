#pragma once

// The toys on a real portal while no game runs (docs/collection_ui.md, "A real portal"): the installed game's runtime run
// with --portal-toys reads each toy put on and writes the edits back; this side starts it, reads its JSON lines and sends
// its commands. Stop() frees the portal for a game.
#include "shared/figures/figure_data.h"
#include <SDL3/SDL_process.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The forge's --portal-toys loop (lib/forge/runtime/host/portal_toys_main.cpp), built into the launcher: what
// `ArkeyanLauncher --portal-toys` runs. Returns the exit code.
int PortalToysMain();

namespace portaltoys
{
    struct Toy
    {
        int slot = -1;
        bool unreadable = false; // on the portal, but it could not be read whole
        FigureData data{};
    };
    struct Written
    {
        int slot = -1;
        bool ok = false;
        bool known = false; // `data` holds the toy as it is now
        FigureData data{};
    };
    // What the runtime said: the toys on the portal and the writes that ended.
    struct State
    {
        std::string portal; // the transport's name once the runtime opened it
        bool failed = false; // it ended or never spoke: an older game without --portal-toys, no transport
        bool statusSeen = false; // the portal answered since it was reset (an empty portal answers too)
        std::vector<Toy> toys;
        std::vector<Written> written;
        uint64_t changes = 0; // counts every change of `toys`
    };
    // One line of the runtime's output into `state`; false for a line that is not one of its messages (its log).
    bool Apply(const std::string& line, State& state);
    // The command line that writes `image` to the toy in `slot`.
    std::string WriteCommand(int slot, const FigureData& image);

    // A runtime that ended, or whose portal has not answered StatusWaitMs after `startedMs` (stuck, after a game freed
    // it), is started again: `restarts` times so far, at most MaxRestarts.
    enum class Watch
    {
        Keep,
        Restart,
        GiveUp
    };
    constexpr uint64_t StatusWaitMs = 3000;
    constexpr int MaxRestarts = 3;
    constexpr uint64_t FreedMs = 1000; // a portal just let go can need this long before it answers a new session
    Watch CheckStatus(uint64_t startedMs, uint64_t nowMs, const State& state, int restarts);

    class Client
    {
    public:
        Client() = default;
        ~Client() { Stop("launcher closed"); }
        Client(const Client&) = delete;
        Client& operator=(const Client&) = delete;

        // Starts `runtime --portal-toys`; false when it cannot start.
        bool Start(const std::string& runtime);
        // Asks it to quit and waits for it (killed after 2 s): the portal is free when this returns. `why` goes to the log.
        void Stop(const char* why = "closed");
        bool Running() const { return m_process != nullptr; }
        const std::string& Runtime() const { return m_runtime; }
        // A copy of what it said so far, without the ended writes; TakeWritten() takes those.
        State Current() const;
        std::vector<Written> TakeWritten();
        uint64_t Changes() const;
        bool Write(int slot, const FigureData& image);

    private:
        void Read();
        mutable std::mutex m_mutex;
        State m_state;
        SDL_Process* m_process = nullptr;
        std::string m_runtime;
        std::thread m_reader;
    };
}
