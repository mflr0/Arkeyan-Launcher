#pragma once

// The clear version of a game log, and the summary a report starts with. Text in, text out: no file, no clock, no
// system call. The same file in the runtime (host/log.cpp, host/report.cpp) and in Arkeyan Launcher
// (src/shared/log_text.*); it reads the logs of older kits too, which have no time and no "[end]" line.
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace logtext
{
    enum class Level
    {
        None,
        Warning,
        Error
    };
    // What a line reports: its own "ERROR:" or "WARNING:" (LogError, LogWarning), a crash, or the words the prints
    // without a level use.
    Level LevelOf(std::string_view line);

    // The line without the time in front of it ("  1:02.3 [gpu] ..."), and that time in seconds, -1 when it has none.
    std::string_view WithoutTime(std::string_view line, double* seconds = nullptr);

    // Turns the lines a game prints into the clear log: the time in front, lines of one shape folded with their count,
    // one [perf] line a period, the settings that are not the defaults. A crash report passes whole.
    class Clearer
    {
    public:
        // `timed`: the lines come as they are printed, and get their time; else a finished log, which has none.
        explicit Clearer(bool timed) : m_timed(timed) {}
        // `text` may stop inside a line. `seconds`: since the start.
        std::string Feed(std::string_view text, double seconds = 0);
        // What is still held back: the unfinished line, the counts, and how many lines the clear log leaves out.
        std::string Finish(double seconds = 0);

    private:
        struct Shape
        {
            uint32_t shown = 0, held = 0;
            uint64_t order = 0;
            double first = 0, last = 0;
            std::string line; // the last one held
        };
        void Line(std::string_view line, std::string& out);
        void Put(std::string_view line, std::string& out);
        void PutPerf(std::string& out);
        void PutHeld(std::string& out);

        bool m_timed;
        bool m_whole = false; // a crash report: nothing is folded any more
        double m_now = 0, m_heldSince = 0;
        uint32_t m_periods = 0; // [perf] periods since the counts were written
        uint64_t m_lines = 0, m_left = 0, m_order = 0;
        std::string m_part;
        std::unordered_map<std::string, Shape> m_shapes;
        struct Perf
        {
            bool pending = false;
            float fps = 0, p95 = 0, late = -1, busy = -1;
            unsigned draws = 0;
            std::string memory;
        } m_perf;
    };

    // A finished log made clear; one that is already comes back as it is.
    std::string Clear(const std::string& log);

    // The crash report of a log: from the line of its last fault to the end, empty when it has none.
    std::string CrashDetails(const std::string& log);

    // What the log itself does not say, as far as the caller knows it.
    struct About
    {
        std::string game; // "SuperChargers (Wii U)"
        std::string launcher, kit; // their versions
        std::time_t written = 0; // when the log was last written: how long an older kit's run lasted
        bool running = false; // the game still runs: no end is expected
    };

    enum class End
    {
        Unknown, // the log stops: killed, a power cut
        Running,
        Normal,
        Crash,
        Stopped // it ended by itself with an error
    };
    struct Ending
    {
        End end = End::Unknown;
        std::string text; // "crash: exception 0xC0000005 at guest address 0x00000004"
    };
    Ending HowItEnded(const std::string& log, const About& about = {});

    // A log in a few lines, for where the log itself does not go: what happened, the system's details, the problems once
    // each with their count and first time.
    std::string Summary(const std::string& log, const About& about);

    // At most `most` bytes: whole lines left out of the middle, and said so. The start and the end stay.
    std::string CutMiddle(const std::string& text, size_t most);

    // Both logs are of one run: they say the same start.
    bool SameRun(const std::string& log, const std::string& other);

    // What to copy or save for a report, `most` bytes at most: what happened, the crash, the system's details, then the
    // log under `title`, each thing once. A line of the log: "[18:05:28] [gpu/WARN]: ...".
    // `earlier`: the log of the run before; when that one crashed and this one did not, its crash and log are added.
    // `own`: the file the game wrote itself; what it holds of an end this log misses is added (a kit whose copy stopped
    // before the crash report, a game that was killed).
    struct Extra
    {
        std::string text;
        std::string title;
        std::string game;
    };
    std::string Report(const std::string& log, const std::string& title, const About& about, const Extra& earlier,
        const std::string& own, size_t most);

    // A [settings] line's text (DescribeSettings): what is not the default, and the extras in it by their names.
    std::string ChangedSettings(std::string_view settings);
    std::string Extras(std::string_view settings);

    // Every internet address (IPv4, IPv6) as "<address>", its port with it. A log has none; this is the net under it.
    std::string HideAddresses(std::string_view text);

    // "5 min 12 s".
    std::string Duration(double seconds);

    // The first block of every game's log, whatever its console and its system: what is empty or 0 has no line.
    struct Header
    {
        std::string file, started; // the log's own path, "2026-12-30 12:47:11"
        std::string version, build;
        std::string system; // "Windows 11 24H2 (10.0 build 26100.2314), x64"
        std::string session; // what it runs in: "Wayland, KDE, Steam Deck"
        std::string cpu;
        int cores = 0, ramMB = 0, freeMB = 0;
        bool avx = false, avx2 = false;
        std::vector<std::string> device; // Android: the model, the SoC, how the app last ended
        std::string game, gameVersion, console;
        std::string settings; // DescribeSettings
    };
    std::string HeaderLines(const Header& header);

    // How a run ends, for its "[end]" line.
    enum class Reason
    {
        Player,   // the window closed, "Quit"
        Game,     // the game's own end, with its code
        Error,  // a refused file, no graphics card: the lines above say it
        Crash,
        Restart // Direct3D 12 showed nothing: again with Vulkan
    };
    // In `line`, as a crash may hold the heap: no allocation.
    void EndLine(char (&line)[160], Reason reason, int code, double seconds);
}
