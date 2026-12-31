#include "log_verdict.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace std::string_view_literals;

namespace
{
    using logtext::Kind;
    using logtext::Sureness;
    using logtext::Verdict;

    bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

    bool Digit(char c) { return c >= '0' && c <= '9'; }

    // The number after `name` in a line, `missing` when it has none.
    double After(std::string_view line, std::string_view name, double missing = 0)
    {
        const size_t at = line.find(name);
        return at == std::string_view::npos
                   ? missing
                   : std::strtod(std::string(line.substr(at + name.size(), 24)).c_str(), nullptr);
    }

    std::string Format(const char* format, auto... values)
    {
        char text[400];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#pragma clang diagnostic ignored "-Wformat-security"
        snprintf(text, sizeof(text), format, values...);
#pragma clang diagnostic pop
        return text;
    }

    // The forge commit each released kit was built from (the tags of the forge), oldest first.
    constexpr std::pair<std::string_view, std::string_view> Kits[] = { { "dbb73cd", "0.9.9" },
        { "f4bc13a", "0.9.10b1" }, { "3e73bb8", "0.9.10b2" }, { "ab60c1b", "0.10.0b1" }, { "b170751", "0.10.0b2" },
        { "dfaf351", "0.10.0b3" }, { "49b9355", "0.10.0b4" }, { "efee5b0", "0.10.0b5" }, { "8d15dcd", "0.10.0b6" },
        { "321d4a6", "0.10.0" }, { "945b5dc", "0.10.1" }, { "6e4ddb8", "0.10.2b1" }, { "2bc8fed", "0.10.2" } };

    // "0.10.2b1" as a number that sorts: a beta comes before its release. 0: not a version.
    long Rank(std::string_view version)
    {
        int major = 0, minor = 0, patch = 0, beta = 0;
        const int read = sscanf(std::string(version).c_str(), "%d.%d.%db%d", &major, &minor, &patch, &beta);
        return read < 3 ? 0 : ((major * 100L + minor) * 100 + patch) * 100 + (read == 4 ? beta : 99);
    }

    struct Window // ten seconds of play, as a [perf] line counts them
    {
        double fps = 0, median = 0, present = 0, gpuWait = 0, blankWait = 0, gpuBusy = 0;
        bool costs = false; // the lines that split the frame came
        std::string level;
    };

    // What the rules look at.
    struct Seen
    {
        std::string launcher, version, build, level, moment, settings, cheats, lacks, notInstalled, refusedFile, error,
            watchdog, audioRefused, portalRefused, lastExit;
        std::vector<Window> windows;
        double limit = 0, last = -1, underruns = 0;
        int hd = 0, cores = 0;
        long lines = 0, tagged = 0;
        bool android = false, vulkan = false, timed = false, started = false, writesEnd = false, part = false,
             online = false, desync = false, connectionLost = false, deviceLost = false, noGpu = false,
             textureRefused = false, played = false, portalAsked = false, portalAnswered = false,
             realPortalAsked = false, captured = false, noRealPortal = false, background = false, frozen = false;
        logtext::Ending ending;

        // The version that built the game, else the launcher's (a kit is never newer than its launcher).
        long Built() const { return Rank(version.empty() ? launcher : version); }
        bool Before(std::string_view fixed) const { return Built() != 0 && Built() < Rank(fixed); }
        bool Crashed() const { return ending.end == logtext::End::Crash; }
    };

    bool MenuLevel(std::string_view name) { return name == "title" || name == "frontend" || Has(name, "mainmenu"); }

    // The rate the frames were at before a moment: three windows of ten seconds.
    std::string LastSpeed(const std::vector<Window>& windows)
    {
        if (windows.empty())
            return {};
        const size_t count = std::min<size_t>(3, windows.size());
        double sum = 0;
        for (size_t i = windows.size() - count; i < windows.size(); i++)
            sum += windows[i].fps;
        return Format("%.0f fps over the last %d s", sum / double(count), int(count) * 10);
    }

    void SeeSettings(Seen& seen, std::string_view line)
    {
        seen.settings = line;
        // The clear log names only what is not the default.
        seen.limit = Has(line, "fps limit ") ? After(line, "fps limit ") : 30;
        if (const size_t at = line.find("cheats "); at != std::string_view::npos)
            seen.cheats = line.substr(at + 7, line.find(", ", at) - at - 7);
    }

    void SeeProblems(Seen& seen, std::string_view line)
    {
        const auto keep = [&](std::string& into) {
            if (into.empty())
                into = line.substr(0, 200);
        };
        if (Has(line, "install incomplete") || Has(line, "Something went wrong while adding"))
            keep(seen.notInstalled);
        if (Has(line, "is not an Xbox 360 game disc image") || Has(line, "is not the executable this build") ||
            Has(line, "The game's files are missing") || Has(line, "The game's file is missing") ||
            Has(line, "This file is not the one the game was installed from"))
            keep(seen.refusedFile);
        if (line.starts_with("[gpu] "))
        {
            if (const size_t at = line.find("shaders need what this GPU lacks: "); at != std::string_view::npos)
                seen.lacks = line.substr(at + 34, line.find(',', at) - at - 34);
            seen.deviceLost = seen.deviceLost || Has(line, "the GPU device is lost") || Has(line, "the device is gone");
            seen.noGpu = seen.noGpu || (line.starts_with("[gpu] no ") && line.ends_with(" device"));
            seen.vulkan = seen.vulkan || line.starts_with("[gpu] Vulkan on ");
            if (Has(line, " on ") && line.ends_with(" output"))
                seen.noGpu = false; // the other graphics API started
        }
        if (line.starts_with("[stall] no new picture from the game") ||
            line.starts_with("[stall] the game shows pictures again"))
            seen.frozen = line.starts_with("[stall] no new");
        seen.textureRefused = seen.textureRefused || line.starts_with("vmaCreateImage failed");
        // A device named after the last one refused opened: the sound came back there.
        if (line.starts_with("[audio] output"))
            seen.audioRefused.clear();
        else if (line.starts_with("[audio] cannot open \""))
            keep(seen.audioRefused);
        if (Has(line, "] ERROR: ") && !line.starts_with("[end] "))
            keep(seen.error);
    }

    void SeePortal(Seen& seen, std::string_view line)
    {
        seen.realPortalAsked = seen.realPortalAsked || line.starts_with("mode real");
        seen.noRealPortal = seen.noRealPortal || line.starts_with("no real portal plugged in");
        seen.portalAsked = seen.portalAsked || line.starts_with("hid: wrote 'R'");
        seen.portalAnswered = seen.portalAnswered || (line.starts_with("model: ") && !Has(line, "(emulated)"));
        if (line.starts_with("hid: cannot open ") || Has(line, "cannot claim interface") ||
            (line.starts_with("USB portal ") && Has(line, ": cannot open")))
            seen.portalRefused = line.substr(0, 160);
    }

    void SeeOnline(Seen& seen, std::string_view line)
    {
        seen.online = seen.online || (line.starts_with("session ") && !Has(line, "refused")) ||
                      line.starts_with("link: round trip");
        seen.desync = seen.desync || Has(line, "session ended: desync");
        // Both games hold a lost connection and go on once it is back.
        seen.connectionLost =
            !line.starts_with("reconnected after") && (seen.connectionLost || Has(line, "connection lost"));
        if (line.starts_with("scheduler watchdog: "))
            seen.watchdog = line;
    }

    void SeeSpeed(Seen& seen, std::string_view line)
    {
        if (!line.empty() && Digit(line[0]) && Has(line, " fps"))
        {
            // A picture with next to no draws is a logo or a loading screen.
            const double draws = After(line, "per frame: ", After(line, "), ", 1000));
            if (draws < 50)
                return;
            Window window;
            window.fps = std::strtod(std::string(line.substr(0, 16)).c_str(), nullptr);
            window.median = After(line, "frame median ");
            window.present = After(line, "present ");
            window.gpuBusy = After(line, "GPU thread ");
            window.level = seen.level;
            seen.windows.push_back(window);
            return;
        }
        if (const size_t at = line.find(" underruns"); at != std::string_view::npos)
            seen.underruns += After(line.substr(0, at).substr(line.rfind(' ', at - 1) + 1), "");
        if (seen.windows.empty())
            return;
        Window& window = seen.windows.back();
        if (line.starts_with("render thread per frame: "))
        {
            window.blankWait = After(line, "vblank wait ");
            window.gpuWait = After(line, "waiting for the GPU thread ");
            window.costs = true;
        }
        else if (line.starts_with("GPU thread busy "))
            window.gpuBusy = After(line, "GPU thread busy ");
    }

    Seen Look(const std::string& log, const logtext::About& about)
    {
        Seen seen;
        seen.launcher = about.launcher;
        const size_t crashAt = log.size() - logtext::CrashDetails(log).size();
        for (size_t at = 0; at < log.size();)
        {
            const size_t end = std::min(log.find('\n', at), log.size());
            std::string_view line = std::string_view(log).substr(at, end - at);
            const bool inCrash = at >= crashAt;
            at = end + 1;
            if (line.ends_with('\r'))
                line.remove_suffix(1);
            double seconds = -1;
            line = logtext::WithoutTime(line, &seconds);
            seen.timed = seen.timed || seconds >= 0;
            seen.last = std::max(seen.last, seconds);
            if (line.empty() || inCrash)
                continue;
            seen.lines++;
            seen.tagged += line.starts_with('[');
            seen.background = line.starts_with("[gpu] app to the background");
            const std::string_view whole = line;
            const auto after = [&](std::string_view start) {
                line = whole.starts_with(start) ? whole.substr(start.size()) : whole;
                return whole.starts_with(start);
            };
            if (after("# Arkeyan Launcher "))
            {
                seen.launcher = line;
                seen.captured = true;
            }
            else if (after("[version] ") && seen.build.empty())
            {
                seen.started = true;
                if (const size_t build = line.find("build "); build != std::string_view::npos)
                    seen.build = line.substr(build + 6);
                for (const auto& [commit, version] : Kits)
                    if (seen.build.starts_with(commit))
                        seen.version = version;
            }
            else if (after("[system] "))
            {
                seen.android = seen.android || line.starts_with("Android");
                if (const size_t cores = line.find(" logical cores"); cores != std::string_view::npos)
                    seen.cores = int(After(line.substr(line.rfind(' ', cores - 1)), " "));
            }
            else if (after("[device] last exit: "))
                seen.lastExit = line.substr(0, line.find(','));
            else if (after("[game] "))
                seen.writesEnd = true; // the first version with this line is the first that writes "[end]"
            else if (after("[settings] scale ") || after("[settings] changed: ") ||
                     whole == "[settings] all as by default")
                SeeSettings(seen, whole.starts_with("[settings] scale ") ? whole.substr(11) : line);
            else if (after("[extras] ") && Has(line, "cheats: "))
                seen.cheats = line.substr(line.find("cheats: ") + 8, line.find(", ", line.find("cheats: ")) - 8);
            else if (after("[texpack] ") && Has(line, " replacement textures in "))
                seen.hd = std::atoi(std::string(line.substr(0, 12)).c_str());
            else if (after("[level] ") && line.ends_with(" starts"))
            {
                seen.level = line.substr(0, line.size() - 7);
                seen.played = seen.played || !MenuLevel(seen.level);
            }
            else if (after("[report] moment: "))
            {
                const std::string speed = LastSpeed(seen.windows);
                seen.moment = std::string(line) + (speed.empty() ? "" : ", " + speed);
            }
            else if (after("[file] "))
            {
                // The games that name no level open a Skylander's or an enemy's file once one is played.
                const size_t character = line.find("\\character\\");
                seen.played = seen.played || (character != std::string_view::npos && Digit(line[character + 11]));
                if (const size_t time = line.rfind(" at "); time != std::string_view::npos && line.ends_with(" s"))
                    seen.last = std::max(seen.last, After(line.substr(time), " at "));
            }
            else if (after("[portal] "))
                SeePortal(seen, line);
            else if (after("[netplay] "))
                SeeOnline(seen, line);
            else if (after("[perf] "))
                SeeSpeed(seen, line);
            SeeProblems(seen, whole);
        }
        seen.writesEnd = seen.writesEnd || seen.timed;
        seen.ending = logtext::HowItEnded(log, about);
        // One of several comments, on its own: no start, and nobody knows its game.
        seen.part = !seen.started && seen.launcher.empty() && about.game.empty() && seen.tagged > 0;
        if (seen.limit == 0 && !seen.windows.empty()) // the settings are in another part
            seen.limit = std::ranges::any_of(seen.windows, [](const Window& w) { return w.fps > 45; }) ? 60 : 30;
        return seen;
    }

    // Where most of what the rule saw happened, " in level_027".
    std::string InLevel(const std::vector<const Window*>& windows)
    {
        return windows.empty() || windows.back()->level.empty() ? "" : " in " + windows.back()->level;
    }

    std::string Update(const Seen& seen, const char* fixed, const char* else_)
    {
        return seen.Before(fixed) ? std::string("Update to ") + fixed + " or later, which has a fix for this." : else_;
    }

    // The settings worth changing one at a time for a bug nothing explains: only those this run had on.
    std::string ToTry(const Seen& seen)
    {
        std::string out;
        const auto add = [&out](bool on, const char* what) {
            if (on)
                out += (out.empty() ? "" : ", then with ") + std::string(what);
        };
        add(!seen.cheats.empty(), "the cheats off");
        add(seen.limit > 30, "the FPS limit at 30");
        add(seen.hd > 0, "HD textures off");
        add(After(seen.settings, "scale ") > 1, "the resolution scale at 1");
        return out;
    }

    std::string PortalHint(const Seen& seen)
    {
        return seen.noRealPortal && seen.moment.empty()
                   ? " If it is about a real portal: none was plugged in when the game started."
                   : "";
    }

    std::string AskMoment(const Seen& seen)
    {
        std::string out = seen.moment.empty() ? "Ask which level, which Skylander and for a picture" : "";
        if (const std::string tries = ToTry(seen); !tries.empty())
            out += (out.empty() ? "Try again with " : "; ask to try with ") + tries;
        out = out.empty() ? "The moment and the picture are in the report." : out + ".";
        if (!seen.started)
            out += " The start of the log is missing: ask for the version and the settings too.";
        return out + PortalHint(seen);
    }

    // --- The rules, each on its own lines of the log. An empty cause: it does not hold ------------------------------

    Verdict NotALog(const Seen& seen)
    {
        if (seen.tagged > 0 || seen.Crashed() || !seen.notInstalled.empty())
            return {};
        return { "not-a-log", Kind::Elsewhere, Sureness::Sure, "This text has no line of a game's log.",
            "Ask for the log: Settings > Help > Copy game log, right after the problem." };
    }

    Verdict NotInstalled(const Seen& seen)
    {
        if (seen.notInstalled.empty())
            return {};
        return { "install-incomplete", Kind::Install, Sureness::Sure,
            "The install did not finish: the step that collects the movies' shaders found none.",
            "Install the game again with the latest version; if it stops again, send Settings > Help > Report a "
            "problem, "
            "which has the install log." };
    }

    Verdict NoGraphicsCard(const Seen& seen)
    {
        if (!seen.noGpu)
            return {};
        return { "no-graphics-card", Kind::Picture, Sureness::Sure,
            "The game could not start: no graphics card here runs the graphics API it needs.",
            "Update the graphics driver; on a PC with two cards, ask which one the game used." };
    }

    Verdict WrongFile(const Seen& seen)
    {
        if (seen.refusedFile.empty())
            return {};
        return { "wrong-file", Kind::Install, Sureness::Sure,
            "The game refused its files: they are missing, or not the ones it was installed from.",
            "Choose the disc or file again in the game's settings, or install the game again from it." };
    }

    Verdict PhoneTextures(const Seen& seen)
    {
        if (!seen.Crashed() || !seen.android || !seen.textureRefused)
            return {};
        return { "phone-textures", Kind::Crash, Sureness::Likely,
            "The game crashed right after the phone's graphics chip refused one of its textures.",
            Update(seen, "0.10.2", "Send a new report: 0.10.2 has a fix for this, and it still happened.") };
    }

    Verdict WeakGpu(const Seen& seen)
    {
        if (seen.lacks.empty())
            return {};
        return { "gpu-lacks", seen.Crashed() ? Kind::Crash : Kind::Picture, Sureness::Likely,
            "This graphics chip lacks what the game's shaders need (" + seen.lacks + "): wrong or missing textures" +
                (seen.Crashed() ? ", then a crash." : "."),
            "Set the resolution scale to 1 and HD textures off; the picture may stay wrong on this chip." };
    }

    Verdict Crash(const Seen& seen)
    {
        if (!seen.Crashed())
            return {};
        return {
            "crash", Kind::Crash, Sureness::Sure,
            "The game crashed" + (seen.level.empty() ? "" : " in " + seen.level) + " (" +
                (seen.ending.text.starts_with("crash: ") ? seen.ending.text.substr(7) : "no details in this text") +
                "); the cause is not known.",
            "Search \"Crashed in\" below in the known crashes, and ask what happened just before and if it comes back."
        };
    }

    Verdict DeviceLost(const Seen& seen)
    {
        if (!seen.deviceLost)
            return {};
        return { "device-lost", Kind::Picture, Sureness::Sure,
            "The graphics card or its driver stopped answering: the picture stays frozen or black from there.",
            "Update the graphics driver, lower the resolution scale, and on Windows try the other graphics API." };
    }

    Verdict Frozen(const Seen& seen)
    {
        if (!seen.frozen)
            return {};
        return { "frozen", Kind::Crash, Sureness::Sure,
            "The game froze: it showed no new picture until the end" +
                (seen.level.empty() ? "." : ", in " + seen.level + "."),
            "Ask what happened just before and if it comes back; the [stall] lines say what each thread waited for." };
    }

    Verdict Stopped(const Seen& seen)
    {
        if (seen.ending.end != logtext::End::Stopped)
            return {};
        if (!seen.error.empty())
            return { "stopped-on-error", Kind::Crash, Sureness::Sure, "The game stopped on an error: " + seen.error,
                "Read the error; search it in the known problems." };
        return { "stopped", Kind::Crash, Sureness::Sure,
            "The game stopped by itself (" + seen.ending.text + "); the cause is not known.",
            "Ask what happened just before, and if it comes back." };
    }

    Verdict LowMemory(const Seen& seen)
    {
        if (seen.lastExit != "low memory")
            return {};
        return { "phone-memory", Kind::Crash, Sureness::Sure,
            "Android closed the game the last time because the phone was short of memory.",
            "Close the other apps, set the resolution scale to 1 and HD textures off." };
    }

    Verdict Online(const Seen& seen)
    {
        const char* both = "Ask both players for their log and their version: they must be the same.";
        if (seen.desync)
            return { "online-desync", Kind::Online, Sureness::Sure,
                "The online game ended because the two computers no longer agreed on the game.", both };
        if (!seen.watchdog.empty())
            return { "online-stall", Kind::Online, Sureness::Sure, "The online game stopped for long moments, waiting.",
                seen.Before("0.10.2") ? "Both players update to 0.10.2 or later, which fixes such a stall." : both };
        if (seen.connectionLost)
            return { "online-lost", Kind::Online, Sureness::Sure, "The connection between the two players was lost.",
                both };
        return {};
    }

    Verdict OnlineGame(const Seen& seen)
    {
        if (!seen.online || !Online(seen).cause.empty())
            return {};
        return { "online", Kind::Online, Sureness::NotKnown,
            "This was an online game, and its log names no error of the connection.",
            "Ask for the other player's log too, and whether the same happens offline." };
    }

    // Frames that take longer than the limit allows, for a good part of the run or at its end.
    Verdict Slow(const Seen& seen)
    {
        const double frame = 1000 / (seen.limit > 0 ? seen.limit : 60);
        std::vector<const Window*> slow;
        size_t atEnd = 0, atThirty = 0;
        for (size_t i = 0; i < seen.windows.size(); i++)
        {
            const Window& w = seen.windows[i];
            const double took = w.median > 0 ? w.median : w.fps > 0 ? 1000 / w.fps : 0;
            if (seen.limit > 30 && took > 32.5 && took < 34.5) // held at 30: a scene of the game's, or the option
                atThirty++;
            else if (took > frame * 1.25)
            {
                slow.push_back(&w);
                atEnd += i + 3 >= seen.windows.size();
            }
        }
        if (atThirty >= 3 && atThirty * 4 >= seen.windows.size() && Has(seen.settings, "fallback on"))
            return { "dropped-to-30", Kind::Slowness, Sureness::Likely,
                Format("The game held 30 FPS for %d of %d periods with its limit at 60: \"Drop to 30 FPS when needed\" "
                       "does "
                       "that after a slow moment.",
                    int(atThirty), int(seen.windows.size())),
                "Turn off \"Drop to 30 FPS when needed\" in the game's settings, or lower the resolution scale." };
        if (!(slow.size() >= 3 && slow.size() * 10 >= seen.windows.size()) && atEnd < 2)
            return {};
        double fps = 0, present = 0, gpuWait = 0, blankWait = 0, busy = 0, costs = 0;
        for (const Window* w : slow)
        {
            fps += w->fps;
            if (w->costs)
            {
                costs += w->median;
                present += w->present;
                gpuWait += w->gpuWait;
                blankWait += w->blankWait;
            }
            busy += w->gpuBusy;
        }
        const double count = double(slow.size());
        const std::string how = Format("The game ran at %.0f fps instead of %.0f for %d of %d periods of 10 s",
                                    fps / count, seen.limit, int(slow.size()), int(seen.windows.size())) +
                                InLevel(slow);
        if (seen.vulkan && seen.version == "0.10.0")
            return { "slow-0.10.0-vulkan", Kind::Slowness, Sureness::Likely, how + ": 0.10.0 draws slowly with Vulkan.",
                Update(seen, "0.10.1", "") };
        if (costs > 0 && busy / count >= 90 && (present + gpuWait) > costs / 2)
            return { "slow-graphics", Kind::Slowness, Sureness::Likely, how + ": the graphics card was the limit.",
                "Lower the resolution scale, HD textures off, and update the graphics driver." };
        if (costs > 0 && gpuWait < costs / 5 && blankWait < costs / 5)
            return { "slow-processor", Kind::Slowness, Sureness::Likely,
                how + ": the processor was the limit" +
                    (seen.cores > 0 ? Format(" (%d logical cores).", seen.cores) : std::string(".")),
                std::string(seen.limit > 30 ? "Set the FPS limit to 30" : "Close other programs") +
                    (seen.Before("0.10.2") ? ", and update: 0.10.2 needs less of the processor."
                                           : "; a lower resolution scale does not help here.") };
        return { "slow", Kind::Slowness, Sureness::Sure, how + "; what held it back is not known.",
            "Ask to try with the resolution scale at 1, then with the FPS limit at 30." };
    }

    Verdict Portal(const Seen& seen)
    {
        if (!seen.portalRefused.empty() && !seen.portalAnswered)
            return { "portal-refused", Kind::Portal, Sureness::Sure,
                "The game found the portal, but the system did not let it open it.",
                "Close every other program that uses the portal, plug it in again; on Linux, check the USB rule." };
        if (seen.portalAsked && !seen.portalAnswered)
            return {
                "portal-silent", Kind::Portal, Sureness::Likely, "The game opened the portal, which never answered.",
                Update(seen, "0.10.1", "Plug the portal in again and send Settings > Portal > Test the portal > Copy.")
            };
        if (seen.realPortalAsked && seen.noRealPortal)
            return { "portal-missing", Kind::Portal, Sureness::Sure,
                "The game was set to a real portal and found none plugged in.",
                "Plug the portal in before Play, and send Settings > Portal > Test the portal > Copy." };
        return {};
    }

    Verdict Sound(const Seen& seen)
    {
        if (seen.underruns >= 20)
            return { "sound-gaps", Kind::Sound, Sureness::Sure,
                Format("The sound ran dry %.0f times: it crackled or cut.", seen.underruns),
                "Ask for the sound device, and whether it also happens with the FPS limit at 30." };
        if (!seen.audioRefused.empty())
            return { "sound-device", Kind::Sound, Sureness::Sure,
                "The system refused to open the sound device, and no other one opened after it.",
                "Choose another sound device in the system's settings, and close programs that hold this one." };
        return {};
    }

    Verdict OtherError(const Seen& seen)
    {
        if (seen.error.empty())
            return {};
        const std::string_view tag = std::string_view(seen.error).substr(0, seen.error.find(']') + 1);
        const Kind kind = tag == "[portal]"                      ? Kind::Portal
                          : tag == "[audio]"                     ? Kind::Sound
                          : tag == "[netplay]"                   ? Kind::Online
                          : tag == "[input]"                     ? Kind::Controls
                          : tag == "[disc]" || tag == "[loader]" ? Kind::Install
                                                                 : Kind::Picture;
        if (kind == Kind::Picture && tag != "[gpu]" && tag != "[render]")
            return {};
        // An online line can hold a player's address: the verdict goes in a public issue's text.
        return { "error", kind, Sureness::Likely,
            "The game reported an error" + (kind == Kind::Online ? " of the online game." : ": " + seen.error),
            "Read the error; search it in the known problems." };
    }

    Verdict OnePart(const Seen& seen)
    {
        if (!seen.part)
            return {};
        return { "one-part", Kind::Elsewhere, Sureness::Sure,
            "This is one part of a longer log: its start is missing, and nothing technical shows in this part.",
            "Read all the parts together: ArkeyanReadLog takes them all at once." };
    }

    Verdict TooShort(const Seen& seen)
    {
        if (seen.played || !seen.moment.empty() || seen.ending.end != logtext::End::Normal || seen.last < 0 ||
            seen.last > 180)
            return {};
        return { "ended-at-title", Kind::Elsewhere, Sureness::Likely,
            "This run ended after " + logtext::Duration(seen.last) +
                " and reached no level: a problem seen in a level is not in it, one seen at the start is not named.",
            "Ask for a report made right when it happens: F3 > Report a problem, in the game." };
    }

    Verdict NoEnd(const Seen& seen)
    {
        if (seen.ending.end != logtext::End::Unknown || seen.part)
            return {};
        if (seen.writesEnd)
            return { "cut-short", Kind::Crash, Sureness::NotKnown,
                "The game stopped without a word: killed, frozen and closed by hand, or the computer went off.",
                "Ask whether it froze first, and what was on the screen." };
        return { "end-not-told", Kind::Nothing, Sureness::NotKnown,
            (seen.captured
                    ? std::string("No error in the log, and no end: the game was still running when it was copied, or "
                                  "the launcher stopped with it.")
                    : std::string("No error in the log, but this version does not write how a game ends: a crash "
                                  "would not show.")) +
                (seen.background ? " The last line is the game going to the background." : ""),
            "Ask whether the game closed by itself; if so, a log from 0.10.3 or later tells why." + PortalHint(seen) };
    }

    Verdict NothingTechnical(const Seen& seen)
    {
        std::string speed;
        if (!seen.windows.empty())
        {
            std::vector<double> fps;
            fps.reserve(seen.windows.size());
            for (const Window& window : seen.windows)
                fps.push_back(window.fps);
            std::ranges::sort(fps);
            speed = Format(", at %.0f fps most of the time", fps[fps.size() / 2]);
        }
        return { "nothing", Kind::Nothing, Sureness::Likely,
            "The game ran without an error" + speed +
                ": a bug of the game, its picture or its sound, which a log does not show.",
            AskMoment(seen) };
    }

    // The order: what stopped the game first, then what spoilt it, then what the log cannot say.
    constexpr Verdict (*Rules[])(const Seen&) = { NotALog, NotInstalled, NoGraphicsCard, WrongFile, PhoneTextures,
        WeakGpu, Crash, DeviceLost, Stopped, LowMemory, Online, Frozen, Slow, Portal, Sound, OtherError, OnlineGame,
        OnePart, TooShort, NoEnd };

    const char* Name(Kind kind)
    {
        switch (kind)
        {
        case Kind::Crash: return "Crash";
        case Kind::Slowness: return "Slowness";
        case Kind::Picture: return "Picture";
        case Kind::Portal: return "Portal";
        case Kind::Online: return "Online";
        case Kind::Install: return "Install or files";
        case Kind::Sound: return "Sound";
        case Kind::Controls: return "Controls";
        case Kind::Nothing: return "Nothing technical in the log";
        case Kind::Elsewhere: return "Not in this log";
        }
        return "";
    }

    std::string Sentence(const Verdict& verdict)
    {
        const char* sure = verdict.sure == Sureness::Sure     ? "sure"
                           : verdict.sure == Sureness::Likely ? "likely"
                                                              : "not known";
        return std::string(Name(verdict.kind)) + " (" + sure + "): " + verdict.cause;
    }
}

std::vector<Verdict> logtext::Verdicts(const std::string& log, const About& about)
{
    const Seen seen = Look(log, about);
    std::vector<Verdict> out;
    for (const auto rule : Rules)
        if (Verdict verdict = rule(seen); !verdict.cause.empty())
            out.push_back(std::move(verdict));
    if (out.empty())
        out.push_back(NothingTechnical(seen));
    return out;
}

std::string logtext::VerdictRows(const std::string& log, const About& about)
{
    const std::vector<Verdict> verdicts = Verdicts(log, about);
    std::string out = "Verdict      " + Sentence(verdicts[0]) + "\nWhat to do   " + verdicts[0].next + "\n";
    // One more of another kind: a slow game whose portal was refused too.
    for (const Verdict& other : verdicts)
        if (other.kind != verdicts[0].kind && other.kind != Kind::Nothing && other.kind != Kind::Elsewhere &&
            other.sure != Sureness::NotKnown)
        {
            out += "Also         " + Sentence(other) + "\n";
            break;
        }
    if (const std::string moment = Look(log, about).moment; !moment.empty())
        out += "Reported     " + moment + "\n";
    return out;
}

std::string logtext::WithEarlierRun(const std::string& summary, const std::string& earlier)
{
    const Ending ending = HowItEnded(earlier);
    if (ending.end != End::Crash && ending.end != End::Stopped)
        return summary;
    const std::string said = Sentence(Verdicts(earlier, {})[0]);
    if (const size_t moment = summary.find("\nReported     "); moment != std::string::npos)
        return summary.substr(0, moment + 1) + "Run before   " + said + "\n" + summary.substr(moment + 1);
    const size_t verdict = summary.find("Verdict      ");
    return verdict == std::string::npos
               ? summary
               : summary.substr(0, verdict) + "Verdict      In the run before this one: " + said + "\nThis run     " +
                     summary.substr(verdict + 13);
}

std::string logtext::WithoutEnd(const std::string& log)
{
    // The lines that came with "[end]": the time in front, or the game's own line in the header.
    bool writesEnd = log.empty(), captured = false;
    for (size_t at = 0; at < log.size() && !writesEnd;)
    {
        const size_t end = std::min(log.find('\n', at), log.size());
        double seconds = -1;
        const std::string_view line = WithoutTime(std::string_view(log).substr(at, end - at), &seconds);
        writesEnd = seconds >= 0 || line.starts_with("[game] ");
        captured = captured || line.starts_with("# Arkeyan Launcher ");
        at = end + 1;
    }
    // An older game writes no end, but the launcher that keeps its log writes a code once it is over.
    return writesEnd  ? "the log stops without an end: the game was killed, or the computer went off"
           : captured ? "no end in this log: still running when it was copied, or the launcher stopped with it"
                      : "not told: only 0.10.3 and later write how the game ended";
}
