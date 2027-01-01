#include "log_text.h"
#include "log_verdict.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

using namespace std::string_view_literals;

namespace
{
    bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

    bool Digit(char c) { return c >= '0' && c <= '9'; }

    std::string Lower(std::string_view text)
    {
        std::string out(text);
        for (char& c : out)
            c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
        return out;
    }

    // Calls `each` with every line, without its ending.
    template <typename Each>
    void ForLines(std::string_view text, Each each)
    {
        for (size_t at = 0; at < text.size();)
        {
            size_t end = text.find('\n', at);
            if (end == std::string_view::npos)
                end = text.size();
            std::string_view line = text.substr(at, end - at);
            if (!line.empty() && line.back() == '\r')
                line.remove_suffix(1);
            each(line, at);
            at = end + 1;
        }
    }

    void Lasting(char (&text)[48], double seconds)
    {
        const unsigned long long whole = static_cast<unsigned long long>(std::max(seconds, 0.0));
        if (whole < 60)
            snprintf(text, sizeof(text), "%llu s", whole);
        else if (whole < 3600)
            snprintf(text, sizeof(text), "%llu min %llu s", whole / 60, whole % 60);
        else
            snprintf(text, sizeof(text), "%llu h %llu min", whole / 3600, whole / 60 % 60);
    }

    std::string Time(double seconds)
    {
        const uint64_t tenths = uint64_t(std::max(seconds, 0.0) * 10);
        const unsigned long long whole = tenths / 10;
        char text[40];
        if (whole >= 3600)
            snprintf(text, sizeof(text), "%llu:%02llu:%02llu.%u", whole / 3600, whole / 60 % 60, whole % 60,
                unsigned(tenths % 10));
        else
            snprintf(text, sizeof(text), "%llu:%02llu.%u", whole / 60, whole % 60, unsigned(tenths % 10));
        return text;
    }

    // One of the runtime's crash reports starts here: "Fault (" and, in older kits, "[wiiu] exception 0x... at guest
    // address ..." and its like on the other hosts.
    bool StartsCrash(std::string_view line)
    {
        line = logtext::WithoutTime(line);
        for (const std::string_view tag : { "[wiiu] "sv, "[3ds] "sv, "[wii] "sv, "[android] "sv })
            if (line.starts_with(tag))
            {
                line.remove_prefix(tag.size());
                if (line.starts_with("Fault ("))
                    return true;
                if (line.starts_with("exception 0x") || line.starts_with("signal ") || line.starts_with("abort "))
                    return Has(line, " at ") || Has(line, ": an indirect call to ");
                break;
            }
        return line.starts_with("Fault (");
    }

    // Lines that say the same thing over and over: one of each is enough, whatever follows these words.
    constexpr std::string_view Noise[] = { "[gpu] step ", "[wiiu] gx2: ", "[gpu] texture ", "[gpu] video memory after ",
        "[gpu] presents: ", "[gpu] pipeline built at draw time", "[gpu] D3D12 pipeline cache after ", "[loader] ",
        "[perf] audio: ", "[glyphs] ", "[saves] backup 2", "[3ds] CreateThread(",
        "[3ds] srv: ", "[portal] emulated portal ignores ", "[portal] light: ", "[wiiu] surface: " };

    // What a report is read for: never folded.
    constexpr std::string_view Kept[] = { "# ", "[log] ", "[version] ", "[system] ", "[device] ", "[game] ",
        "[settings] ", "[extras] ", "[level] ", "[end] ", "[crash] ", "[netplay] end: " };

    // The line with each number and address as '#': the lines of one shape differ by those only.
    std::string ShapeOf(std::string_view line, uint32_t& most)
    {
        if (std::none_of(line.begin(), line.end(), [](unsigned char c) { return std::isalnum(c) != 0 || c >= 0x80; }))
        {
            most = 0; // the game's own rules, "-----"
            return "-";
        }
        for (const std::string_view start : Noise)
            if (line.starts_with(start))
            {
                most = 1;
                return std::string(start);
            }
        most = 3;
        std::string out;
        for (size_t at = 0; at < line.size();)
        {
            size_t end = at;
            bool number = false;
            for (; end < line.size() && std::isalnum(static_cast<unsigned char>(line[end])) != 0; end++)
                number = number || Digit(line[end]);
            if (end == at)
                out += line[at++];
            else
            {
                if (number)
                    out += '#';
                else
                    out.append(line, at, end - at);
                at = end;
            }
        }
        return out;
    }

    std::vector<std::string_view> Items(std::string_view text)
    {
        std::vector<std::string_view> items;
        while (!text.empty())
        {
            const size_t end = text.find(", ");
            items.push_back(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 2);
        }
        return items;
    }

    void Join(std::string& out, std::string_view item)
    {
        if (item.empty())
            return;
        if (!out.empty())
            out += ", ";
        out += item;
    }

    std::string Shortened(std::string_view text, size_t most)
    {
        std::string out;
        for (const char c : text) // a processor's name is padded with spaces
        {
            if (c == ',' && !out.empty() && out.back() == ' ')
                out.pop_back();
            if (c != ' ' || (!out.empty() && out.back() != ' '))
                out += c;
        }
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        if (out.size() > most)
        {
            size_t end = most;
            while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80)
                end--;
            out.resize(end);
            out += "...";
        }
        return out;
    }

    // How many lines a folded one stands for: "... (x94 more, last at 4:52.1)". The rest is the line itself.
    uint32_t TakeCount(std::string_view& line)
    {
        const size_t at = line.rfind(" (x");
        if (at == std::string_view::npos || !line.ends_with(')') || !Has(line.substr(at), " more"))
            return 1;
        const uint32_t count = uint32_t(std::strtoul(std::string(line.substr(at + 3)).c_str(), nullptr, 10));
        if (count == 0)
            return 1;
        line = line.substr(0, at);
        return count;
    }

    // The number after "# exit code ", as the launcher writes it.
    bool ExitCode(const std::string& log, long long& code)
    {
        const size_t at = log.rfind("\n# exit code ");
        if (at == std::string::npos)
            return false;
        code = std::strtoll(log.c_str() + at + 13, nullptr, 10);
        return true;
    }

    std::string ExitCodeText(long long code)
    {
        const char* why = nullptr;
        switch (uint32_t(code))
        {
        case 0xC0000005: why = "a bad memory access"; break;
        case 0xC0000409: why = "the program stopped itself at once"; break;
        case 0xC00000FD: why = "out of stack"; break;
        case 0xC0000374: why = "damaged memory"; break;
        case 0xC0000135: why = "a missing DLL"; break;
        case 0xC000013A: why = "closed from its console"; break;
        case uint32_t(-6): why = "abort"; break;
        case uint32_t(-9): why = "killed by the system or by hand"; break;
        case uint32_t(-11): why = "a bad memory access"; break;
        case uint32_t(-15): why = "asked to stop by the system"; break;
        default: break;
        }
        char text[96];
        if (uint32_t(code) >= 0xC0000000u && uint32_t(code) < 0xD0000000u)
            snprintf(text, sizeof(text), "exit code 0x%08X", unsigned(uint32_t(code)));
        else
            snprintf(text, sizeof(text), "exit code %lld", code);
        return why != nullptr ? std::string(text) + ", " + why : std::string(text);
    }

    // Where a crash was, from its report: the game's function and what called it, or the guest thread's registers.
    std::string CrashPlace(const std::string& crash)
    {
        std::string place, where;
        ForLines(crash, [&](std::string_view line, size_t) {
            line = logtext::WithoutTime(line);
            if (!place.empty())
                return;
            if (const size_t at = line.find("guest function: "); at != std::string_view::npos)
                place = line.substr(at + 16);
            else if (line.starts_with("[crash] where: "))
                where = line.substr(15);
            else if (line.starts_with("crash thread ") || line.starts_with("[wiiu] crash thread "))
                place = line.substr(line.find("thread "));
            if (place.starts_with("none named") || place.starts_with("unknown"))
                place.clear();
        });
        Join(place, where);
        return Shortened(place, 260);
    }

    // The [log] line's date, as the clock that writes the files counts it; 0 when it says none.
    std::time_t Started(std::string_view line)
    {
        const size_t at = line.find("started ");
        std::tm local{};
        if (at == std::string_view::npos ||
            sscanf(std::string(line.substr(at)).c_str(), "started %d-%d-%d %d:%d:%d", &local.tm_year, &local.tm_mon,
                &local.tm_mday, &local.tm_hour, &local.tm_min, &local.tm_sec) != 6)
            return 0;
        local.tm_year -= 1900;
        local.tm_mon--;
        local.tm_isdst = -1;
        const std::time_t time = std::mktime(&local);
        return time == std::time_t(-1) ? 0 : time;
    }

    std::string_view StartedLine(std::string_view log)
    {
        std::string_view found;
        ForLines(log.substr(0, 4096), [&](std::string_view line, size_t) {
            line = logtext::WithoutTime(line);
            if (const size_t at = line.find(", started ");
                found.empty() && line.starts_with("[log] ") && at != std::string_view::npos)
                found = line.substr(at);
        });
        return found;
    }

    struct Problem
    {
        std::string line, level;
        logtext::Level kind = logtext::Level::None;
        uint32_t count = 0;
        double first = -1;
    };

    // What a log says of its online game: the "[netplay]" lines (netplay/session.cpp, netplay/runtime.cpp).
    struct Online
    {
        std::string mark, side, room, here, there, totals, end;
        std::vector<std::string> events;

        void See(std::string_view line, const std::string& level)
        {
            TakeCount(line);
            const auto after = [line](std::string_view start) {
                return line.starts_with(start) ? line.substr(start.size()) : std::string_view();
            };
            const auto event = [&](std::string text, std::string_view frame) {
                const size_t digits = std::min(frame.find_first_not_of("0123456789"), frame.size());
                text += " at frame " + std::string(frame.substr(0, digits)) + (level.empty() ? "" : " in " + level);
                if (events.size() < 6 && std::find(events.begin(), events.end(), text) == events.end())
                    events.push_back(std::move(text));
            };
            if (std::string_view text = after("start: "); !text.empty())
            {
                side = text.substr(0, text.find(','));
                here = text.substr(std::min(text.size(), side.size() + 2));
            }
            else if (text = after("mark "); !text.empty())
            {
                mark = text.substr(0, text.find(':'));
                const size_t hello = text.find(" s: ");
                there = hello == std::string_view::npos ? std::string_view() : text.substr(hello + 4);
            }
            else if (line.starts_with("room "))
                room = line;
            else if (text = after("totals: "); !text.empty())
                totals = text;
            // "session ": an older kit's only word on it
            else if (text = after(line.starts_with("end: ") || !end.empty() ? "end: " : "session "); !text.empty())
                end = text;
            if (std::string_view text = after("state repaired at frame "); !text.empty())
                event("desync repaired", text);
            else if (text = after("session ended: desync frame "); !text.empty())
                event("desync", text);
            else if (text = after("reconnected after "); !text.empty() && Has(text, "(frame "))
                event("reconnected after " + std::string(text.substr(0, text.find(" ("))),
                    text.substr(text.find("(frame ") + 7));
        }
        void Rows(std::string& out) const;
    };

    // What a log says of its run.
    struct Facts
    {
        std::string launcher, kit, version, os, cpu, gpu, driver, api, window, display, settings, extras, level,
            languages;
        std::string console, title, region, memory;
        std::vector<std::string> game, device, pads, before;
        std::vector<Problem> problems;
        std::string textures;
        std::vector<float> fps;
        bool emulated = false, real = false, online = false;
        Online net;
        double last = -1, levelAt = -1; // the time of the last line, and of the level's start
        std::time_t started = 0;
    };

    Facts Read(const std::string& log)
    {
        Facts facts;
        std::unordered_map<std::string, size_t> known;
        std::string lastShape;
        double beforeAt = 0;
        const std::string crash = logtext::CrashDetails(log);
        const size_t crashAt = log.size() - crash.size();
        ForLines(log, [&](std::string_view line, size_t at) {
            double seconds = -1;
            line = logtext::WithoutTime(line, &seconds);
            facts.last = std::max(facts.last, seconds);
            if (at >= crashAt)
                return;
            const std::string_view whole = line;
            auto after = [&line, whole](std::string_view start) {
                if (!whole.starts_with(start))
                    return false;
                line = whole.substr(start.size());
                return true;
            };
            if (after("[netplay] "))
                facts.net.See(line, facts.level);
            line = whole;
            if (after("# "))
            {
                if (line.starts_with("Arkeyan Launcher "))
                    facts.launcher = line.substr(17);
                else if (line.starts_with("kit "))
                    facts.kit = line.substr(4);
                return;
            }
            if (after("[log] "))
            {
                if (facts.started == 0)
                    facts.started = Started(line);
                return;
            }
            if (after("[version] "))
                facts.version = facts.version.empty() ? std::string(line) : facts.version;
            else if (after("[system] CPU "))
                facts.cpu = line;
            else if (after("[system] runs in: "))
                Join(facts.os, line);
            else if (after("[system] ") && facts.os.empty())
                facts.os = line;
            else if (after("[device] "))
                facts.device.emplace_back(line);
            else if (after("[game] "))
                facts.game.emplace_back(line);
            else if (after("[wiiu] title "))
                facts.title = "title " + std::string(line);
            else if (after("[wiiu] ") && Has(line, " files, region "))
            {
                const long region = std::strtol(std::string(line.substr(line.rfind(' '))).c_str(), nullptr, 10);
                facts.region = region == 1 ? "Japan" : region == 2 ? "America" : region == 4 ? "Europe" : "";
            }
            else if (after("[3ds] CTR-"))
                facts.title = "CTR-" + std::string(line);
            else if (after("[wii] ") && Has(line, ", IOS ") && facts.title.empty())
                facts.title = "disc " + std::string(line.substr(0, line.find(',')));
            else if (after("[gpu] adapter "))
            {
                facts.gpu = line.substr(0, line.find(": vendor"));
                if (const size_t driver = line.rfind(", driver "); driver != std::string_view::npos)
                    facts.driver = line.substr(driver + 2);
            }
            else if (after("[gpu] ") && line.ends_with(" output") && Has(line, " on ") && !Has(line, ";"))
            {
                facts.api = line.substr(0, line.find(" on "));
                if (facts.gpu.empty())
                    facts.gpu = line.substr(facts.api.size() + 4, line.rfind(", ") - facts.api.size() - 4);
            }
            else if (after("[gpu] window "))
            {
                facts.window = line.substr(0, line.find(' '));
                if (const size_t display = line.find("display "); display != std::string_view::npos)
                    facts.display = line.substr(display + 8);
            }
            else if (after("[settings] scale ") || (after("[settings] ") && facts.settings.empty() &&
                                                       (line.starts_with("changed: ") || line == "all as by default")))
            {
                if (whole.starts_with("[settings] scale "))
                {
                    facts.settings = logtext::ChangedSettings(whole.substr(11));
                    facts.extras = logtext::Extras(whole.substr(11));
                }
                else
                    facts.settings = line.starts_with("changed: ") ? line.substr(9) : line;
            }
            else if (after("[extras] "))
                facts.extras = line == "none" ? std::string() : std::string(line);
            else if (after("[texpack] ") && Has(line, " replacement textures in ") && !line.starts_with("0 "))
                Join(facts.textures, std::string(Has(line, "textures-hd") ? "HD textures (" : "texture pack (") +
                                         std::string(line.substr(0, line.find(' '))) + ")");
            else if (after("[language] added: "))
                facts.languages = "added languages (" + std::string(line) + ")";
            else if (after("[netplay] session ") && !line.starts_with("refused"))
                facts.online = true;
            else if (after("[level] ") && line.ends_with(" starts"))
            {
                facts.level = line.substr(0, line.size() - 7);
                facts.levelAt = seconds;
            }
            else if (after("[perf] ") && !line.empty() && Digit(line[0]) && Has(line, " fps"))
            {
                facts.fps.push_back(std::strtof(std::string(line).c_str(), nullptr));
                if (const size_t memory = line.rfind("resident memory "); memory != std::string_view::npos)
                    facts.memory = line.substr(memory + 16);
                else if (line.ends_with(" MB"))
                    facts.memory = line.substr(line.rfind(", ") + 2);
            }
            else if (after("[portal] "))
            {
                facts.emulated = facts.emulated || line.starts_with("emulated") || line.starts_with("mode emulated");
                facts.real = facts.real || (Has(line, " connected") && !line.starts_with("mode"));
            }
            else if (after("[input] gamepad "))
            {
                const size_t open = line.find('"'), close = line.find('"', open + 1);
                if (close != std::string_view::npos)
                    if (std::string name(line.substr(open + 1, close - open - 1));
                        std::find(facts.pads.begin(), facts.pads.end(), name) == facts.pads.end())
                        facts.pads.push_back(std::move(name));
            }

            std::string_view shown = whole;
            const uint32_t count = TakeCount(shown);
            if (const logtext::Level kind = logtext::LevelOf(shown); kind != logtext::Level::None)
            {
                uint32_t most = 0;
                const auto [place, added] = known.try_emplace(ShapeOf(shown, most), facts.problems.size());
                if (added)
                    facts.problems.push_back({ std::string(shown), facts.level, kind, 0, seconds });
                facts.problems[place->second].count += count;
            }
            uint32_t most = 0;
            std::string shape = ShapeOf(whole, most);
            const bool registers = whole.starts_with("lr ") || (whole.size() > 1 && whole[0] == 'r' && Digit(whole[1]));
            const bool header = std::any_of(
                std::begin(Kept), std::end(Kept), [&](std::string_view start) { return whole.starts_with(start); });
            // A kind of line that comes all the time tells little, but more than one from long before the end.
            const bool telling = most > 1 || seconds - beforeAt > 10;
            if (telling && !registers && !whole.starts_with("[perf] ") && (!header || whole.starts_with("[level] ")))
            {
                if (!facts.before.empty() && lastShape == shape)
                    facts.before.pop_back();
                else if (facts.before.size() == 3)
                    facts.before.erase(facts.before.begin());
                lastShape = std::move(shape);
                beforeAt = seconds;
                facts.before.push_back((seconds >= 0 ? Time(seconds) + "  " : std::string()) + std::string(whole));
            }
        });
        return facts;
    }

    void Row(std::string& out, const char* name, const std::string& text)
    {
        if (text.empty())
            return;
        out += (*name == 0 ? std::string("    ") : std::string(name) + ": ") + text + "\n";
    }

    void Online::Rows(std::string& out) const
    {
        std::string first = side;
        Join(first, room);
        Join(first, mark.empty() ? "" : "mark " + mark + " (the same in the other player's log)");
        const char* name = "Online";
        const auto row = [&](const std::string& text) {
            Row(out, text.empty() ? "" : std::exchange(name, ""), Shortened(text, 220));
        };
        row(first);
        row(here.empty() ? "" : "this PC: " + here);
        row(there.empty() ? "" : "the other PC: " + there);
        for (size_t at = 0; at < totals.size();)
        {
            const size_t next = std::min(totals.find("; ", at), totals.size());
            row(totals.substr(at, next - at));
            at = next + 2;
        }
        for (const std::string& event : events)
            row(event);
        row(end.empty() ? "" : "ended: " + end);
    }

    double Lasted(const Facts& facts, const logtext::About& about)
    {
        if (facts.last >= 0)
            return facts.last;
        const double seconds =
            facts.started != 0 && about.written != 0 ? std::difftime(about.written, facts.started) : 0;
        return seconds > 0 && seconds < 7 * 86400 ? seconds : 0; // a clock that was set meanwhile
    }

    // What happened. `alone`: without the log under it, so with the lines a reader would look for there.
    std::string Head(const std::string& log, const logtext::About& about, const Facts& facts, bool alone)
    {
        const logtext::Ending ending = logtext::HowItEnded(log, about);
        std::string out = logtext::VerdictRows(log, about);
        if (const std::string_view started = StartedLine(log); started.size() > 29)
            Row(out, "Started", std::string(started.substr(10, 19)));
        const double lasted = Lasted(facts, about);
        const bool told = ending.end == logtext::End::Crash || ending.end == logtext::End::Stopped,
                   reported = Has(out, "\nReported: "); // from the game, with its time and its level
        std::string ended = told ? "" : ending.text;
        if (lasted > 0 && !Has(ended, ", after "))
            ended += (ended.empty()                            ? "after "
                         : ending.end == logtext::End::Running ? ", for "
                                                               : ", after ") +
                     logtext::Duration(lasted);
        if (!reported || ending.end != logtext::End::Running)
            Row(out, "Ended", ended);
        if (!facts.level.empty() && !reported)
        {
            std::string level = facts.level;
            if (facts.levelAt >= 0 && facts.last > facts.levelAt)
                level += ", for " + logtext::Duration(facts.last - facts.levelAt);
            Row(out, "Level", level);
        }
        if (!alone)
            return out;
        if (ending.end == logtext::End::Crash)
            Row(out, "Crashed in", CrashPlace(logtext::CrashDetails(log)));
        if (ending.end != logtext::End::Normal && ending.end != logtext::End::Running)
            for (size_t i = 0; i < facts.before.size(); i++)
                Row(out, i == 0 ? "Just before" : "", Shortened(facts.before[i], 150));
        return out;
    }

    std::string Details(const Facts& facts, const logtext::About& about)
    {
        std::string out, game = facts.game.empty() ? about.game : std::string();
        for (const std::string& line : facts.game)
            Join(game, line);
        Join(game, facts.title);
        Join(game, facts.region);
        Row(out, "Game", game);
        Row(out, "Launcher", about.launcher.empty() ? facts.launcher : about.launcher);
        Row(out, "Kit", about.kit.empty() ? facts.kit : about.kit);
        Row(out, "Version", facts.version);
        Row(out, "OS", facts.os);
        for (const std::string& device : facts.device)
            Row(out, "Device", device);
        Row(out, "CPU", Shortened(facts.cpu, 200));
        std::string gpu = facts.gpu;
        Join(gpu, facts.api);
        Join(gpu, facts.driver);
        Row(out, "GPU", gpu);
        std::string screen = facts.window.empty() ? "" : "window " + facts.window;
        Join(screen, facts.display.empty() ? "" : "display " + facts.display);
        Row(out, "Screen", screen);
        Row(out, "Settings", facts.settings);
        std::string extras = facts.textures;
        Join(extras, facts.languages);
        unsigned width = 0, height = 0;
        if (sscanf(facts.window.c_str(), "%ux%u", &width, &height) == 2 && width * 10 > height * 19 &&
            !Has(facts.settings, "aspect 16:9"))
            Join(extras, "wide picture (21:9)");
        Row(out, "Extras", extras);
        std::string played = facts.real       ? (facts.emulated ? "real and virtual portal" : "real portal")
                             : facts.emulated ? "virtual portal"
                                              : "";
        for (const std::string& pad : facts.pads)
            Join(played, pad);
        Row(out, "Played with", played);
        if (!facts.fps.empty())
        {
            std::vector<float> fps = facts.fps;
            std::sort(fps.begin(), fps.end());
            char text[96];
            snprintf(text, sizeof(text), "%.0f fps, %.0f at the lowest (over 10 s)", fps[fps.size() / 2], fps[0]);
            Row(out, "Speed", text);
        }
        Row(out, "Memory", facts.memory);
        facts.net.Rows(out);
        return out;
    }

    // The errors and warnings, once each, when the log they are in does not come whole.
    std::string Problems(const Facts& facts)
    {
        if (facts.problems.empty())
            return {};
        std::vector<Problem> problems = facts.problems;
        std::stable_sort(
            problems.begin(), problems.end(), [](const Problem& a, const Problem& b) { return a.kind > b.kind; });
        constexpr size_t Most = 12;
        std::string out = "Problems:\n";
        for (size_t i = 0; i < std::min(Most, problems.size()); i++)
        {
            const Problem& problem = problems[i];
            std::string when = problem.first >= 0 ? Time(problem.first) : "";
            if (!problem.level.empty())
                when += (when.empty() ? "in " : " in ") + problem.level;
            out += "    x" + std::to_string(problem.count) + (when.empty() ? "" : ", " + when) + ": " +
                   Shortened(problem.line, 160) + "\n";
        }
        if (problems.size() > Most)
            out += "    and " + std::to_string(problems.size() - Most) + " other kinds, in the log\n";
        return out;
    }

    // The clear log as it is read: "[18:05:28] [gpu/WARN]: ...", the time of day, the part of the game and the level on
    // each line. What `above` says already is left out.
    std::string Styled(const std::string& clear, const std::string& above)
    {
        int hour = 0, minute = 0, second = 0;
        if (sscanf(std::string(StartedLine(clear)).c_str(), ", started %*d-%*d-%*d %d:%d:%d", &hour, &minute,
                &second) != 3)
            hour = minute = second = 0;
        std::string out;
        ForLines(clear, [&](std::string_view line, size_t) {
            double seconds = -1;
            line = logtext::WithoutTime(line, &seconds);
            const logtext::Level level = logtext::LevelOf(line);
            std::string_view tag = "main";
            if (const size_t close = line.find("] ");
                line.starts_with('[') && close < 20 && line.find_first_of(" /") > close)
            {
                tag = line.substr(1, close - 1);
                line.remove_prefix(close + 2);
                if ((tag == "log" && Has(line, ", started ")) || tag == "extras")
                    return; // "Started", "Settings"
                for (const std::string_view header : { "version"sv, "system"sv, "device"sv, "game"sv, "settings"sv })
                    if (tag == header)
                        for (const std::string_view start : { "CPU "sv, "runs in: "sv, "changed: "sv, ""sv })
                            if (line.starts_with(start) && Has(above, line.substr(start.size())))
                                return;
                for (const std::string_view said : { "ERROR: "sv, "WARNING: "sv })
                    if (line.starts_with(said))
                        line.remove_prefix(said.size());
            }
            else if (line.starts_with("# "))
            {
                tag = "launcher";
                line.remove_prefix(2);
                for (const std::string_view start : { "Arkeyan Launcher "sv, "kit "sv })
                    if (line.starts_with(start) && Has(above, line.substr(start.size())))
                        return;
            }
            if (line.empty())
                return;
            if (seconds >= 0)
            {
                const unsigned at = unsigned(hour * 3600 + minute * 60 + second) + unsigned(seconds);
                char clock[24];
                snprintf(clock, sizeof(clock), "[%02u:%02u:%02u] ", at / 3600 % 24, at / 60 % 60, at % 60);
                out += clock;
            }
            out.append("[").append(tag).append(level == logtext::Level::Error     ? "/ERROR]: "
                                               : level == logtext::Level::Warning ? "/WARN]: "
                                                                                  : "/INFO]: ");
            const size_t last = line.rfind(" more, last at "); // the line's own time is close enough
            if (last != std::string_view::npos && line.ends_with(')'))
                out.append(line.substr(0, last)).append(" more)");
            else
                out += line;
            out += '\n';
        });
        return out;
    }

    std::string WithoutTimes(const std::string& text)
    {
        std::string out;
        ForLines(text, [&](std::string_view line, size_t) { out.append(logtext::WithoutTime(line)) += '\n'; });
        return out;
    }
}

std::string logtext::Duration(double seconds)
{
    char text[48];
    Lasting(text, seconds);
    return text;
}

std::string logtext::HeaderLines(const Header& header)
{
    std::string out = "[log] " + (header.file.empty() ? "no log file" : header.file) +
                      (header.started.empty() ? "" : ", started " + header.started + " (local time)") + "\n";
    out += "[version] ArkeyanRuntime " + header.version + ", build " +
           (header.build.empty() ? "unknown" : header.build) + "\n";
    out += "[system] " + header.system + "\n";
    if (!header.session.empty())
        out += "[system] runs in: " + header.session + "\n";
    out += "[system] CPU " + Shortened(header.cpu, 200) + ", " + std::to_string(header.cores) + " logical cores, AVX " +
           (header.avx ? "yes" : "no") + ", AVX2 " + (header.avx2 ? "yes" : "no") + "; " +
           std::to_string(header.ramMB) + " MB RAM" +
           (header.freeMB > 0 ? ", " + std::to_string(header.freeMB) + " MB free" : "") + "\n";
    for (const std::string& device : header.device)
        out += "[device] " + device + "\n";
    if (!header.game.empty())
        out += "[game] " + header.game + (header.console.empty() ? "" : ", " + header.console) +
               (header.gameVersion.empty() ? "" : ", port " + header.gameVersion) + "\n";
    if (!header.settings.empty())
        out += "[settings] " + header.settings + "\n";
    return out;
}

std::string logtext::HideAddresses(std::string_view text)
{
    const auto hex = [](char c) { return Digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); };
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    // The length of the address at `at`, 0 when there is none.
    const auto v4 = [&](size_t at) -> size_t {
        size_t end = at;
        for (int part = 0; part < 4; part++)
        {
            if (part > 0)
            {
                if (end >= text.size() || text[end] != '.')
                    return 0;
                end++;
            }
            const size_t start = end;
            int value = 0;
            for (; end < text.size() && Digit(text[end]) && end - start < 4; end++)
                value = value * 10 + (text[end] - '0');
            if (end == start || end - start > 3 || value > 255)
                return 0;
        }
        // "10.0.26100.1" stays by its size; a fifth part is a version too.
        return end < text.size() &&
                       (word(text[end]) || (text[end] == '.' && end + 1 < text.size() && Digit(text[end + 1])))
                   ? 0
                   : end - at;
    };
    const auto v6 = [&](size_t at) -> size_t {
        size_t end = at, colons = 0, group = 0;
        bool pair = false, digit = false;
        for (; end < text.size() && (hex(text[end]) || text[end] == ':'); end++)
        {
            group = text[end] == ':' ? 0 : group + 1;
            digit = digit || Digit(text[end]);
            colons += text[end] == ':';
            pair = pair || (text[end] == ':' && end > at && text[end - 1] == ':');
            if (group > 4)
                return 0;
        }
        while (end > at && text[end - 1] == ':' && !(end - at >= 2 && text[end - 2] == ':')) // "address: why"
            end--, colons--;
        if (colons > 7 || colons < 2 || !digit || (!pair && colons != 7) || (end < text.size() && word(text[end])))
            return 0;
        if (end < text.size() && text[end] == '.') // ::ffff:192.0.2.1
        {
            const size_t last = text.substr(0, end).rfind(':') + 1;
            if (const size_t tail = v4(last); tail > 0)
                end = last + tail;
        }
        if (end < text.size() && text[end] == '%') // the network card
            for (end++; end < text.size() && word(text[end]);)
                end++;
        return end - at;
    };
    std::string out;
    out.reserve(text.size());
    for (size_t at = 0; at < text.size();)
    {
        const bool starts = at == 0 || (!word(text[at - 1]) && text[at - 1] != '.' && text[at - 1] != ':');
        const bool opens = at == 0 || (!word(text[at - 1]) && text[at - 1] != '.');
        size_t length = 0;
        if (starts && (hex(text[at]) || text[at] == ':'))
            length = v6(at);
        if (length == 0 && opens && Digit(text[at]) && !text.substr(0, at).ends_with("driver "))
            length = v4(at);
        if (length == 0)
        {
            out += text[at++];
            continue;
        }
        at += length;
        out += "<address>";
        const size_t port = at + (at < text.size() && text[at] == ']' ? 1 : 0);
        if (port + 1 < text.size() && text[port] == ':' && Digit(text[port + 1]))
        {
            out += text.substr(at, port - at);
            for (at = port + 1; at < text.size() && Digit(text[at]);)
                at++;
        }
    }
    return out;
}

void logtext::EndLine(char (&line)[160], Reason reason, int code, double seconds)
{
    char game[64], lasted[48];
    snprintf(game, sizeof(game), "ERROR: the game stopped by itself with code %d", code);
    const char* text = ""; // NOLINT(clang-analyzer-deadcode.DeadStores)
    switch (reason)
    {
    case Reason::Player: text = "closed by the player"; break;
    case Reason::Game: text = code == 0 ? "ended by the game itself" : game; break;
    case Reason::Error: text = "ERROR: stopped on an error (the lines above say which)"; break;
    case Reason::Crash: text = "crash"; break;
    case Reason::Restart: text = "started again with Vulkan: Direct3D 12 showed nothing"; break;
    }
    Lasting(lasted, seconds);
    snprintf(line, sizeof(line), "[end] %s, after %s\n", text, lasted);
}

std::string_view logtext::WithoutTime(std::string_view line, double* seconds)
{
    size_t at = 0, colons = 0;
    while (at < line.size() && line[at] == ' ')
        at++;
    double value = 0, part = 0;
    const size_t first = at;
    for (; at < line.size() && (Digit(line[at]) || line[at] == ':'); at++)
        if (line[at] == ':')
        {
            value = (value + part) * 60;
            part = 0;
            colons++;
        }
        else
            part = part * 10 + (line[at] - '0');
    if (at == first || colons == 0 || at + 2 >= line.size() || line[at] != '.' || !Digit(line[at + 1]) ||
        line[at + 2] != ' ')
        return line;
    if (seconds != nullptr)
        *seconds = value + part + (line[at + 1] - '0') / 10.0;
    return line.substr(at + 3);
}

logtext::Level logtext::LevelOf(std::string_view line)
{
    line = WithoutTime(line);
    if (StartsCrash(line) || Has(line, "] ERROR: "))
        return Level::Error;
    if (Has(line, "] WARNING: "))
        return Level::Warning;
    for (const std::string_view start : Kept)
        if (line.starts_with(start))
            return Level::None;
    if (line.starts_with("[perf] ") || Has(line, "SDL disk i/o audio") || Has(line, "  Writing to file ["))
        return Level::None;
    std::string text = Lower(line);
    // A name is not a report: a file's, a function's ("igCafeErrorViewer") or a count of none.
    for (const std::string_view harmless :
        { "0 failed"sv, "0 invalid"sv, "none found"sv, "error viewer"sv, "errorviewer"sv, "erroreula"sv, "0 errors"sv,
            "no error"sv, "not found at startup"sv, "error: )"sv, "0 unavailable"sv })
        for (size_t at = text.find(harmless); at != std::string::npos; at = text.find(harmless))
        {
            if (Digit(harmless[0]) && at > 0 && (Digit(text[at - 1]) || text[at - 1] == '.'))
                break; // "10 failed"
            text.erase(at, harmless.size());
        }
    if (Has(text, "a call to 0x00000000, which is not a function"))
        return Level::Warning; // every Wii U game: the console's own error and keyboard windows, which are not there
    for (const std::string_view word :
        { "device removed"sv, "device was removed"sv, "device_lost"sv, "device lost"sv, "which is not a function"sv,
            "not a translated function"sv, "outside the translated code"sv, "there is no function"sv,
            "unrecompiled guest code"sv, "stopped itself at"sv, "could not be written"sv, "was not written"sv,
            "cannot write"sv, "out of memory"sv, "not enough memory"sv, "no translated "sv, "cannot start"sv,
            "is not the executable"sv, "is not an xbox 360"sv, "desync frame"sv, "initialization failed"sv })
        if (Has(text, word))
            return Level::Error;
    for (const std::string_view word :
        { "refused"sv, "failed"sv, "cannot "sv, "can't "sv, "could not"sv, "unavailable"sv, " error"sv, "error:"sv,
            "error("sv, "missing"sv, "not found"sv, "invalid"sv, "is not used:"sv, "not implemented"sv,
            "connection lost"sv, "backup failed"sv, "watchdog"sv, "is damaged"sv })
        if (Has(text, word))
            return Level::Warning;
    return Level::None;
}

std::string logtext::Clearer::Feed(std::string_view text, double seconds)
{
    std::string out;
    m_now = seconds;
    for (size_t at = 0; at < text.size();)
    {
        const size_t end = text.find('\n', at);
        if (end == std::string_view::npos)
        {
            m_part += text.substr(at);
            break;
        }
        if (m_part.empty())
            Line(text.substr(at, end - at), out);
        else
        {
            m_part += text.substr(at, end - at);
            Line(std::exchange(m_part, std::string()), out);
        }
        at = end + 1;
    }
    // The counts, often at first (a start that hangs), then once a minute: a game that is killed loses few.
    if (m_timed && m_now - m_heldSince >= std::clamp(m_now / 2, 5.0, 60.0))
        PutHeld(out);
    return out;
}

std::string logtext::Clearer::Finish(double seconds)
{
    std::string out;
    m_now = std::max(m_now, seconds);
    if (!m_part.empty())
        Line(std::exchange(m_part, std::string()), out);
    PutPerf(out);
    PutHeld(out);
    if (m_left > 0)
        Put("[log] " + std::to_string(m_left) + " of " + std::to_string(m_lines) +
                " lines are folded above; the game's own Arkeyan.log has each of them",
            out);
    m_left = 0;
    return out;
}

void logtext::Clearer::Put(std::string_view line, std::string& out)
{
    if (m_timed)
    {
        const std::string time = Time(m_now);
        out.append(time.size() < 8 ? 8 - time.size() : 0, ' ');
        out += time + " ";
    }
    out += line;
    out += '\n';
}

void logtext::Clearer::PutPerf(std::string& out)
{
    if (!std::exchange(m_perf.pending, false))
        return;
    char text[200];
    int size = snprintf(text, sizeof(text), "[perf] %.1f fps (p95 %.1f ms", m_perf.fps, m_perf.p95);
    if (m_perf.late >= 0.5f)
        size += snprintf(text + size, sizeof(text) - size_t(size), ", %.0f%% of the frames uneven", m_perf.late);
    size += snprintf(text + size, sizeof(text) - size_t(size), "), %u draws", m_perf.draws);
    if (m_perf.busy >= 0)
        snprintf(text + size, sizeof(text) - size_t(size), ", GPU thread %.0f%% busy", m_perf.busy);
    Put(std::string(text) + (m_perf.memory.empty() ? "" : ", " + m_perf.memory), out);
    m_perf = {};
    if (!m_timed && ++m_periods >= 6) // a minute: a period is 10 s
        PutHeld(out);
}

void logtext::Clearer::PutHeld(std::string& out)
{
    m_heldSince = m_now;
    m_periods = 0;
    std::vector<Shape*> held;
    for (auto& [name, shape] : m_shapes)
        if (shape.held > 0)
            held.push_back(&shape);
    std::sort(held.begin(), held.end(), [](const Shape* a, const Shape* b) { return a->order < b->order; });
    for (Shape* shape : held)
    {
        std::string line = std::move(shape->line);
        if (shape->held > 1)
        {
            line += " (x" + std::to_string(shape->held) + " more";
            if (m_timed && m_now - shape->last >= 1)
                line += ", last at " + Time(shape->last);
            line += ")";
            m_left += shape->held - 1;
        }
        shape->held = 0;
        shape->line.clear();
        Put(line, out);
    }
}

void logtext::Clearer::Line(std::string_view line, std::string& out)
{
    if (!line.empty() && line.back() == '\r')
        line.remove_suffix(1);
    if (line.empty())
        return;
    m_lines++;
    if (m_whole || line.starts_with("# "))
    {
        Put(line, out);
        return;
    }
    if (line.starts_with("[perf] "))
    {
        const std::string text(line.substr(7));
        float share[4] = {}, hz = 0, median = 0;
        char mode[32];
        unsigned frames = 0;
        if (sscanf(text.c_str(), "display %f Hz, vsync %31[^:]: %u frames shown, for 1 refresh %f%%, 2: %f%%, 3: %f%%",
                &hz, mode, &frames, &share[0], &share[1], &share[2]) == 6)
        {
            PutPerf(out);
            m_perf.late = 100 - *std::max_element(share, share + 3);
            m_left++;
            return;
        }
        if (Perf next; sscanf(text.c_str(), "%f fps; frame median %f ms, p95 %f ms; per frame: %u draws", &next.fps,
                           &median, &next.p95, &next.draws) == 4)
        {
            PutPerf(out);
            next.late = m_perf.late;
            next.pending = true;
            if (const size_t memory = text.rfind("resident memory "); memory != std::string::npos)
                next.memory = text.substr(memory + 16);
            m_perf = std::move(next);
            return;
        }
        if (text.starts_with("render thread per frame:"))
        {
            m_left++;
            return;
        }
        if (sscanf(text.c_str(), "GPU thread busy %f%%", &m_perf.busy) == 1)
        {
            m_left++;
            PutPerf(out);
            return;
        }
    }
    else
        PutPerf(out);

    const bool level = line.starts_with("[level] "), end = line.starts_with("[end] ");
    if (StartsCrash(line) || end || level)
        PutHeld(out);
    if (end && m_left > 0)
        out += Finish(m_now);
    if (StartsCrash(line))
        m_whole = true;
    if (line.starts_with("[settings] scale "))
    {
        const std::string changed = ChangedSettings(line.substr(11)), extras = Extras(line.substr(11));
        Put(changed == "all as by default" ? "[settings] " + changed : "[settings] changed: " + changed, out);
        Put("[extras] " + (extras.empty() ? "none" : extras), out);
        return;
    }
    if (m_whole ||
        std::any_of(std::begin(Kept), std::end(Kept), [&](std::string_view k) { return line.starts_with(k); }))
    {
        Put(line, out);
        return;
    }
    uint32_t most = 0;
    std::string name = ShapeOf(line, most);
    if (m_shapes.size() >= 4096 && !m_shapes.contains(name)) // hours of play: the shapes seen start again
    {
        PutHeld(out);
        m_shapes.clear();
    }
    Shape& shape = m_shapes[std::move(name)];
    if (most == 0)
    {
        m_left++;
        return;
    }
    if (shape.shown < most)
    {
        shape.shown++;
        Put(line, out);
        return;
    }
    shape.held++;
    shape.last = m_now;
    shape.order = ++m_order;
    shape.line = line;
}

std::string logtext::Clear(const std::string& log)
{
    int looked = 0;
    bool timed = false;
    ForLines(std::string_view(log).substr(0, 8192), [&](std::string_view line, size_t) {
        double seconds = -1;
        if (!line.empty() && !line.starts_with("# ") && looked++ < 20)
            WithoutTime(line, &seconds);
        timed = timed || seconds >= 0;
    });
    if (timed)
        return log;
    Clearer clearer(false);
    std::string out = clearer.Feed(log);
    // The launcher's own last line stays the last one.
    const std::string rest = clearer.Finish();
    const size_t code = out.rfind("# exit code ");
    return code == std::string::npos ? out + rest : out.substr(0, code) + rest + out.substr(code);
}

std::string logtext::CrashDetails(const std::string& log)
{
    size_t start = std::string::npos;
    ForLines(log, [&](std::string_view line, size_t at) {
        if (StartsCrash(line))
            start = at;
    });
    return start == std::string::npos ? std::string() : log.substr(start);
}

std::string logtext::ChangedSettings(std::string_view settings)
{
    // DescribeSettings' words for the defaults (settings_test.cpp checks that they are all here).
    static constexpr std::string_view Defaults[] = { "scale auto", "vsync 1", "windowed", "anisotropy 1",
        "fps limit 30", "intro movies played", "input auto", "keyboard player shared", "gamepad first", "keys default",
        "glyphs auto", "language game", "voices game", "fps auto fallback on" };
    std::string out;
    for (const std::string_view item : Items(settings))
        if (std::find(std::begin(Defaults), std::end(Defaults), item) == std::end(Defaults))
            Join(out, item);
    return out.empty() ? "all as by default" : out;
}

std::string logtext::Extras(std::string_view settings)
{
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 16> Names = { {
        { "fps limit 60", "60 FPS" },
        { "intro movies skipped", "start-up movies skipped" },
        { "real toy copies", "copies of the real toys" },
        { "shared collection", "shared collection" },
        { "aspect fill", "picture fills the window" },
        { "texture dump", "texture dump" },
        { "original resolution", "original resolution" },
        { "nightmare from the start", "nightmare mode from the start" },
        { "four players", "four players" },
        { "hud edge ", "player panels moved to " },
        { "cheats ", "cheats: " },
        { "xp and gold ", "XP and gold " },
        { "no xp", "no XP" },
        { "upscaler ", "upscaler " },
        { "frame generation", "frame generation" },
        { "debug screen", "debug screen" },
    } };
    std::string out;
    for (const std::string_view item : Items(settings))
        for (const auto& [start, name] : Names)
            if (item.starts_with(start) && (start.back() == ' ' || item == start || start == "debug screen"))
            {
                Join(out, std::string(name) + std::string(start.back() == ' ' ? item.substr(start.size()) : ""));
                break;
            }
    return out;
}

logtext::Ending logtext::HowItEnded(const std::string& log, const About& about)
{
    long long code = 0;
    const bool exited = ExitCode(log, code);
    if (const std::string crash = CrashDetails(log); !crash.empty())
    {
        std::string_view line = std::string_view(crash).substr(0, crash.find('\n'));
        line = WithoutTime(line);
        if (line.starts_with('['))
            line.remove_prefix(line.find(' ') + 1);
        std::string text(line);
        if (text.starts_with("Fault ("))
        {
            text.erase(0, 7);
            if (const size_t close = text.find(')'); close != std::string::npos)
                text.erase(close, 1);
        }
        if (const size_t bad = text.find("0xC0000005"); bad != std::string::npos)
            text.insert(bad + 10, " (a bad memory access)");
        return { End::Crash, "crash: " + Shortened(text, 200) };
    }
    std::string said;
    bool main = false;
    ForLines(log, [&](std::string_view line, size_t) {
        line = WithoutTime(line);
        if (line.starts_with("[end] "))
            said = line.substr(6);
        main = main || line.starts_with("Main thread exited with");
    });
    if (!said.empty())
    {
        const End end = said.starts_with("crash") ? End::Crash : said.starts_with("ERROR") ? End::Stopped : End::Normal;
        if (exited && code != 0 && end == End::Normal && code != 75)
            return { End::Stopped, said + ", then " + ExitCodeText(code) };
        return { end, said };
    }
    if (exited && code == 75)
        return { End::Normal, "started again with Vulkan: Direct3D 12 showed nothing" };
    if (exited && code != 0)
        return { End::Stopped, "stopped with " + ExitCodeText(code) + ", and no reason in this log" };
    if (exited || main)
        return { End::Normal, "closed normally" };
    if (about.running)
        return { End::Running, "still running when this was copied" };
    return { End::Unknown, WithoutEnd(log) };
}

std::string logtext::Summary(const std::string& log, const About& about)
{
    const Facts facts = Read(log);
    return Head(log, about, facts, true) + Details(facts, about) + Problems(facts);
}

bool logtext::SameRun(const std::string& log, const std::string& other)
{
    const std::string_view started = StartedLine(log);
    return !started.empty() && started == StartedLine(other);
}

std::string logtext::CutMiddle(const std::string& text, size_t most)
{
    if (text.size() <= most)
        return text;
    constexpr size_t Note = 80;
    const size_t room = most > Note ? most - Note : 0;
    size_t head = text.rfind('\n', room / 3), tail = text.find('\n', text.size() - (room - room / 3));
    head = head == std::string::npos || room == 0 ? 0 : head + 1;
    tail = tail == std::string::npos ? text.size() : tail + 1;
    const auto lines = std::count(text.begin() + std::ptrdiff_t(head), text.begin() + std::ptrdiff_t(tail), '\n');
    return text.substr(0, head) + "(" + std::to_string(lines) + " lines left out here: the log is too long)\n" +
           text.substr(tail);
}

std::string logtext::Report(const std::string& log, const std::string& title, const About& about, const Extra& earlier,
    const std::string& own, size_t most)
{
    std::string text = log;
    Ending ending = HowItEnded(text, about);
    std::string lastLines;
    if (const std::string_view run = StartedLine(log);
        (ending.end == End::Stopped || ending.end == End::Unknown) && !run.empty() && run == StartedLine(own))
    {
        if (const std::string crash = CrashDetails(own); !crash.empty())
        {
            const size_t code = text.rfind("# exit code ");
            text.insert(code == std::string::npos ? text.size() : code,
                (text.empty() || text.back() == '\n' ? "" : "\n") + crash + (crash.back() == '\n' ? "" : "\n"));
            ending = HowItEnded(text, about);
        }
        else if (ending.end == End::Unknown)
        {
            size_t at = own.size();
            for (int i = 0; i < 41 && at != std::string::npos && at > 0; i++)
                at = own.rfind('\n', at - 1);
            lastLines = own.substr(at == std::string::npos || at == 0 ? 0 : at + 1);
        }
    }

    const Facts facts = Read(text);
    const std::string details = Details(facts, about);
    std::string head = Head(text, about, facts, false), end;
    if (ending.end != End::Crash && ending.end != End::Stopped)
        if (const Ending before = HowItEnded(earlier.text); before.end == End::Crash || before.end == End::Stopped)
        {
            head = WithEarlierRun(head, earlier.text);
            About other;
            other.game = earlier.game;
            const std::string crash = CrashDetails(earlier.text);
            end =
                "\n-- The run before: " + earlier.title + " --\n" +
                Head(earlier.text, other, Read(earlier.text), false) + CutMiddle(WithoutTimes(crash), most / 6) +
                CutMiddle(Styled(Clear(earlier.text.substr(0, earlier.text.size() - crash.size())), details), most / 6);
        }
    if (!lastLines.empty())
        end += "\n-- The last lines the game wrote --\n" + Styled(lastLines, "");
    const std::string crash = CrashDetails(text);
    const bool crashed = !crash.empty() || Verdicts(text, about)[0].kind == Kind::Crash;
    std::string out = std::string("---- Arkeyan ") + (crashed ? "Crash " : "") + "Report ----\n" + head +
                      (crash.empty() ? "" : "\n-- Crash --\n" + CutMiddle(WithoutTimes(crash), most / 4)) +
                      "\n-- System Details --\n" + details;
    const std::string heading = "\n-- Log: " + title + " --\n",
                      lines = Styled(Clear(text.substr(0, text.size() - crash.size())), details);
    if (out.size() + heading.size() + lines.size() + end.size() > most)
        out += Problems(facts);
    out += heading;
    const size_t used = out.size() + end.size();
    return out + CutMiddle(lines, most > used ? most - used : 0) + end;
}
