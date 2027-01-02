// ArkeyanLauncherTest's checks for the launcher shell: the install checklist,
// game runs and logs, the updater, settings. Called from launcher_test.cpp's
// main; returns the number of failures.
#include "launcher/android_app.h"
#include "launcher/discord_presence.h"
#include "launcher/env.h"
#include "launcher/game_install.h"
#include "launcher/game_run.h"
#include "launcher/game_settings.h"
#include "launcher/gpu_check.h"
#include "launcher/install_checklist.h"
#include "launcher/launcher.h"
#include "launcher/portal_driver.h"
#include "launcher/portal_toys_client.h"
#include "launcher/problem_report.h"
#include "shared/figures/figure_tag.h"
#include "launcher/report.h"
#include "launcher/shortcut.h"
#include "launcher/updater.h"
#include "shared/collection/datadir.h"
#include "shared/collection/file_list.h"
#include "shared/collection/save_backup.h"
#include "shared/dir_list.h"
#include "shared/collection/json.h"
#include "shared/runtime_names.h"
#include "shared/toybox_socket.h"
#include "test_env.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <miniz.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>

namespace
{
    int g_shellFailures = 0;

#define SHELL_EXPECT(condition)                                                                                        \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__, __LINE__, #condition);                                  \
            g_shellFailures++;                                                                                         \
        }                                                                                                              \
    } while (0)

#include "game_session_checks.h"

    InstallProgress Feed(std::initializer_list<std::pair<const char*, uint64_t>> lines)
    {
        InstallProgress progress;
        progress.state = InstallProgress::State::Running;
        for (const auto& [line, at] : lines)
            progress.Apply(line, at);
        return progress;
    }

    // "Set up the portal": which device it takes, which driver, and what the player reads (portal_driver.h).
    void PortalDriverChecks()
    {
        using namespace portaldriver;
        const std::string portal = "USB\\VID_1430&PID_1F17\\6&2A1F3C&0&3";
        for (const char* service : { "", "xusb22", "xusb21", "libusbK", "libusb0" })
            SHELL_EXPECT(Qualifies(portal, service));
        SHELL_EXPECT(!Qualifies(portal, "WinUSB") && !Qualifies(portal, "WINUSB")); // it works already
        SHELL_EXPECT(!Qualifies(portal, "usbccgp")); // its interfaces carry the drivers
        // Never the HID portal, the Xbox One one, an Activision guitar, a pad, another maker's, or a node that is not USB's.
        for (const char* other : { "USB\\VID_1430&PID_0150\\5&1", "USB\\VID_1430&PID_09AA\\5&1",
                 "USB\\VID_1430&PID_4748\\5&1", "USB\\VID_045E&PID_028E\\5&1", "USB\\VID_24C6&PID_FA00\\5&1",
                 "HID\\VID_1430&PID_1F17\\5&1", "USB\\VID_1430\\5&1", "" })
            SHELL_EXPECT(!Qualifies(other, "") && !Qualifies(other, "xusb22"));

        SHELL_EXPECT(IsWinUsbDevice(L"WINUSB", L"usb\\ms_comp_winusb"));
        SHELL_EXPECT(!IsWinUsbDevice(L"ADB", L"usb\\class_ff&subclass_42&prot_01") &&
                     !IsWinUsbDevice(L"WINUSB_LowerFilter", L"") && !IsWinUsbDevice(L"", L""));

        // The button goes with the message, for that portal only.
        PortalProbeEntry entry{ "usb", "1430", "1f17", "Xbox 360 portal", false,
            "error: an Xbox 360 portal with no driver, ... WinUsb Device; then unplug the portal" };
        SHELL_EXPECT(Offered(entry) && PortalStatusText(entry) ==
                                           "This Xbox 360 portal needs a Windows driver, set once. Windows will ask "
                                           "for your permission.");
        entry.pid = "0150";
        SHELL_EXPECT(!Offered(entry));
        entry.pid = "1f17";
        entry.status = "ok";
        SHELL_EXPECT(!Offered(entry));
        entry.status = "error: cannot open (access denied)";
        SHELL_EXPECT(!Offered(entry));

        // Every outcome has its own words; an exit code that is not ours (Windows' errors, a crash) is a refusal.
        SHELL_EXPECT(FromExitCode(uint32_t(Result::Done)) == Result::Done && Message(Result::Done).empty());
        std::set<std::string> messages;
        for (const Result result :
            { Result::Replug, Result::Gone, Result::NoDriver, Result::Refused, Result::Declined, Result::Late })
        {
            SHELL_EXPECT(FromExitCode(uint32_t(result)) == result && !Message(result).empty());
            messages.insert(Message(result));
        }
        SHELL_EXPECT(messages.size() == 6);
        for (const uint32_t code : { 0u, 1u, 5u, 0xE000020Bu, 0xC0000005u })
            SHELL_EXPECT(FromExitCode(code) == Result::Refused);
#ifdef _WIN32
        // This Windows' own list, read only (Wine has no such file).
        wchar_t windows[MAX_PATH] = L"";
        GetSystemWindowsDirectoryW(windows, MAX_PATH);
        if (std::filesystem::exists(std::filesystem::path(windows) / "INF" / "winusb.inf"))
            SHELL_EXPECT(WindowsHasDriver());
        else
            fprintf(stderr, "portal driver: no winusb.inf here, its list not read\n");
#endif
    }

    void GpuCheckChecks()
    {
        const gpucheck::Result none = gpucheck::Parse("card Card A\r\ncard Card B\r\ncard Card A\r\ngpu none\r\n");
        SHELL_EXPECT(!none.runs && none.cards == (std::vector<std::string>{ "Card A", "Card B" }));
        SHELL_EXPECT(gpucheck::Parse("card Card A\ngpu ok\n").runs);
        SHELL_EXPECT(!gpucheck::Parse("a driver's own line\ngpu none\n").runs);
        // No answer, or one cut short by a driver that crashed: never held against the card.
        SHELL_EXPECT(gpucheck::Parse("").runs && gpucheck::Parse("card Card A\n").runs);
        SHELL_EXPECT(gpucheck::Parse("card Card A\ngpu no").runs);
        SHELL_EXPECT(gpucheck::Run("no-such-launcher").runs); // a check that can't start
    }

    void ChecklistChecks(const std::filesystem::path& scratch)
    {
        using RowState = InstallChecklist::RowState;
        // Nothing yet: eight waiting rows, the first one current.
        InstallChecklist empty = MakeInstallChecklist(Feed({}), 1000);
        SHELL_EXPECT(empty.rows.size() == 8 && empty.current == 0 && empty.overall == 0 && empty.etaMs > 0);
        SHELL_EXPECT(empty.rows.front().title == "Preparing the compiler" && empty.rows.back().id == "finish");
        SHELL_EXPECT(empty.action == "Starting the installer");
        // Builds at once: what the machine can take, or what the player chose; each shares the compilers.
        const MachinePower dual = PowerOf(2, 8), laptop = PowerOf(8, 15), little = PowerOf(16, 7),
                           desktop = PowerOf(12, 15), unknown = PowerOf(0, 0);
        for (const MachinePower& machine : { dual, laptop, little, unknown })
        {
            SHELL_EXPECT(BuildsAtOnce("auto", machine) == 1 && !PlayBesideBuilds("auto", machine));
            SHELL_EXPECT(BuildsAtOnce("3", machine) == 3 && PlayBesideBuilds("1", machine));
        }
        SHELL_EXPECT(BuildsAtOnce("auto", desktop) == 2 && PlayBesideBuilds("auto", desktop));
        SHELL_EXPECT(BuildsAtOnce("1", desktop) == 1 && !PlayBesideBuilds("0", desktop));
        SHELL_EXPECT(BuildsAtOnce("all", dual) == NoBuildLimit && BuildsAtOnce("nonsense", desktop) == 2);
        SHELL_EXPECT(SharedBuildJobs(14, 0) == 14 && SharedBuildJobs(14, 1) == 7 && SharedBuildJobs(15, 2) == 5);
        SHELL_EXPECT(SharedBuildJobs(1, 1) == 1 && SharedBuildJobs(0, 0) == 1);
        SHELL_EXPECT(RoomForBuild(0, 0) && !RoomForBuild(11ull << 30, 1) && RoomForBuild(12ull << 30, 1));
        SHELL_EXPECT(ThreadsBesideGame(0xffff) == 0xf000 && ThreadsBesideGame(0xfff) == 0xe00);
        SHELL_EXPECT(ThreadsBesideGame(0xf) == 0xc && ThreadsBesideGame(0x3) == 0x3 && ThreadsBesideGame(0x1) == 0x1);
        SHELL_EXPECT(StepTimeLeft(60000, 0.25) == 180000 && StepTimeLeft(60000, 1) == 0);
        SHELL_EXPECT(StepTimeLeft(1000, 0.5) == -1 && StepTimeLeft(60000, 0) == -1);
        InstallProgress waiting;
        waiting.steps.push_back({ "wait", "Waiting for another game to finish", 1000, 0 });
        waiting.state = InstallProgress::State::Running;
        InstallChecklist queued = MakeInstallChecklist(waiting, 2000);
        SHELL_EXPECT(queued.rows.front().id == "wait" && queued.current == 0 &&
                     queued.rows.front().title == "Waiting for another game to finish");
        SHELL_EXPECT(std::none_of(empty.rows.begin(), empty.rows.end(), [](const auto& r) { return r.id == "wait"; }));
        {
            // A time left from the start, from each game's usual step times: SuperChargers with 7 compilers
            // (a 16 GB PC with 12 threads) takes about 4 min, with 15 compilers about 2.
            InstallProgress start = Feed({});
            start.threads = 12;
            start.jobs = 7;
            const int64_t seven = MakeInstallChecklist(start, 1000, "superchargers").etaMs;
            SHELL_EXPECT(seven > 150000 && seven < 320000);
            start.threads = 16;
            start.jobs = 15;
            const int64_t fifteen = MakeInstallChecklist(start, 1000, "superchargers").etaMs;
            SHELL_EXPECT(fifteen > 80000 && fifteen < seven * 3 / 5);
            SHELL_EXPECT(MakeInstallChecklist(start, 1000, "giants").etaMs < fifteen);
            // It counts down while a step that says nothing about the machine runs (the disc, the compiler
            // download), and never reaches zero while steps are left.
            InstallProgress disc = start;
            disc.Apply("@step toolchain Preparing the compiler", 1000);
            disc.Apply("@step disc Reading the disc", 2000);
            disc.Apply("@progress 1 40", 3000);
            const int64_t early = MakeInstallChecklist(disc, 5000, "trapteam").etaMs,
                          later = MakeInstallChecklist(disc, 15000, "trapteam").etaMs,
                          stuck = MakeInstallChecklist(disc, 600000, "trapteam").etaMs;
            SHELL_EXPECT(early > later && later > stuck && stuck > 30000 && stuck < 120000);
            // A rebuild of an installed game: most steps are up to date, so no time from the table.
            start.rebuild = true;
            SHELL_EXPECT(MakeInstallChecklist(start, 1000, "superchargers").etaMs == -1);
            // Once steps that measure the machine have run, their pace scales the rest: a machine four times as
            // slow as the table on the code and the shaders expects well over the table's compile, never over four times.
#if defined(__APPLE__) // its shaders are compiled last: little before the compile, more after it
            constexpr uint64_t shadersMs = 4000;
            constexpr int64_t usualLeft = 105000;
#else
            constexpr uint64_t shadersMs = 32000;
            constexpr int64_t usualLeft = 98000;
#endif
            InstallProgress slow = Feed({ { "@step toolchain Preparing the compiler", 1000 },
                { "@step disc Reading the disc", 2000 }, { "@step recompile Translating the game code", 3000 },
                { "@step shaders Translating the shaders", 15000 },
                { "@step compile Compiling the game", 15000 + shadersMs } });
            slow.threads = 16;
            slow.jobs = 15;
            const int64_t slowLeft = MakeInstallChecklist(slow, 15000 + shadersMs, "superchargers").etaMs;
            SHELL_EXPECT(slowLeft > usualLeft * 3 / 2 && slowLeft < usualLeft * 4);
        }

        // Each game's own shares: the compiler (skipped, so done) and the disc are a large part of Trap Team, a
        // sliver of Giants. The compiler's time differs per system, so Giants is compared with Trap Team.
        InstallProgress read =
            Feed({ { "@step disc Reading the disc", 1000 }, { "@step recompile Translating the game code", 61000 } });
        const float trapteamRead = MakeInstallChecklist(read, 62000, "trapteam").overall;
        SHELL_EXPECT(trapteamRead > 0.25f && MakeInstallChecklist(read, 62000, "giants").overall < trapteamRead - 0.2f);

        // Two steps done, the third running at a quarter: ticks with times, a
        // spinner, a bar, a time left.
        InstallProgress progress =
            Feed({ { "@step toolchain Preparing the compiler", 1000 }, { "@log downloading llvm-mingw", 1500 },
                { "@step disc Reading the disc", 61000 }, { "@step recompile Translating the game code", 91000 },
                { "@progress 10 40", 100000 }, { "@log ppc_recomp.12.cpp", 120000 } });
        InstallChecklist list = MakeInstallChecklist(progress, 121000);
        SHELL_EXPECT(list.current == 2 && list.rows[2].state == RowState::Running && list.rows[2].fraction == 0.25f);
        SHELL_EXPECT(list.rows[0].state == RowState::Done && list.rows[0].ms == 60000 && list.rows[1].ms == 30000);
        SHELL_EXPECT(list.rows[3].state == RowState::Waiting && list.rows[7].state == RowState::Waiting);
        SHELL_EXPECT(list.elapsedMs == 120000 && list.action == "ppc_recomp.12.cpp");
        SHELL_EXPECT(list.overall > 0.05f && list.overall < 0.35f); // the compiler, the disc, a quarter of the code
        // The current step: 30 s for a quarter, 90 s left of it; the rest at the pace of that quarter, slower than
        // the table.
        SHELL_EXPECT(list.etaMs > 90000 + 200000 && list.etaMs < 90000 + 900000);
        {
            // Four minutes on the disc, the rest of the install at a normal pace: no
            // estimate of hours, then or after.
            InstallProgress slow = Feed({ { "@step toolchain Preparing the compiler", 1000 },
                { "@step disc Reading the disc", 2000 }, { "@progress 1 40", 60000 } });
            const int64_t onDisc = MakeInstallChecklist(slow, 120000).etaMs;
            SHELL_EXPECT(onDisc > 0 && onDisc < 600000);
            InstallProgress after = Feed({ { "@step toolchain Preparing the compiler", 1000 },
                { "@step disc Reading the disc", 2000 }, { "@step recompile Translating the game code", 240000 },
                { "@step shaders Translating the shaders", 245000 }, { "@progress 20 40", 275000 } });
            int64_t left = MakeInstallChecklist(after, 276000).etaMs;
            SHELL_EXPECT(left > 0 && left < 3600000);
        }
        SHELL_EXPECT(
            InstallTimeLeft(list.etaMs).starts_with("about ") && InstallTimeLeft(30000) == "less than a minute left");
        SHELL_EXPECT(
            InstallTimeLeft(-1).empty() && InstallTimeLeft(3 * 3600000 + 5 * 60000) == "about 3 h 05 min left");
        SHELL_EXPECT(InstallDuration(187000) == "3:07" && InstallDuration(3723000) == "1:02:03");

        // A new step: its bar starts again, the time left waits for its progress.
        progress.Apply("@step shaders Translating the shaders", 130000);
        list = MakeInstallChecklist(progress, 131000);
        SHELL_EXPECT(list.current == 3 && list.rows[3].fraction < 0 && list.etaMs > 0 && list.action == "Working");

        // After the movie shaders, the second pass is "Finishing", whose time adds
        // up.
        for (const char* line : { "@step compile Compiling the game", "@step link Linking the game",
                 "@step movies Adding the movie shaders", "@step shaders Translating the shaders",
                 "@step compile Compiling the game" })
            progress.Apply(line, 200000);
        progress.Apply("@progress 1 4", 201000);
        list = MakeInstallChecklist(progress, 205000);
        SHELL_EXPECT(
            list.current == 7 && list.rows[7].state == RowState::Running && list.rows[6].state == RowState::Done);
        SHELL_EXPECT(list.rows[3].state == RowState::Done && list.rows[3].ms == 70000);
        progress.Apply("@done /games/x/SSARecomp", 206000);
        progress.state = InstallProgress::State::Done;
        list = MakeInstallChecklist(progress, 206000);
        SHELL_EXPECT(list.overall == 1.0f && list.current == -1);
        for (const InstallChecklist::Row& row : list.rows)
            SHELL_EXPECT(row.state == RowState::Done);

        // A failure: the row is marked, the message is for people.
        InstallProgress failed = Feed(
            { { "@step toolchain Preparing the compiler", 1000 }, { "@error download failed: curl exit 6", 2000 } });
        failed.state = InstallProgress::State::Failed;
        list = MakeInstallChecklist(failed, 3000);
        SHELL_EXPECT(list.rows[0].state == RowState::Failed && list.current == 0);
        SHELL_EXPECT(InstallFailureHeadline(list, failed).find("Couldn't download") != std::string::npos);
        failed = Feed({ { "@step compile Compiling the game", 1000 }, { "@error 3 files didn't compile", 2000 } });
        failed.state = InstallProgress::State::Failed;
        list = MakeInstallChecklist(failed, 3000);
        SHELL_EXPECT(list.rows[0].state == RowState::Done && list.rows[4].state == RowState::Failed);
        SHELL_EXPECT(InstallFailureHeadline(list, failed) == "Something went wrong while compiling the game.");
        // The compiler's download runs beside the disc steps, so its failure comes in the compile step.
        for (const char* error :
            { "@error could not download the compiler (llvm-mingw 20260922): check the internet connection",
                "@error the downloaded compiler does not match its SHA-256 (00); it was deleted, try again" })
        {
            failed = Feed({ { "@step compile Compiling the game", 1000 }, { error, 2000 } });
            failed.state = InstallProgress::State::Failed;
            list = MakeInstallChecklist(failed, 3000);
            SHELL_EXPECT(
                InstallFailureHeadline(list, failed) == "Couldn't download the compiler. Check your connection.");
        }
        // macOS compiles the shaders last: no row of its own, whether the game has movies or not.
        for (const char* before : { "@step link Linking the game", "@step movies Adding the movie shaders" })
        {
            list = MakeInstallChecklist(
                Feed({ { before, 1000 }, { "@step prepare Preparing the graphics", 2000 }, { "@progress 1 4", 3000 } }),
                3000);
            SHELL_EXPECT(list.rows.size() == 8 && list.rows[size_t(list.current)].id == "finish" &&
                         list.rows[size_t(list.current)].fraction == 0.25f);
        }
        // A Wii U version nobody tried, without all the port needs: the file is good, a retry changes nothing.
        SHELL_EXPECT(!UnsupportedVersion(failed));
        failed = Feed({ { "@step disc Reading the game's folders", 1000 },
            { "@error this version of the game is not supported yet: it lacks 1 of the functions the port needs (x)",
                2000 } });
        failed.state = InstallProgress::State::Failed;
        list = MakeInstallChecklist(failed, 3000);
        SHELL_EXPECT(UnsupportedVersion(failed));
        SHELL_EXPECT(InstallFailureHeadline(list, failed) == "This version isn't supported yet.");

        {
            // Discord Rich Presence: images by art asset key only (nothing fetched from the web), text escaped and cut at
            // Discord's 128 bytes on a character boundary, nothing shown as a null activity.
            discordpresence::Activity activity;
            activity.shown = true;
            activity.details = "Skylanders \"Giants\"";
            activity.state = std::string(126, 'a') + "\xC3\xA9\xC3\xA9";
            activity.largeImage = "giants";
            activity.smallImage = discordpresence::LauncherIconUrl;
            const std::string json = discordpresence::ActivityCommand(activity, 42, "n1");
            SHELL_EXPECT(json.find("\"large_image\":\"giants\"") != std::string::npos);
            SHELL_EXPECT(json.find("\"small_image\":\"https://raw.githubusercontent.com/mflr0/Arkeyan-Launcher/") !=
                         std::string::npos);
            SHELL_EXPECT(json.find("Skylanders \\\"Giants\\\"") != std::string::npos);
            SHELL_EXPECT(json.find(std::string(126, 'a') + "\xC3\xA9\"") != std::string::npos);
            SHELL_EXPECT(json.find("\"pid\":42") != std::string::npos);
            activity.shown = false;
            SHELL_EXPECT(
                discordpresence::ActivityCommand(activity, 42, "n2").find("\"activity\":null") != std::string::npos);
            // The logos and the characters' pictures by address; none for an unknown game or toy (the launcher's icon).
            for (const char* game : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
                SHELL_EXPECT(discordpresence::GameLogoUrl(game).starts_with("https://cdn.discordapp.com/app-assets/"));
            SHELL_EXPECT(discordpresence::GameLogoUrl("unknown").empty());
            for (const char* edition : { "ssa", "superchargers", "imaginators" }) // one game, one logo
                SHELL_EXPECT(discordpresence::GameLogoUrl(std::string(edition) + "_wiiu") ==
                             discordpresence::GameLogoUrl(edition));
            SHELL_EXPECT(
                discordpresence::FigureImageUrl(0).starts_with("https://static.wikia.nocookie.net/skylanders/"));
            SHELL_EXPECT(discordpresence::FigureImageUrl(65000).empty());
            // Two buttons; the party only for two players.
            SHELL_EXPECT(
                json.find("\"label\":\"Discord\"") != std::string::npos && json.find("\"party\"") == std::string::npos);
            activity.shown = true;
            activity.partySize = activity.partyMax = 2;
            SHELL_EXPECT(
                discordpresence::ActivityCommand(activity, 42, "n3").find("\"size\":[2,2]") != std::string::npos);
            // What the running game says: presence.txt, and the level's name from levels.json.
            const discordpresence::GameStatus status =
                discordpresence::ParseGameStatus("level=level_213_tutotial\r\nmenu=0\nplayers=2\n");
            SHELL_EXPECT(status.known && status.level == "level_213_tutotial" && !status.menu && status.players == 2);
            SHELL_EXPECT(!status.toy && !status.variant && !status.toyLevel);
            SHELL_EXPECT(
                !discordpresence::ParseGameStatus("").known && discordpresence::ParseGameStatus("menu=1").menu);
            // Real portal: zero is a valid toy type and variant; a level is independent and may be absent.
            const discordpresence::GameStatus real = discordpresence::ParseGameStatus(
                "level=invented/room\r\nmenu=0\nplayers=1\ntoy=0\r\nvariant=5635\r\ntoylevel=12");
            SHELL_EXPECT(real.known && real.toy == 0 && real.variant == 5635 && real.toyLevel == 12);
            SHELL_EXPECT(real.level == "invented/room" && !real.menu && real.players == 1);
            const discordpresence::GameStatus noLevel = discordpresence::ParseGameStatus("toy=14\nvariant=0\n");
            SHELL_EXPECT(noLevel.toy == 14 && noLevel.variant == 0 && !noLevel.toyLevel);
            const discordpresence::GameStatus noToy = discordpresence::ParseGameStatus("menu=1\nplayers=1\n");
            SHELL_EXPECT(noToy.known && !noToy.toy && !noToy.variant && !noToy.toyLevel);
            const discordpresence::GameStatus zero = discordpresence::ParseGameStatus("toy=0\nvariant=0\ntoylevel=0\n");
            SHELL_EXPECT(zero.toy == 0 && zero.variant == 0 && zero.toyLevel == 0);
            const discordpresence::GameStatus limits =
                discordpresence::ParseGameStatus("toy=65535\nvariant=65535\ntoylevel=4294967295\n");
            SHELL_EXPECT(limits.toy == 65535 && limits.variant == 65535 && limits.toyLevel == UINT32_MAX);
            for (const char* value :
                { "", "-1", "+1", " 1", "1 ", "12x", "0x1603", "4294967296", "999999999999999999999999999999" })
            {
                const std::string number(value);
                const discordpresence::GameStatus invalid = discordpresence::ParseGameStatus(
                    "toy=" + number + "\nvariant=" + number + "\ntoylevel=" + number + "\n");
                SHELL_EXPECT(!invalid.toy && !invalid.variant && !invalid.toyLevel);
            }
            const discordpresence::GameStatus overflow =
                discordpresence::ParseGameStatus("toy=65536\nvariant=65536\ntoylevel=20\n");
            SHELL_EXPECT(!overflow.toy && !overflow.variant && overflow.toyLevel == 20);
            const char* levels = R"({"format": 1, "levels": {"invented/room": {"en": "Room", "fr": "Salle"},
                "only/de": {"de": "Raum"}}})";
            SHELL_EXPECT(discordpresence::LevelName(levels, "invented/room", "fr") == "Salle");
            SHELL_EXPECT(discordpresence::LevelName(levels, "invented/room", "it") == "Room");
            SHELL_EXPECT(discordpresence::LevelName(levels, "only/de", "fr") == "Raum");
            SHELL_EXPECT(discordpresence::LevelName(levels, "level_9", "en").empty() &&
                         discordpresence::LevelName("not json", "a", "en").empty());

            // Player 1 as the game plays it. A real portal leaves portal.txt as it was (Freeze Blade, type 2003 here):
            // the game's figure wins, and a difference on two reads in a row means the seats are stale until the game ends.
            using Toy = discordpresence::Toy;
            const std::optional<Toy> freezeBlade = Toy{ 2003, 0, 20 };
            const discordpresence::GameStatus dinoRang =
                discordpresence::ParseGameStatus("toy=2010\nvariant=0\ntoylevel=7");
            discordpresence::PlayerOneWatch watch;
            SHELL_EXPECT(watch.UseSeats() && !watch.RealPortal() && !watch.PlayerOne());
            watch.Update(dinoRang, freezeBlade);
            SHELL_EXPECT(watch.PlayerOne() && watch.PlayerOne()->type == 2010 && watch.PlayerOne()->level == 7);
            SHELL_EXPECT(!watch.UseSeats() && !watch.RealPortal()); // one read: maybe portal.txt is being written
            watch.Update(dinoRang, freezeBlade);
            SHELL_EXPECT(watch.RealPortal() && watch.PlayerOne() && watch.PlayerOne()->type == 2010);
            // The real figure taken off: player 1 is empty, not the stale Freeze Blade.
            watch.Update(discordpresence::ParseGameStatus("menu=0\nplayers=1\n"), freezeBlade);
            SHELL_EXPECT(watch.RealPortal() && !watch.PlayerOne() && !watch.UseSeats());
            watch.Reset();
            SHELL_EXPECT(watch.UseSeats() && !watch.RealPortal());
            // The emulated portal: the game's figure is the seat's, whatever its level.
            watch.Update(discordpresence::ParseGameStatus("toy=2003\nvariant=0\ntoylevel=21"), freezeBlade);
            watch.Update(discordpresence::ParseGameStatus("toy=2003\nvariant=0\ntoylevel=21"), freezeBlade);
            SHELL_EXPECT(!watch.RealPortal() && watch.PlayerOne() && watch.PlayerOne()->level == 21);
            // A seat changed while portal.txt is written: one read differs, the next agrees.
            watch.Update(dinoRang, freezeBlade);
            watch.Update(dinoRang, Toy{ 2010, 0, 7 });
            watch.Update(dinoRang, Toy{ 2010, 0, 7 });
            SHELL_EXPECT(!watch.RealPortal());
            // Another variant of the same toy is another figure; an empty seat 1 under a played figure too.
            watch.Update(discordpresence::ParseGameStatus("toy=2010\nvariant=5635"), Toy{ 2010, 0, {} });
            watch.Update(discordpresence::ParseGameStatus("toy=2010\nvariant=5635"), std::nullopt);
            SHELL_EXPECT(watch.RealPortal());
            // A game from before 0.9.7 never names a figure (or has no presence.txt): the seats stay the source.
            watch.Reset();
            for (const char* text : { "level=a\nmenu=0\nplayers=1\n", "" })
            {
                watch.Update(discordpresence::ParseGameStatus(text), freezeBlade);
                watch.Update(discordpresence::ParseGameStatus(text), freezeBlade);
                SHELL_EXPECT(watch.UseSeats() && !watch.RealPortal() && !watch.PlayerOne());
            }
            // A game that names a figure without its variant is not trusted for it.
            watch.Update(discordpresence::ParseGameStatus("toy=2010\n"), freezeBlade);
            SHELL_EXPECT(watch.UseSeats() && !watch.PlayerOne());
        }

        // An unknown step gets its own row, before "Finishing".
        list = MakeInstallChecklist(
            Feed({ { "@step toolchain Preparing the compiler", 1 }, { "@step pack Packing the textures", 2 } }), 3);
        SHELL_EXPECT(list.rows.size() == 9 && list.rows[7].id == "pack" &&
                     list.rows[7].title == "Packing the textures" && list.current == 7);

        // Read back from install.log after a restart: the steps without their times,
        // Interrupted.
        std::filesystem::create_directories(scratch / "interrupted");
        std::ofstream(scratch / "interrupted" / "install.log") << "@step toolchain Preparing the compiler\n@log x\n"
                                                                  "@step disc Reading the disc\n@progress 2 4\n";
        InstallProgress past = ReadInstallLog(scratch / "interrupted");
        SHELL_EXPECT(past.state == InstallProgress::State::Interrupted && past.steps.size() == 2);
        list = MakeInstallChecklist(past, 99999);
        SHELL_EXPECT(
            list.current == 1 && list.rows[1].state == RowState::Stopped && list.rows[0].state == RowState::Done);
        SHELL_EXPECT(!list.rows[0].timed && list.elapsedMs == 0 && list.etaMs == -1);
        std::ofstream(scratch / "interrupted" / "install.log", std::ios::app) << "@error disc image unreadable\n";
        SHELL_EXPECT(ReadInstallLog(scratch / "interrupted").state == InstallProgress::State::Failed);
        SHELL_EXPECT(ReadInstallLog(scratch / "nowhere").state == InstallProgress::State::Idle);
        printf("Install checklist: steps, finish pass, times, failures and read-back "
               "checked\n");
    }
} // namespace

namespace
{
    // The launcher's side of --portal-toys: the lines, then a session with the test binary as the runtime.
    void PortalToysChecks()
    {
        portaltoys::State state;
        SHELL_EXPECT(!portaltoys::Apply("[portal] hid: opened", state));
        SHELL_EXPECT(portaltoys::Apply("{\"portal\":\"hid\"}", state) && state.portal == "hid");
        const std::string ones(2048, 'f');
        SHELL_EXPECT(portaltoys::Apply("{\"placed\":3,\"data\":\"" + ones + "\"}", state));
        SHELL_EXPECT(portaltoys::Apply("{\"unreadable\":1}", state));
        SHELL_EXPECT(state.toys.size() == 2 && state.toys[0].slot == 1 && state.toys[0].unreadable &&
                     state.toys[1].slot == 3 && state.toys[1].data[1023] == 0xFF);
        SHELL_EXPECT(!portaltoys::Apply("{\"placed\":4,\"data\":\"00\"}", state)); // cut short: not a toy
        SHELL_EXPECT(portaltoys::Apply("{\"wrote\":3,\"ok\":false}", state));
        SHELL_EXPECT(state.written.size() == 1 && !state.written[0].ok && !state.written[0].known);
        SHELL_EXPECT(portaltoys::Apply("{\"lifted\":3}", state) && state.toys.size() == 1);
        portaltoys::State old;
        SHELL_EXPECT(portaltoys::Apply("{\"error\":\"no portal transport\"}", old) && old.failed);
        SHELL_EXPECT(!old.statusSeen && portaltoys::Apply("{\"status\":true}", old) && old.statusSeen);
        SHELL_EXPECT(portaltoys::Apply("{\"status\":false}", old) && !old.statusSeen);
        // The watchdog: a helper whose portal never answers is started again, at most MaxRestarts times.
        using portaltoys::Watch;
        portaltoys::State silent, answered, ended;
        answered.statusSeen = ended.statusSeen = ended.failed = true;
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 1000 + portaltoys::StatusWaitMs - 1, silent, 0) == Watch::Keep);
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 1000 + portaltoys::StatusWaitMs, silent, 0) == Watch::Restart);
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 99999, answered, 0) == Watch::Keep);
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 99999, silent, portaltoys::MaxRestarts - 1) == Watch::Restart);
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 99999, silent, portaltoys::MaxRestarts) == Watch::GiveUp);
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 1001, ended, 0) == Watch::Restart);
        SHELL_EXPECT(portaltoys::CheckStatus(1000, 1001, ended, portaltoys::MaxRestarts) == Watch::GiveUp);
        FigureData image{};
        image[5] = 0xAB;
        const std::string command = portaltoys::WriteCommand(7, image);
        SHELL_EXPECT(command.starts_with("write 7 0000000000ab00") && command.size() == 8 + 2048 + 1);

        auto runtime = std::filesystem::path(SDL_GetBasePath()) / "ArkeyanLauncherTest";
#if defined(_WIN32)
        runtime += ".exe";
#endif
        TestSetEnv("ARKEYAN_FAKE_PORTAL_TOYS", "1");
        portaltoys::Client client;
        SHELL_EXPECT(client.Start(runtime.string()));
        auto wait = [&](auto done) {
            for (int i = 0; i < 500 && !done(); i++)
                SDL_Delay(10);
            return done();
        };
        SHELL_EXPECT(wait([&] { return client.Current().toys.size() == 1; }));
        SHELL_EXPECT(client.Current().portal == "fake" && client.Current().toys[0].slot == 2);
        SHELL_EXPECT(client.Write(2, image));
        std::vector<portaltoys::Written> written;
        SHELL_EXPECT(wait([&] {
            for (const portaltoys::Written& w : client.TakeWritten())
                written.push_back(w);
            return !written.empty();
        }));
        SHELL_EXPECT(written.size() == 1 && written[0].ok && written[0].known && written[0].data == image);
        SHELL_EXPECT(client.Current().toys[0].data == image);
        client.Stop();
        SHELL_EXPECT(!client.Running() && client.Current().toys.empty());
        TestUnsetEnv("ARKEYAN_FAKE_PORTAL_TOYS");

        // The forge's portal code built into the launcher: a fake real portal holding one toy, read whole.
        const auto dump =
            std::filesystem::temp_directory_path() / ("portal-toys-" + std::to_string(SDL_GetTicksNS()) + ".sky");
        const FigureData spyro = figures::CreateFigure(16, 0);
        SHELL_EXPECT(SDL_SaveFile(dump.string().c_str(), spyro.data(), spyro.size()));
        TestSetEnv("ARKEYAN_TEST_PORTAL_TOYS", "1");
        TestSetEnv("ARKEYAN_PORTAL", "fake-real");
        TestSetEnv("ARKEYAN_PORTAL_FAKE_REAL", dump.string().c_str());
        SHELL_EXPECT(client.Start(runtime.string()));
        SHELL_EXPECT(wait([&] { return client.Current().toys.size() == 1; }));
        SHELL_EXPECT(client.Current().toys.size() == 1 && client.Current().toys[0].data == spyro);
        SHELL_EXPECT(client.Current().statusSeen);
        client.Stop();
        TestUnsetEnv("ARKEYAN_PORTAL");
        TestUnsetEnv("ARKEYAN_PORTAL_FAKE_REAL");
        TestUnsetEnv("ARKEYAN_TEST_PORTAL_TOYS");
        std::error_code removed;
        std::filesystem::remove(dump, removed);
    }

    void GameRunChecks(const std::filesystem::path& scratch)
    {
        PortalToysChecks();
        {
            auto runtime = std::filesystem::path(SDL_GetBasePath()) / "ArkeyanLauncherTest";
#if defined(_WIN32)
            runtime += ".exe";
#endif
            TestSetEnv("ARKEYAN_FAKE_PROBE_CLOSED_OUTPUT", "1");
            const auto result = RunPortalProbe(runtime.string(), 20);
            SHELL_EXPECT(!result.ran && result.error.find("too long") != std::string::npos);
            TestUnsetEnv("ARKEYAN_FAKE_PROBE_CLOSED_OUTPUT");
        }
        PortalProbeResult none = ParsePortalProbe("{\"done\":true,\"count\":0}\n");
        SHELL_EXPECT(none.ran && none.portals.empty() && none.error.empty());
        PortalProbeResult found =
            ParsePortalProbe("log "
                             "noise\r\n{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\","
                             "\"product\":\"Wii \\\"Portal\\\"\",\"opened\":true,"
                             "\"status\":\"ok\"}\r\n{\"kind\":\"usb\",\"vid\":\"1430\",\"pid\":"
                             "\"1f17\",\"name\":\"Xbox\",\"opened\":false,\"status\":\"error: access "
                             "denied\"}\n"
                             "{\"done\":true,\"count\":2}");
        SHELL_EXPECT(found.ran && found.portals.size() == 2);
        SHELL_EXPECT(
            found.portals[0].product == "Wii \"Portal\"" && found.portals[0].opened && found.portals[0].vid == "1430");
        SHELL_EXPECT(found.portals[1].product == "Xbox" && !found.portals[1].opened &&
                     found.portals[1].status == "error: access denied");
        // A runtime that names the model: the id, the model, the verdict.
        PortalProbeResult named =
            ParsePortalProbe("{\"kind\":\"usb\",\"vid\":\"1430\",\"pid\":\"1f17\",\"product\":\"Xbox "
                             "360 portal\",\"opened\":true,\"status\":\"ok\","
                             "\"id\":\"01 28\",\"model\":\"Spyro's Adventure portal (Xbox "
                             "360)\",\"verdict\":\"works\",\"verdict_reason\":\"\"}\n"
                             "{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\",\"product\":\"\","
                             "\"opened\":true,\"status\":\"ok\",\"id\":\"00 90\",\"model\":\"unknown "
                             "portal\","
                             "\"verdict\":\"rejected\",\"verdict_reason\":\"too "
                             "old\"}\n{\"done\":true,\"count\":2}\n");
        SHELL_EXPECT(named.ran && named.portals.size() == 2);
        SHELL_EXPECT(named.portals[0].id == "01 28" &&
                     named.portals[0].model == "Spyro's Adventure portal (Xbox 360)" &&
                     named.portals[0].verdict == "works");
        SHELL_EXPECT(named.portals[1].verdict == "rejected" && named.portals[1].verdictReason == "too old");
        SHELL_EXPECT(found.portals[0].id.empty() && found.portals[0].verdict.empty()); // an older runtime names nothing
        PortalProbeResult transport = ParsePortalProbe("{\"transport\":\"usb\",\"available\":false,\"status\":\"error: "
                                                       "libusb-1.0 not found\"}\n{\"done\":true,\"count\":0}\n");
        // libusb in the player's words on Linux; never on Windows or macOS (WinUSB,
        // Windows' Xbox driver, IOKit), whatever the runtime's age.
#ifdef __linux__
        SHELL_EXPECT(transport.ran && transport.portals.empty() && transport.notes.size() == 1 &&
                     transport.notes[0] == "Xbox portals need libusb-1.0: install your system's "
                                           "libusb-1.0 package, then test again.");
#else
        SHELL_EXPECT(transport.ran && transport.portals.empty() && transport.notes.empty());
#endif
        PortalProbeResult other = ParsePortalProbe("{\"transport\":\"usb\",\"available\":false,\"status\":\"error: "
                                                   "winusb.dll could not be loaded\"}\n{\"done\":true,\"count\":0}\n");
        SHELL_EXPECT(other.notes.size() == 1 && other.notes[0] == "USB (Xbox) portals can't be used: winusb.dll "
                                                                  "could not be loaded");
        // The game's lines about the devices that may be a portal (Windows), shown as
        // they come, after the portals.
        PortalProbeResult noted =
            ParsePortalProbe("{\"note\":\"windows device: USB\\\\VID_24C6&PID_FA01\\\\6&1 \\\"Xbox "
                             "Gaming Device\\\", driver xboxgip\"}\n{\"done\":true,\"count\":0}\n");
        SHELL_EXPECT(noted.ran && noted.portals.empty() && noted.notes.size() == 1 &&
                     noted.notes[0] == "windows device: USB\\VID_24C6&PID_FA01\\6&1 "
                                       "\"Xbox Gaming Device\", driver xboxgip");
        SHELL_EXPECT(PortalProbeText("auto", noted).find("windows device: USB") != std::string::npos);
        SHELL_EXPECT(!ParsePortalProbe("{\"kind\":\"hid\"").ran && !ParsePortalProbe("").ran);
        // A HID portal with its write methods (an object), then the fields after it:
        // the original Wii portal on Linux, which opens and does not answer. Its
        // words: "Found, not answering" with the reason, never "can't be opened".
        PortalProbeResult silent =
            ParsePortalProbe("{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\",\"product\":\"Spyro "
                             "Porta\",\"opened\":true,"
                             "\"status\":\"error: write failed (hid-write: Protocol error; "
                             "usb-control: libusb: cannot claim interface 0 "
                             "(LIBUSB_ERROR_BUSY))\",\"write\":\"\","
                             "\"methods\":{\"hid-write\":\"R: error: write failed (hid-write: "
                             "Protocol error); S: not tried\",\"usb-control\":\"R: error: no 'R' "
                             "answer within 1 s; S: not tried\"},"
                             "\"id\":\"02 18\",\"model\":\"a "
                             "model\",\"verdict\":\"works\",\"verdict_reason\":\"\"}\n{\"done\":true,"
                             "\"count\":1}\n");
        SHELL_EXPECT(silent.ran && silent.portals.size() == 1);
        if (silent.portals.size() == 1)
        {
            const PortalProbeEntry& wii = silent.portals[0];
            SHELL_EXPECT(wii.methods.size() == 2 && wii.methods[0].first == "hid-write" &&
                         wii.methods[1].first == "usb-control");
            SHELL_EXPECT(
                wii.methods[1].second == "R: error: no 'R' answer within 1 s; S: not tried" && wii.write.empty());
            SHELL_EXPECT(wii.id == "02 18" && wii.model == "a model" && wii.verdict == "works"); // read past the object
            SHELL_EXPECT(PortalStatusText(wii) == "The portal refused the game's command: hid-write: Protocol error; "
                                                  "usb-control: libusb: cannot claim interface 0 (LIBUSB_ERROR_BUSY).");
            bool good = true;
            SHELL_EXPECT(
                PortalVerdict("auto", silent, good) == "The portal doesn't answer: using the virtual portal." && !good);
            SHELL_EXPECT(
                PortalVerdict("real", silent, good) == "The portal doesn't answer: the game will wait." && !good);
            const std::string copied = PortalProbeText("auto", silent);
            SHELL_EXPECT(
                copied.find("hid 1430:0150 \"Spyro Porta\": opened, error: write failed") != std::string::npos);
            SHELL_EXPECT(copied.find("  hid-write: R: error: write failed (hid-write: "
                                     "Protocol error); S: not tried\n") != std::string::npos);
            SHELL_EXPECT(copied.find("  usb-control: R: error: no 'R' answer within 1 "
                                     "s; S: not tried\n") != std::string::npos);
            SHELL_EXPECT(copied.find("=> The portal doesn't answer: using the virtual portal.\n") != std::string::npos);
            SHELL_EXPECT(copied.rfind("Portal test (Arkeyan Launcher ", 0) == 0);
        }
        // The runtime's own lines (0.9.4 lost every portal that answered: its reader
        // stopped at the comma inside "R: ok, 'R' ..."). A working Wii Swap Force
        // portal on Linux, the original Wii portal that refuses hidraw's write, a
        // Windows portal, an Xbox 360 portal that never answers: all four, each with
        // its verdict.
        PortalProbeResult real =
            ParsePortalProbe("{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\",\"product\":\"Spyro "
                             "Portal\",\"opened\":true,\"status\":\"ok\",\"write\":\"hid-write\","
                             "\"methods\":{\"hid-write\":\"R: ok, 'R' 02 0A 05 08 00 00 00 00 in 9 "
                             "ms; S: ok, 'S' 01 00 00 00 1C 01 00 00 in 21 ms\","
                             "\"usb-control\":\"R: ok, 'R' 02 0A 05 08 00 00 00 00 in 11 ms; S: ok, "
                             "'S' 01 00 00 00 1D 01 00 00 in 20 ms\"},"
                             "\"id\":\"02 0A 05 08\",\"model\":\"Portal of the 02 0A 05 08 "
                             "family\",\"verdict\":\"works\",\"verdict_reason\":\"\"}\n"
                             "{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\",\"product\":\"Spyro "
                             "Porta\",\"opened\":true,\"status\":\"error: write failed (hid-write: "
                             "Protocol error)\","
                             "\"write\":\"\",\"methods\":{\"hid-write\":\"R: error: write failed "
                             "(hid-write: Protocol error); S: not tried\","
                             "\"usb-control\":\"R: error: write failed (usb-control: libusb: cannot "
                             "claim interface 0 (LIBUSB_ERROR_BUSY)); S: not tried\"}}\n"
                             "{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\",\"product\":\"Spyro "
                             "Porta\",\"opened\":true,\"status\":\"ok\",\"write\":\"output-report\","
                             "\"methods\":{\"output-report\":\"R: ok, 'R' 02 03 00 00 00 00 00 00 in "
                             "16 ms; S: ok, 'S' 00 00 00 00 03 01 00 00 in 18 ms\","
                             "\"hid-write\":\"R: ok, 'R' 02 03 00 00 00 00 00 00 in 15 ms; S: ok, 'S' "
                             "00 00 00 00 04 01 00 00 in 19 ms\"},"
                             "\"id\":\"02 03\",\"model\":\"Swap Force "
                             "portal\",\"verdict\":\"works\",\"verdict_reason\":\"\"}\n"
                             "{\"kind\":\"usb\",\"vid\":\"1430\",\"pid\":\"1f17\",\"product\":\"Xbox "
                             "360 portal\",\"opened\":true,"
                             "\"status\":\"error: no 'R' answer within 1 s (nothing came back)\","
                             "\"details\":\"interface 0 FF/5D/01: 81 interrupt 32 bytes; kernel "
                             "drivers: 1-3:1.0 xpad\"}\n"
                             "{\"done\":true,\"count\":4}\n");
        SHELL_EXPECT(real.ran && real.portals.size() == 4);
        if (real.portals.size() == 4)
        {
            const PortalProbeEntry &working = real.portals[0], &refusing = real.portals[1], &windows = real.portals[2],
                                   &xbox = real.portals[3];
            SHELL_EXPECT(working.status == "ok" && working.write == "hid-write" && working.methods.size() == 2 &&
                         working.id == "02 0A 05 08" && working.verdict == "works");
            SHELL_EXPECT(working.methods[0].second == "R: ok, 'R' 02 0A 05 08 00 00 00 00 in 9 ms; S: ok, 'S' 01 00 "
                                                      "00 00 1C 01 00 00 in 21 ms");
            SHELL_EXPECT(refusing.status.starts_with("error: write failed") && refusing.write.empty() &&
                         refusing.methods.size() == 2 && refusing.id.empty());
            SHELL_EXPECT(windows.status == "ok" && windows.write == "output-report" && windows.methods.size() == 2 &&
                         windows.model == "Swap Force portal");
            SHELL_EXPECT(xbox.kind == "usb" && xbox.opened && xbox.status.starts_with("error: no 'R' answer"));
            SHELL_EXPECT(PortalStatusText(xbox) == "The portal didn't answer the game within 1 second.");
            bool good = false;
            SHELL_EXPECT(PortalVerdict("real", real, good) == "Real portal: the game will use it." && good);
            // Alone, the ones that do not answer are never "will use it".
            for (const PortalProbeEntry* bad : { &refusing, &xbox })
            {
                PortalProbeResult alone;
                alone.ran = true;
                alone.portals.push_back(*bad);
                SHELL_EXPECT(
                    PortalVerdict("real", alone, good) == "The portal doesn't answer: the game will wait." && !good);
            }
            const std::string copied = PortalProbeText("real", real);
            SHELL_EXPECT(copied.find("hid 1430:0150 \"Spyro Portal\": opened, ok\n") != std::string::npos);
            SHELL_EXPECT(copied.find("usb 1430:1f17 \"Xbox 360 portal\": opened, "
                                     "error: no 'R' answer") != std::string::npos);
            SHELL_EXPECT(copied.find("  device: interface 0 FF/5D/01: 81 interrupt 32 "
                                     "bytes\n  kernel drivers: 1-3:1.0 xpad\n") != std::string::npos);
        }

        // Each reason in the launcher's words; an answer has none.
        PortalProbeEntry entry;
        entry.status = "ok";
        SHELL_EXPECT(PortalStatusText(entry).empty());
        entry.status = "error: no answer within 1 s";
        SHELL_EXPECT(PortalStatusText(entry) == "The portal didn't answer the game within 1 second.");
        entry.status = "error: cannot open (LIBUSB_ERROR_ACCESS); Linux needs the "
                       "portal's udev rule: SUBSYSTEM==...";
        SHELL_EXPECT(PortalStatusText(entry) == "Linux needs the portal's udev rule: see the README.");
        entry.status = "error: cannot open (access denied)";
        SHELL_EXPECT(PortalStatusText(entry) == "The portal can't be opened: access denied.");
        entry.status = "error: read failed (LIBUSB_ERROR_IO)";
        SHELL_EXPECT(PortalStatusText(entry) == "Reading the portal failed: LIBUSB_ERROR_IO.");
        entry.status = "error: cannot claim interface (LIBUSB_ERROR_BUSY)";
        SHELL_EXPECT(PortalStatusText(entry) == "Another program is using the portal: LIBUSB_ERROR_BUSY.");
        // Windows: a portal another driver holds (issue #19), an Xbox portal
        // without libusb.
        entry.status = "error: it uses the WinUSB driver, not Windows' own HID "
                       "driver, so Arkeyan cannot see it. ...";
        SHELL_EXPECT(PortalStatusText(entry).starts_with("This portal is on another driver (WinUSB, libusbK...)."));
        entry.status = "error: an Xbox portal (driver xusb22): Arkeyan reaches Xbox "
                       "portals through libusb-1.0, which Windows does not have "
                       "(ARKEYAN_LIBUSB)";
        SHELL_EXPECT(PortalStatusText(entry) == "Xbox portals need libusb-1.0, which Windows doesn't have.");
        // 0.9.6: Xbox 360 portals need WinUSB once; the Xbox One portal goes
        // through Windows' own Xbox driver.
        entry.status = "error: an Xbox 360 portal on the xusb22 driver, through "
                       "which no program can send it commands. To use it, once, in "
                       "Device Manager: ... WinUsb Device; then unplug the portal";
        SHELL_EXPECT(PortalStatusText(entry) == "This Xbox 360 portal needs Windows' WinUSB driver, set once: "
                                                "see the README.");
        entry.status = "error: an Xbox 360 portal on the libusbK driver, which only "
                       "libusb-1.0.dll opens (ARKEYAN_LIBUSB): use WinUSB instead, ...";
        SHELL_EXPECT(PortalStatusText(entry) == "This Xbox portal's driver can't be used: it needs WinUSB.");
        entry.status = "error: Windows handed the portal to no program within 3 s "
                       "(Windows.Gaming.Input.Custom)";
        SHELL_EXPECT(PortalStatusText(entry) == "Windows didn't hand the Xbox One portal to the game.");
        {
            // 0.9.6: a HID portal a tool moved to libusb0 (it came back after an
            // uninstall): the way back as steps, the package's commands to copy.
            PortalProbeEntry moved{ "usb", "1430", "0150", "Portal of Power", false, "" };
            moved.status = "error: it uses the libusb0 driver, which a tool such as Zadig "
                           "installed and Arkeyan cannot open (it reads this portal through "
                           "Windows' HID driver, or WinUSB). To give it back to Windows: 1. in "
                           "Device Manager, right-click the portal, Uninstall device, tick "
                           "\"Attempt to remove the driver for this device\", Uninstall; 2. unplug "
                           "the portal and plug it in again; 3. if it is back on libusb0: in a "
                           "Command Prompt run as administrator, pnputil /enum-drivers (the "
                           "driver is oem42.inf), then pnputil /delete-driver oem42.inf "
                           "/uninstall /force, and plug the portal in again (or choose WinUSB "
                           "for it in Zadig: Arkeyan uses it there)";
            const std::string steps = PortalStatusText(moved);
            SHELL_EXPECT(steps.starts_with("This portal is on the libusb0 driver, which a tool such as Zadig "
                                           "installed and the game can't use. To give it back to Windows:\n1. In "
                                           "Device Manager, right-click the portal, choose Uninstall device, tick "
                                           "\"Attempt to remove the driver for this device\", then Uninstall.\n2. "
                                           "Unplug the portal and plug it in again.\n3. If it's back on libusb0: "));
            SHELL_EXPECT(steps.find("\n    pnputil /enum-drivers\n    pnputil "
                                    "/delete-driver oem42.inf /uninstall /force\n") != std::string::npos);
            SHELL_EXPECT(steps.find("oemNN") == std::string::npos &&
                         steps.ends_with("Or choose WinUSB for it in Zadig: the game "
                                         "uses it there."));
            SHELL_EXPECT(PortalDriverCommands(moved) == "pnputil /enum-drivers\r\npnputil /delete-driver oem42.inf "
                                                        "/uninstall /force\r\n");
            // The package's name unknown: the player finds it in the first list.
            moved.status = "error: an Xbox One portal on the libusbK driver, which "
                           "Arkeyan cannot open. To give it back to Windows' own Xbox "
                           "driver: 1. ...; 3. ... pnputil /enum-drivers (find the "
                           "libusbK driver's oemNN.inf), then pnputil /delete-driver "
                           "oemNN.inf /uninstall /force, and plug the portal in again";
            SHELL_EXPECT(
                PortalStatusText(moved).find("In the first command's list, find the libusbK driver's "
                                             "oemNN.inf and put its name in the second.") != std::string::npos);
            SHELL_EXPECT(PortalDriverCommands(moved).find("delete-driver oemNN.inf") != std::string::npos);
            // Other reasons have no commands; none of the texts names ARKEYAN_LIBUSB.
            SHELL_EXPECT(PortalDriverCommands(entry).empty());
            moved.status = "error: an Xbox 360 portal on the libusbK driver, which "
                           "Arkeyan cannot open (it opens WinUSB devices): use WinUSB "
                           "instead, once, in Device Manager: ... WinUsb Device; then";
            SHELL_EXPECT(PortalStatusText(moved) == "This Xbox 360 portal needs Windows' WinUSB driver, set "
                                                    "once: see the README." &&
                         PortalDriverCommands(moved).empty());
            // A HID portal on WinUSB answers through it: no problem, the game uses it.
            PortalProbeResult winusb =
                ParsePortalProbe("{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\",\"product\":"
                                 "\"Portal of Power\",\"opened\":true,\"status\":\"ok\",\"write\":"
                                 "\"usb-control\",\"methods\":{\"usb-control\":\"R: ok, 'R' 01 28 in 9 "
                                 "ms; S: ok, 'S' 00 in 3 ms\"},\"details\":\"driver WinUSB, interface "
                                 "0, reports from endpoint 81\"}\n{\"done\":true,\"count\":1}\n");
            bool good = false;
            SHELL_EXPECT(winusb.portals.size() == 1 && PortalStatusText(winusb.portals[0]).empty() &&
                         PortalVerdict("auto", winusb, good) == "Real portal: the game will use it." && good);
        }
        {
            // The Copy text: each step of the runtime's details on its own line.
            PortalProbeResult steps;
            steps.ran = true;
            PortalProbeEntry xbox{ "usb", "1430", "1f17", "Xbox 360 portal", true, "ok" };
            xbox.details = "interface 0 FF/5D/01: 81 interrupt 32 bytes; start "
                           "request C1 01 0100: zeros (20 bytes); out 1: 0B 14 52";
            steps.portals.push_back(xbox);
            const std::string copied = PortalProbeText("auto", steps);
            SHELL_EXPECT(copied.find("  device: interface 0 FF/5D/01: 81 interrupt 32 "
                                     "bytes\n  start request C1 01 0100: zeros (20 "
                                     "bytes)\n  out 1: 0B 14 52\n") != std::string::npos);
        }
        entry.status = "error: no driver is installed for it (Device Manager shows "
                       "it with a warning)";
        SHELL_EXPECT(PortalStatusText(entry) == "Windows has no driver for this portal.");
        entry.status = "error: something new";
        SHELL_EXPECT(PortalStatusText(entry) == "something new");
        // A portal that answers wins; one that did not open says so.
        PortalProbeResult closed;
        closed.ran = true;
        closed.portals.push_back(
            { "usb", "1430", "1f17", "Xbox 360 portal", false, "error: cannot open (access denied)" });
        bool usable = true;
        SHELL_EXPECT(PortalVerdict("auto", closed, usable) == "The portal can't be opened: using the virtual portal." &&
                     !usable);
        closed.portals.push_back({ "hid", "1430", "0150", "Portal", true, "ok" });
        SHELL_EXPECT(PortalVerdict("auto", closed, usable) == "Real portal: the game will use it." && usable);

        // macOS's clipboard takes nothing from a text with one byte that is not UTF-8 (#474).
        SHELL_EXPECT(ValidUtf8(std::string("caf\xE9 \xC3\xA9t\xC3\xA9\0!\xE2\x82", 14)) ==
                     "caf\xEF\xBF\xBD \xC3\xA9t\xC3\xA9!\xEF\xBF\xBD\xEF\xBF\xBD");

#if !defined(_WIN32)
        // A stand-in runtime: a shell script that prints, then exits with a code, or
        // answers --portal-probe.
        std::filesystem::path logs = scratch / "logs";
        std::filesystem::create_directories(logs);
        TestSetEnv("ARKEYAN_LAUNCHER_LOG_DIR", logs.string().c_str());
        std::filesystem::path script = scratch / "fake_runtime.sh";
        std::ofstream(script) << "#!/bin/sh\nif [ \"$1\" = --portal-probe ]; then echo "
                                 "'{\"kind\":\"hid\",\"vid\":\"1430\",\"pid\":\"0150\","
                                 "\"product\":\"Fake\",\"opened\":true,\"status\":\"ok\"}'; echo "
                                 "'{\"done\":true,\"count\":1}'; exit 0; fi\n"
                                 "echo out line; echo err line >&2; exit 3\n";
        std::filesystem::permissions(script, std::filesystem::perms::owner_all);
        GameRunResult run = RunGame(script.string(), "disc.iso");
        SHELL_EXPECT(run.started && run.exitCode == 3);
        std::string capture = ReadLogTail(logs / CaptureLogName);
        SHELL_EXPECT(capture.find("out line") != std::string::npos && capture.find("err line") != std::string::npos);
        SHELL_EXPECT(capture.find("exit code 3") != std::string::npos);
        RunGame(script.string(), "disc.iso");
        SHELL_EXPECT(std::filesystem::exists(logs / "arkeyan-game.prev.log"));
        // A game built by an older kit, started outside the launcher, writes
        // SSARecomp.log: it is read in place.
        // Just played: the capture is the copy, under one heading.
        std::string text = GameLogText();
        SHELL_EXPECT(text.starts_with("---- Arkeyan Crash Report ----\nDescription: stopped with exit code 3") &&
                     text.find("\n-- Log: ") != std::string::npos &&
                     text.find(", arkeyan-game.log --\n") != std::string::npos &&
                     text.find("out line") != std::string::npos);
        std::filesystem::last_write_time(
            logs / CaptureLogName, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
        std::ofstream(logs / runtime_names::LegacyLog) << "[settings] scale 1\n";
        text = GameLogText();
        SHELL_EXPECT(text.starts_with("---- Arkeyan Report ----\nDescription: ") &&
                     text.find("\nGame: Spyro's Adventure\n") != std::string::npos &&
                     text.find("\nSettings: scale 1\n") != std::string::npos &&
                     text.find("\n-- Log: Spyro's Adventure, last written ") != std::string::npos &&
                     text.find(", SSARecomp.log --\n") != std::string::npos);
        std::ofstream(logs / RuntimeLogName) << "[settings] scale 2\n";
        text = GameLogText();
        SHELL_EXPECT(text.find("\nSettings: scale 2\n") != std::string::npos &&
                     text.find(", Arkeyan.log --\n") != std::string::npos);
        SHELL_EXPECT(text.find("SSARecomp.log") == std::string::npos &&
                     std::filesystem::exists(logs / runtime_names::LegacyLog));
        // One copy of a run: never the capture beside it.
        SHELL_EXPECT(text.find("arkeyan-game.log") == std::string::npos && text.find("out line") == std::string::npos);
        // The clear copy a game started without the launcher keeps, while it is of the same run; the run before's crash.
        std::ofstream(logs / "Arkeyan.clear.log") << "  0:00.1 [gpu] a card\n";
        std::ofstream(logs / runtime_names::PreviousLog) << "Fault (signal 11) at guest address 0x4\n";
        text = GameLogText();
        SHELL_EXPECT(text.find(" --\n[00:00:00] [gpu/INFO]: a card\n") != std::string::npos);
        SHELL_EXPECT(text.find("\nDescription: In the run before this one: Crash: signal 11") != std::string::npos);
        std::filesystem::last_write_time(
            logs / "Arkeyan.clear.log", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
        std::ofstream(logs / RuntimeLogName) << "[end] closed by the player, after 5 s\n";
        text = GameLogText();
        SHELL_EXPECT(text.find("\nEnded: closed by the player, after 5 s\n") != std::string::npos &&
                     text.find("\n-- The run before: Arkeyan.prev.log --\n") != std::string::npos);
        PortalProbeResult probe = RunPortalProbe(script.string());
        SHELL_EXPECT(probe.ran && probe.portals.size() == 1 && probe.portals[0].product == "Fake");
        SHELL_EXPECT(!RunGame((scratch / "nowhere").string(), "x").started);
        SHELL_EXPECT(!RunPortalProbe((scratch / "nowhere").string()).ran);
        // The tail starts on a whole line.
        std::ofstream(logs / "big.log") << "aaaa\nbbbb\ncccc\n";
        SHELL_EXPECT(
            ReadLogTail(logs / "big.log", 7) == "cccc\n" && ReadLogTail(logs / "big.log", 100) == "aaaa\nbbbb\ncccc\n");
        TestUnsetEnv("ARKEYAN_LAUNCHER_LOG_DIR");
#endif
        printf("Game run: capture of stdout and stderr, exit code, logs text and "
               "portal probe checked\n");
    }

    // One game at a time (GameSession): a game started here is watched to its exit
    // (its code: a crash); a second start, of it or of another game, is refused
    // while it runs; a game found by its marker (one started by hand) counts too;
    // and one left running when the launcher closed is found by the next launcher
    // by the marker the game keeps (save_backup.h).
    void GameSessionChecks(const std::filesystem::path& scratch)
    {
#if !defined(_WIN32)
        namespace fs = std::filesystem;
        const fs::path root = scratch / "session";
        fs::create_directories(root / "logs");
        TestSetEnv("ARKEYAN_LAUNCHER_LOG_DIR", (root / "logs").string().c_str());
        auto script = [&](const char* name, const std::string& body) {
            const fs::path path = root / name;
            std::ofstream(path) << "#!/bin/sh\n" << body;
            fs::permissions(path, fs::perms::owner_all);
            return path.string();
        };
        // Polls as the window does until the game stops (at most 10 s).
        auto waitEnd = [](GameSession& session) {
            for (const uint64_t start = SDL_GetTicks(); SDL_GetTicks() - start < 10000; SDL_Delay(20))
                if (std::optional<GameSession::Ended> ended = session.Poll(SDL_GetTicks()))
                    return ended;
            return std::optional<GameSession::Ended>();
        };
        std::map<std::string, bool> marked; // the games' markers, as this test sets them
        GameSession session({ "ssa", "giants" }, [&](const std::string& game) { return marked[game]; });
        GameLaunch launch;
        launch.runtime = script("quits.sh", "echo \"language $ARKEYAN_LANGUAGE\"\nsleep 1\nexit 0\n");
        launch.variables = { { "ARKEYAN_LANGUAGE", "fr" } };
        std::string error;
        SHELL_EXPECT(session.Running().empty() && session.Start("ssa", launch, "disc.iso", error));
        SHELL_EXPECT(session.Running() == "ssa" && session.Ours());
        SHELL_EXPECT(!session.Start("ssa", launch, "disc.iso", error) &&
                     error == "Spyro's Adventure is running"); // a double click
        SHELL_EXPECT(!session.Start("giants", launch, "disc.iso", error) && session.Running() == "ssa"); // another game
        std::optional<GameSession::Ended> ended = waitEnd(session);
        SHELL_EXPECT(ended && ended->game == "ssa" && ended->ours && ended->exitCode == 0);
        SHELL_EXPECT(session.Running().empty() && !session.Ours());
        const std::string capture = ReadLogTail(root / "logs" / CaptureLogName);
        SHELL_EXPECT(
            capture.find("language fr") != std::string::npos && capture.find("# exit code 0") != std::string::npos);
        // A crash: its exit code, and the next game can start.
        launch.runtime = script("crashes.sh", "exit 7\n");
        SHELL_EXPECT(session.Start("giants", launch, "disc.iso", error));
        ended = waitEnd(session);
        SHELL_EXPECT(
            ended && ended->game == "giants" && ended->ours && ended->exitCode == 7 && session.Running().empty());
        // A game found by its marker: nothing starts until it is gone.
        marked["giants"] = true;
        SHELL_EXPECT(!session.Poll(SDL_GetTicks()) && session.Running() == "giants" && !session.Ours());
        SHELL_EXPECT(!session.Start("ssa", launch, "disc.iso", error) && error == "Giants is running");
        marked["giants"] = false;
        ended = session.Poll(SDL_GetTicks() + 2 * GameSession::MarkerMs);
        SHELL_EXPECT(ended && ended->game == "giants" && !ended->ours && session.Running().empty());
        // Started by hand a moment ago (the next look at the markers not due yet):
        // Start sees it at once.
        marked["ssa"] = true;
        SHELL_EXPECT(!session.Start("giants", launch, "disc.iso", error) && session.Running() == "ssa");
        marked["ssa"] = false;
        ended = session.Poll(SDL_GetTicks() + 4 * GameSession::MarkerMs);
        SHELL_EXPECT(ended && session.Running().empty());
        // A runtime that isn't there: refused, nothing runs.
        launch.runtime = (root / "nowhere").string();
        SHELL_EXPECT(!session.Start("ssa", launch, "disc.iso", error) && session.Running().empty() && !session.Ours());

        // The launcher closed while its game runs, then opened again: the game runs
        // on, and the next launcher finds it by its marker (written and removed by
        // the stand-in as the runtime does), and starts nothing until it is gone.
        const fs::path saves = root / "saves", lock = savebackup::LockFile(saves);
        launch.runtime = script("stays.sh", "mkdir -p '" + lock.parent_path().string() + "'\necho $$ > '" +
                                                lock.string() + "'\nsleep 2\nrm -f '" + lock.string() + "'\n");
        auto marker = [&](const std::string&) { return savebackup::GameRunning(saves); };
        {
            GameSession first({ "ssa" }, marker);
            SHELL_EXPECT(first.Start("ssa", launch, "disc.iso", error));
            for (const uint64_t start = SDL_GetTicks();
                !savebackup::GameRunning(saves) && SDL_GetTicks() - start < 5000;)
                SDL_Delay(20);
        }
        GameSession second({ "ssa" }, marker);
        SHELL_EXPECT(!second.Poll(SDL_GetTicks()) && second.Running() == "ssa" && !second.Ours());
        SHELL_EXPECT(!second.Start("ssa", launch, "disc.iso", error));
        ended = waitEnd(second);
        SHELL_EXPECT(ended && ended->game == "ssa" && !ended->ours && second.Running().empty());
        TestUnsetEnv("ARKEYAN_LAUNCHER_LOG_DIR");
        printf("One game at a time: start, refusals, exit codes, markers and a "
               "launcher restarted while its game runs checked\n");
#else
        (void)scratch;
#endif
    }
} // namespace

namespace
{
    void WriteBytes(const std::filesystem::path& file, const std::string& data)
    {
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << data;
    }

    std::string ReadBytes(const std::filesystem::path& file)
    {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    }

    std::string Sha(const std::string& data)
    {
        return Sha256Hex({ reinterpret_cast<const uint8_t*>(data.data()), data.size() });
    }

    std::string FileUrl(const std::filesystem::path& file) { return TestFileUrl(file); }

    // A fake release in `folder`: latest.json, SHA256SUMS and the assets given as
    // name -> content. `sumsFor` lists the hashes.
    void MakeRelease(const std::filesystem::path& folder, const std::string& tag,
        const std::map<std::string, std::string>& assets, const std::map<std::string, std::string>& hashes,
        bool withSums = true, const std::string& notes = "What\xE2\x80\x99s new\n- a thing")
    {
        std::string body;
        for (char c : notes)
            body += c == '\n' ? std::string("\\n") : c == '"' ? std::string("\\\"") : std::string(1, c);
        std::filesystem::create_directories(folder);
        std::string json = "{\"tag_name\":\"" + tag + "\",\"name\":\"Arkeyan Launcher " + tag + "\",\"body\":\"" +
                           body +
                           "\",\"html_url\":\"https://example.test/"
                           "r\",\"prerelease\":false,\"assets\":[";
        std::string sums;
        bool first = true;
        for (const auto& [name, content] : assets)
        {
            WriteBytes(folder / name, content);
            json += std::string(first ? "" : ",") + "{\"name\":\"" + name +
                    "\",\"size\":" + std::to_string(content.size()) + ",\"browser_download_url\":\"" +
                    FileUrl(folder / name) + "\"}";
            first = false;
            sums += (hashes.count(name) ? hashes.at(name) : Sha(content)) + "  " + name + "\n";
        }
        if (withSums)
        {
            WriteBytes(folder / "SHA256SUMS", sums);
            json += ",{\"name\":\"SHA256SUMS\",\"size\":" + std::to_string(sums.size()) +
                    ",\"browser_download_url\":\"" + FileUrl(folder / "SHA256SUMS") + "\"}";
        }
        json += "]}";
        WriteBytes(folder / "latest.json", json);
    }

    std::string MakeZip(
        const std::filesystem::path& file, const std::vector<std::pair<std::string, std::string>>& entries)
    {
        std::filesystem::remove(file);
        std::filesystem::create_directories(file.parent_path());
        for (const auto& [name, content] : entries)
            mz_zip_add_mem_to_archive_file_in_place(
                file.string().c_str(), name.c_str(), content.data(), content.size(), nullptr, 0, 6);
        return ReadBytes(file);
    }

    void WaitFor(UpdateManager& manager)
    {
        while (manager.Busy())
            SDL_Delay(20);
    }

    void DownloadHashChecks(const std::filesystem::path& updates)
    {
        // Binary files around SHA-256 padding and read-buffer boundaries, including an empty file.
        const auto block = updates / "hash-blocks.bin";
        for (size_t size : { size_t(0), size_t(1), size_t(55), size_t(56), size_t(63), size_t(64), size_t(65),
                 size_t((1 << 20) - 1), size_t(1 << 20), size_t((1 << 20) + 1) })
        {
            std::string data(size, '\0');
            for (size_t i = 0; i < size; i++)
                data[i] = char(i % 251);
            WriteBytes(block, data);
            SHELL_EXPECT(filelist::Sha256OfFile(block) == Sha(data));
        }
        std::atomic<bool> cancel = true;
        SHELL_EXPECT(filelist::Sha256OfFile(block, &cancel).empty());
        std::filesystem::remove(block);
        SHELL_EXPECT(filelist::Sha256OfFile(block).empty());

        // A sparse synthetic asset: its expected digest is independent of the implementation under test.
        const auto folder = updates / "large-release";
        const auto source = folder / "large.bin";
        constexpr uint64_t size = 320ULL << 20;
        const std::string expected = "9942003e84c1648820149cb7b82869eb1e6515ddd04951bd2c69f9273b09c053";
        WriteBytes(source, "");
        std::filesystem::resize_file(source, size);
        WriteBytes(folder / "SHA256SUMS", expected + "  large.bin\n");
        ReleaseInfo release;
        release.tag = "v99.0.0";
        release.assets = { { "large.bin", FileUrl(source), size },
            { "SHA256SUMS", FileUrl(folder / "SHA256SUMS"), 0 } };
        std::string error;
        uint64_t received = 0;
        uint64_t start = SDL_GetTicks();
        auto file = DownloadVerified(
            release, "large.bin", updates / "large-got", [&](uint64_t bytes) { received = bytes; }, nullptr, error);
        SHELL_EXPECT(!file.empty() && received == size && std::filesystem::file_size(file) == size);
        printf("Verified download: 320 MiB in %.3f s\n", double(SDL_GetTicks() - start) / 1000);
        start = SDL_GetTicks();
        SHELL_EXPECT(filelist::Sha256OfFile(source) == expected);
        printf("Shared file hash: 320 MiB in %.3f s\n", double(SDL_GetTicks() - start) / 1000);

        // Cancel at the first progress report, even if a fast local transfer has already finished writing.
        cancel = false;
        received = 0;
        file = DownloadVerified(
            release, "large.bin", updates / "large-cancel",
            [&](uint64_t bytes) {
                received = bytes;
                if (bytes > 0)
                    cancel = true;
            },
            &cancel, error);
        SHELL_EXPECT(file.empty() && cancel && received > 0 && error == "cancelled" &&
                     !std::filesystem::exists(updates / "large-cancel" / "large.bin") &&
                     !std::filesystem::exists(updates / "large-cancel" / "large.bin.part"));
        std::filesystem::remove_all(updates / "large-cancel");
        std::filesystem::remove_all(updates / "large-got");
        std::filesystem::remove_all(folder);

        // Cancellation at the final progress report must also stop the verification of a small download.
        MakeRelease(folder, "v99.0.0", { { "empty.bin", "" } }, {});
        SHELL_EXPECT(ParseRelease(ReadBytes(folder / "latest.json"), release));
        file = DownloadVerified(release, "empty.bin", updates / "empty-got", {}, nullptr, error);
        SHELL_EXPECT(!file.empty() && std::filesystem::file_size(file) == 0);
        cancel = false;
        file = DownloadVerified(
            release, "empty.bin", updates / "empty-cancel", [&](uint64_t) { cancel = true; }, &cancel, error);
        SHELL_EXPECT(file.empty() && cancel && error == "cancelled" &&
                     !std::filesystem::exists(updates / "empty-cancel" / "empty.bin"));

        // A file that vanishes before verification is a read failure, even for the digest of empty input.
        file = DownloadVerified(
            release, "empty.bin", updates / "empty-missing",
            [&](uint64_t) { std::filesystem::remove(updates / "empty-missing" / "empty.bin"); }, nullptr, error);
        SHELL_EXPECT(file.empty() && error.find("damaged") != std::string::npos);
        std::filesystem::remove_all(updates / "empty-got");
        std::filesystem::remove_all(updates / "empty-cancel");
        std::filesystem::remove_all(updates / "empty-missing");
        std::filesystem::remove_all(folder);
    }

    void ParseGamesLineChecks()
    {
        std::vector<GameUpdate> games;
        ParseGamesLine("Fixes.\n\n<!-- games: ssa=0.9.1 giants=0.8.1 swapforce=0.5.0 -->\n", "v1.2.3", games);
        SHELL_EXPECT(games.size() == 3 && games[0].id == "ssa" && games[0].version == "0.9.1" &&
                     games[2].id == "swapforce" && games[2].kit == "v1.2.3");
        ParseGamesLine("<!-- other --> <!--games:ssa=1.0.0 Bad=1.0.0 g=x h=1.0 "
                       "=2.0.0 y=1.0.0-beta k=-->",
            "v1", games);
        SHELL_EXPECT(games.size() == 2 && games[0].id == "ssa" &&
                     games[1].id == "h"); // bad ids, versions and empty entries are skipped
        ParseGamesLine("no line here, <!-- a comment --> <!-- games: ssa=1.0.0", "v1", games);
        SHELL_EXPECT(games.empty()); // none, or never closed
        SHELL_EXPECT(StripHtmlComments("a<!-- x -->b\n<!-- games: ssa=1.0.0 -->\nc<!-- open") == "ab\n\nc");
    }

    void UpdaterChecks(const std::filesystem::path& scratch)
    {
        // Versions.
        SHELL_EXPECT(ParseSemVer("v1.2.3").valid && ParseSemVer("v1.2.3").minor == 2 && ParseSemVer("1.2").patch == 0);
        SHELL_EXPECT(!ParseSemVer("latest").valid && !ParseSemVer("").valid);
        SHELL_EXPECT(ParseSemVer("kit-2.10.1-beta.2+build5").major == 2 &&
                     ParseSemVer("kit-2.10.1-beta.2+build5").pre == "beta.2");
        SHELL_EXPECT(IsNewer("v0.10.0", "0.9.9") && !IsNewer("v0.9.9", "0.10.0") && !IsNewer("v1.0.0", "1.0.0"));
        SHELL_EXPECT(
            IsNewer("v1.0.0", "1.0.0-rc.1") && !IsNewer("v1.0.0-rc.1", "1.0.0") && !IsNewer("nonsense", "1.0.0"));
        SHELL_EXPECT(IsNewer("0.7.0", "0.7.0-beta.1") && !IsNewer("0.7.0-beta.1", "0.7.0"));
        SHELL_EXPECT(ParseSemVer(LauncherVersion()).valid);
        // Test builds: a letter after the numbers is a pre-release, and its number counts as a number.
        SHELL_EXPECT(ParseSemVer("v0.9.8b1").patch == 8 && ParseSemVer("v0.9.8b1").pre == "b1");
        SHELL_EXPECT(IsNewer("0.9.8b2", "0.9.8b1") && IsNewer("0.9.8b10", "0.9.8b2") && IsNewer("v0.9.8", "0.9.8b10"));
        SHELL_EXPECT(IsNewer("0.9.8b1", "0.9.7") && !IsNewer("0.9.8b1", "0.9.8") && !IsNewer("v0.9.8b2", "0.9.8b2"));
        SHELL_EXPECT(IsNewer("1.0.0-beta.10", "1.0.0-beta.2") && !IsNewer("1.0.0-beta.2", "1.0.0-beta.10"));
        SHELL_EXPECT(ParseSemVer("skylanders-kit-windows-x64.zip").pre.empty() && ParseSemVer("1.2.zip").pre.empty());
        SHELL_EXPECT(IsBetaVersion("0.9.8b1") && IsBetaVersion("1.0.0-rc.1") && !IsBetaVersion("0.9.8") &&
                     !IsBetaVersion("latest"));
        for (const char* tag : { ".", ".." })
        {
            auto folder = KitFolderFor(scratch / "kits", tag).lexically_normal();
            SHELL_EXPECT(folder.parent_path() == (scratch / "kits").lexically_normal() && folder.filename() != "." &&
                         folder.filename() != "..");
        }

        // JSON and the release answer.
        std::string error;
        collection::Json value;
        SHELL_EXPECT(
            collection::Json::Parse("{\"a\":[1,2.5e1,\"x\\u00e9\\ud83d\\ude00\",true,null],\"b\":{}}", value, error) &&
            value["a"].Items()[1].AsNumber() == 25 && value["a"].Items()[2].AsString() == "x\xC3\xA9\xF0\x9F\x98\x80" &&
            value["a"].Items()[3].AsBool() && value["b"]["x"]["name"].AsString().empty() &&
            value["missing"]["assets"].Items().empty());
        SHELL_EXPECT(!collection::Json::Parse("{\"a\":", value, error) && !error.empty());
        SHELL_EXPECT(!collection::Json::Parse("[1] 2", value, error) &&
                     !collection::Json::Parse(std::string(200, '['), value, error));
        ReleaseInfo release;
        SHELL_EXPECT(
            !ParseRelease("<html>rate limited</html>", release, &error) && error.find("JSON") != std::string::npos);
        // Assets only from the configured repository's GitHub release downloads (its old
        // name still matches the new one).
        if (LauncherEnv("ARKEYAN_LAUNCHER_UPDATE_URL") == nullptr)
        {
            SHELL_EXPECT(TrustedAssetUrl("https://github.com/mflr0/Arkeyan-Launcher/"
                                         "releases/download/v0.8.0/SHA256SUMS",
                "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(TrustedAssetUrl("https://github.com/mflr0/Arkeyan-Launcher/"
                                         "releases/download/v0.8.0/a.zip",
                "mflr0/Skylauncher"));
            SHELL_EXPECT(!TrustedAssetUrl("https://github.com/mflr0/Other-Project/"
                                          "releases/download/v1/a.zip",
                "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(!TrustedAssetUrl("https://github.com/mflr0/Arkeyan-Launcher-fork/"
                                          "releases/download/v1/a.zip",
                "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(!TrustedAssetUrl("https://github.com/mflr0/Other-Project/"
                                          "releases/download/v1/a.zip",
                "mflr0/Skylauncher"));
            SHELL_EXPECT(!TrustedAssetUrl("https://github.com/someone/Arkeyan-Launcher/"
                                          "releases/download/v0.8.0/a.zip",
                "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(!TrustedAssetUrl(
                "https://example.com/mflr0/Arkeyan-Launcher/releases/download/v1/a.zip", "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(!TrustedAssetUrl(
                "http://github.com/mflr0/Arkeyan-Launcher/releases/download/v1/a.zip", "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(!TrustedAssetUrl(
                "https://github.com/mflr0/x/../y/releases/download/v1/a.zip", "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(
                !TrustedAssetUrl("https://github.com/mflr0/Arkeyan-Launcher/archive/v1.zip", "mflr0/Arkeyan-Launcher"));
            SHELL_EXPECT(!TrustedAssetUrl("file:///tmp/a.zip", "mflr0/Arkeyan-Launcher"));
        }
        SHELL_EXPECT(!ParseRelease("{\"message\":\"Not Found\"}", release, &error) &&
                     error.find("Not Found") != std::string::npos);
        std::filesystem::path updates = scratch / "updates";
        MakeRelease(updates / "r1", "v99.0.0",
            { { "ArkeyanLauncher.exe", "exe bytes" }, { "skylanders-kit-test.zip", "zip" } }, {});
        SHELL_EXPECT(ParseRelease(ReadBytes(updates / "r1" / "latest.json"), release) && release.tag == "v99.0.0");
        SHELL_EXPECT(release.notes.find("What\xE2\x80\x99s new") == 0 && release.assets.size() == 3 &&
                     FindAsset(release, "ArkeyanLauncher.exe")->size == 9);
        std::string sums = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f"
                           "20015ad  a b.txt\n"
                           "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7"
                           "852B855 *empty.bin\r\nshort  x\n";
        SHELL_EXPECT(FindChecksum(sums, "a b.txt").starts_with("ba7816bf") &&
                     FindChecksum(sums, "empty.bin").starts_with("e3b0c442"));
        SHELL_EXPECT(FindChecksum(sums, "x").empty() && FindChecksum(sums, "nothing").empty());
        // The release names the self-update and the kit lookup by tag use: the same
        // as up to 0.7.2.
#if defined(_WIN32)
        SHELL_EXPECT(
            LauncherAssetName() == "ArkeyanLauncher.exe" && KitAssetName() == "skylanders-kit-windows-x64.zip");
#elif defined(__APPLE__)
        SHELL_EXPECT(
            LauncherAssetName() == "ArkeyanLauncher-macOS.zip" && KitAssetName() == "skylanders-kit-macos-arm64.zip");
#else
        SHELL_EXPECT(LauncherAssetName() == "ArkeyanLauncher-x86_64.AppImage" &&
                     KitAssetName() == "skylanders-kit-linux-x64.zip");
#endif

        // Android's file picker answers with document URIs: those of the device's storage, an SD card and a download's
        // "raw:" id name a path; Recent's media ids and other apps' do not.
        {
            using androidapp::PathFromDocumentUri;
            SHELL_EXPECT(PathFromDocumentUri(
                             "content://com.android.externalstorage.documents/document/"
                             "primary%3ADownload%2FSpyro%20Disc.iso") == "/storage/emulated/0/Download/Spyro Disc.iso");
            SHELL_EXPECT(PathFromDocumentUri(
                             "content://com.android.externalstorage.documents/tree/1A2B-3C4D%3AGames/"
                             "document/1A2B-3C4D%3AGames%2Fgiants.iso") == "/storage/1A2B-3C4D/Games/giants.iso");
            SHELL_EXPECT(PathFromDocumentUri("content://com.android.providers.downloads.documents/document/"
                                             "raw%3A%2Fstorage%2Femulated%2F0%2FDownload%2Fssa.iso") ==
                         "/storage/emulated/0/Download/ssa.iso");
            SHELL_EXPECT(
                PathFromDocumentUri("content://com.android.providers.downloads.documents/document/msf%3A42").empty() &&
                PathFromDocumentUri("content://com.android.providers.downloads.documents/document/1234").empty());
            SHELL_EXPECT(
                PathFromDocumentUri("content://com.android.providers.media.documents/document/document%3A99").empty());
            SHELL_EXPECT(
                PathFromDocumentUri("content://com.android.externalstorage.documents/document/no-colon").empty());
            SHELL_EXPECT(PathFromDocumentUri("file:///sdcard/a%20b.iso") == "/sdcard/a b.iso" &&
                         PathFromDocumentUri("/sdcard/x.iso") == "/sdcard/x.iso");

            // The other way, for the Files app's folder view: only the shared storage has a document ID.
            using androidapp::DocumentIdFromPath;
            SHELL_EXPECT(DocumentIdFromPath("/storage/emulated/0/Arkeyan/logs") == "primary:Arkeyan/logs" &&
                         DocumentIdFromPath("/sdcard/Arkeyan/logs/") == "primary:Arkeyan/logs" &&
                         DocumentIdFromPath("/sdcard") == "primary:" &&
                         DocumentIdFromPath("/storage/1A2B-3C4D/Games") == "1A2B-3C4D:Games");
            SHELL_EXPECT(DocumentIdFromPath("/data/user/0/org.arkeyan.launcher/files/Arkeyan").empty() &&
                         DocumentIdFromPath("/sdcardx/a").empty() &&
                         DocumentIdFromPath("/storage/emulated/10/a").empty() &&
                         DocumentIdFromPath("/storage/self/primary/a").empty());

            // The SD cards and USB drives LauncherActivity.volumes lists; a card without a name shows its folder's.
            const auto volumes =
                androidapp::ParseVolumes("/storage/1A2B-3C4D\tSD card\n/storage/5E6F-7A8B\t\nno-path\tX\n/storage/cut");
            SHELL_EXPECT(volumes.size() == 2);
            SHELL_EXPECT(volumes[0].path == "/storage/1A2B-3C4D" && volumes[0].name == "SD card");
            SHELL_EXPECT(volumes[1].path == "/storage/5E6F-7A8B" && volumes[1].name == "5E6F-7A8B");
            SHELL_EXPECT(androidapp::ParseVolumes("").empty());
        }

        // Android: Arkeyan-Builder's @run-game request (movies/run.txt), the game the launcher installs and starts.
        {
            const androidapp::GameStart start = androidapp::ParseGameStart(
                "apk /w/out/a b.apk\npackage org.arkeyan.game.ssa\nargument /sdcard/Arkeyan/disc.iso\r\n"
                "environment ARKEYAN_HEADLESS=1\nenvironment ARKEYAN_PRESS=\nunknown x\nexit_file "
                "/w/movies/exited.txt\n");
            SHELL_EXPECT(start.apk == "/w/out/a b.apk" && start.package == "org.arkeyan.game.ssa" &&
                         (start.arguments == std::vector<std::string>{ "/sdcard/Arkeyan/disc.iso" }) &&
                         (start.environment == std::vector<std::string>{ "ARKEYAN_HEADLESS=1", "ARKEYAN_PRESS=" }) &&
                         start.exitFile == "/w/movies/exited.txt");
            SHELL_EXPECT(androidapp::ParseGameStart("apk x.apk\nexit_file e\n").package.empty());
            SHELL_EXPECT(androidapp::ParseGameStart("package p\nexit_file e\n").package.empty());
        }

        // ARKEYAN_LAUNCHER_UPDATE_URL is only ever a local fake release (file://): a remote or empty one is ignored with a
        // log line, and the GitHub addresses and checks stay. Plain http is never downloaded.
        {
            std::string logged;
            SDL_LogOutputFunction previousLog = nullptr;
            void* previousLogData = nullptr;
            SDL_GetLogOutputFunction(&previousLog, &previousLogData);
            SDL_SetLogOutputFunction(
                [](void* data, int, SDL_LogPriority, const char* message) {
                    *static_cast<std::string*>(data) += std::string(message) + "\n";
                },
                &logged);
            const std::string repo = "mflr0/Arkeyan-Launcher";
            const std::string githubAsset = "https://github.com/" + repo + "/releases/download/v1/a.zip";
            const std::string localRelease = FileUrl(updates / "r1" / "latest.json");
            ReleaseInfo local;
            SHELL_EXPECT(ParseRelease(ReadBytes(updates / "r1" / "latest.json"), local));
            for (const char* ignored : { "https://example.test/latest.json", "http://example.test/latest.json", "" })
            {
                TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", ignored);
                std::string why;
                SHELL_EXPECT(LatestReleaseUrl(repo) == "https://api.github.com/repos/" + repo + "/releases/latest" &&
                             TrustedAssetUrl(githubAsset, repo) &&
                             !TrustedAssetUrl(FileUrl(updates / "r1" / "ArkeyanLauncher.exe"), repo));
                SHELL_EXPECT(
                    DownloadVerified(local, "ArkeyanLauncher.exe", updates / "ignored", {}, nullptr, why).empty() &&
                    why.find("outside") != std::string::npos);
                SHELL_EXPECT(!HttpDownload("http://example.test/x", updates / "ignored" / "x").ok &&
                             !HttpDownload(localRelease, updates / "ignored" / "y").ok &&
                             !std::filesystem::exists(updates / "ignored" / "y"));
            }
            SHELL_EXPECT(
                logged.find("[update] ignored update URL override (only file:// is allowed)") != std::string::npos);
            TestUnsetEnv("ARKEYAN_LAUNCHER_UPDATE_URL");
            SHELL_EXPECT(!HttpDownload("http://example.test/x", updates / "ignored" / "x").ok);
            // Honoured: the local release's own files only, never a remote asset it names.
            TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", localRelease.c_str());
            SHELL_EXPECT(LatestReleaseUrl(repo) == localRelease && !TrustedAssetUrl(githubAsset, repo) &&
                         TrustedAssetUrl(FileUrl(updates / "r1" / "ArkeyanLauncher.exe"), repo) &&
                         !HttpDownload("http://example.test/x", updates / "ignored" / "x").ok);
            SHELL_EXPECT(logged.find("[update] test releases from " + localRelease) != std::string::npos);
            SDL_SetLogOutputFunction(previousLog, previousLogData);
            TestUnsetEnv("ARKEYAN_LAUNCHER_UPDATE_URL");
        }

        // Downloads: good, damaged, and a release without SHA256SUMS. Local releases
        // (file://) are the tests' own: allowed as the update tests allow them,
        // through ARKEYAN_LAUNCHER_UPDATE_URL.
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "r1" / "latest.json").c_str());
        std::string downloadError;
        auto file = DownloadVerified(release, "ArkeyanLauncher.exe", updates / "got", {}, nullptr, downloadError);
        SHELL_EXPECT(!file.empty() && ReadBytes(file) == "exe bytes" &&
                     !std::filesystem::exists(updates / "got" / "SHA256SUMS"));
        MakeRelease(updates / "r2", "v99.0.0", { { "ArkeyanLauncher.exe", "exe bytes" } },
            { { "ArkeyanLauncher.exe", std::string(64, 'a') } });
        ParseRelease(ReadBytes(updates / "r2" / "latest.json"), release);
        file = DownloadVerified(release, "ArkeyanLauncher.exe", updates / "got2", {}, nullptr, downloadError);
        SHELL_EXPECT(file.empty() && downloadError.find("damaged") != std::string::npos &&
                     !std::filesystem::exists(updates / "got2" / "ArkeyanLauncher.exe"));
        MakeRelease(updates / "r3", "v99.0.0", { { "ArkeyanLauncher.exe", "exe bytes" } }, {}, false);
        ParseRelease(ReadBytes(updates / "r3" / "latest.json"), release);
        file = DownloadVerified(release, "ArkeyanLauncher.exe", updates / "got3", {}, nullptr, downloadError);
        SHELL_EXPECT(file.empty() && downloadError.find("can't be verified") != std::string::npos);
        file = DownloadVerified(release, "Other.exe", updates / "got3", {}, nullptr, downloadError);
        SHELL_EXPECT(file.empty() && downloadError.find("Other.exe") != std::string::npos);
        MakeRelease(updates / "r-line", "v99.0.0", { { "ArkeyanLauncher.exe", "exe bytes" } }, {});
        WriteBytes(updates / "r-line" / "SHA256SUMS", Sha("other") + "  other.bin\n");
        SHELL_EXPECT(ParseRelease(ReadBytes(updates / "r-line" / "latest.json"), release));
        file = DownloadVerified(release, "ArkeyanLauncher.exe", updates / "got-line", {}, nullptr, downloadError);
        SHELL_EXPECT(file.empty() && downloadError.find("can't be verified") != std::string::npos &&
                     !std::filesystem::exists(updates / "got-line" / "ArkeyanLauncher.exe"));
        HttpResult missing = HttpDownload(FileUrl(updates / "nowhere.bin"), updates / "got4" / "x");
        SHELL_EXPECT(!missing.ok && !missing.error.empty() && !std::filesystem::exists(updates / "got4" / "x.part"));
        // A transfer cut after its first bytes fails as a download, not as a damaged file once the checksum runs (https:
        // plain http is refused before any connection).
        toyboxsocket::Startup();
        int port = 0;
        toyboxsocket::Handle listener = toyboxsocket::Listen(port);
        std::thread server([&] {
            if (toyboxsocket::Wait(&listener, 1, 10000) == 0)
                return;
            toyboxsocket::Handle client = toyboxsocket::Accept(listener);
            char request[2048];
            toyboxsocket::Receive(client, request, sizeof(request));
            toyboxsocket::Send(client, "HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\nten bytes!");
            toyboxsocket::Close(client);
        });
        HttpResult cut =
            HttpDownload("https://127.0.0.1:" + std::to_string(port) + "/cut.bin", updates / "got4" / "cut");
        server.join();
        toyboxsocket::Close(listener);
        SHELL_EXPECT(listener != toyboxsocket::Invalid && !cut.ok && cut.error.find("failed") != std::string::npos &&
                     !std::filesystem::exists(updates / "got4" / "cut") &&
                     !std::filesystem::exists(updates / "got4" / "cut.part"));

        DownloadHashChecks(updates);

        // Swapping: the new one in place, the old one kept as .old, undone when the
        // new one is missing.
        std::filesystem::path app = updates / "swap" / "ArkeyanLauncher.exe";
        WriteBytes(app, "old");
        WriteBytes(updates / "swap" / "new", "new");
        SHELL_EXPECT(ReplaceInPlace(app, updates / "swap" / "new", error) && ReadBytes(app) == "new" &&
                     ReadBytes(app.string() + ".old") == "old");
        SHELL_EXPECT(
            !ReplaceInPlace(app, updates / "swap" / "absent", error) && ReadBytes(app) == "new" && !error.empty());
        CleanupOldUpdate(app);
        SHELL_EXPECT(!std::filesystem::exists(app.string() + ".old") && ReadBytes(app) == "new");

        // An update stopped between the two moves leaves only the .old: the next start puts it
        // back instead of deleting it, and the next update keeps it as its backup.
        std::filesystem::rename(app, app.string() + ".old");
        CleanupOldUpdate(app);
        SHELL_EXPECT(ReadBytes(app) == "new" && !std::filesystem::exists(app.string() + ".old"));
        std::filesystem::rename(app, app.string() + ".old");
        WriteBytes(updates / "swap" / "newer", "newer");
        SHELL_EXPECT(ReplaceInPlace(app, updates / "swap" / "newer", error) && ReadBytes(app) == "newer" &&
                     ReadBytes(app.string() + ".old") == "new");

        // Bundles and kits are directory trees: rollback preserves nested contents,
        // then permits a retry.
        const auto bundle = updates / "bundle-swap" / "Launcher.app";
        const auto freshBundle = updates / "bundle-swap" / "fresh.app";
        WriteBytes(bundle / "Contents" / "runtime", "old executable");
        WriteBytes(bundle / "Contents" / "Resources" / "keep", "old resource");
        SHELL_EXPECT(!ReplaceInPlace(bundle, freshBundle, error));
        SHELL_EXPECT(error.find("Couldn't put the new") != std::string::npos &&
                     ReadBytes(bundle / "Contents" / "runtime") == "old executable");
        SHELL_EXPECT(ReadBytes(bundle / "Contents" / "Resources" / "keep") == "old resource" &&
                     !std::filesystem::exists(bundle.string() + ".old"));
        WriteBytes(freshBundle / "Contents" / "runtime", "new executable");
        SHELL_EXPECT(ReplaceInPlace(bundle, freshBundle, error));
        SHELL_EXPECT(ReadBytes(bundle / "Contents" / "runtime") == "new executable" &&
                     ReadBytes(std::filesystem::path(bundle.string() + ".old") / "Contents" / "Resources" / "keep") ==
                         "old resource");
        CleanupOldUpdate(bundle);
        SHELL_EXPECT(!std::filesystem::exists(bundle.string() + ".old") && !std::filesystem::exists(freshBundle));

        // Zips: unpacking, a path leaving its folder, and the kit swapped in without
        // losing the old one on failure.
        std::filesystem::path zip = updates / "kit.zip";
        MakeZip(zip, { { "ssa-kit-test/", "" }, { "ssa-kit-test/SSABuild", "binary" },
                         { "ssa-kit-test/SSABuild.exe", "binary" }, { "ssa-kit-test/res/a.txt", "a" } });
        std::filesystem::path kitFolder = updates / "game" / "ssa-kit";
        WriteBytes(kitFolder / "SSABuild", "old kit");
        WriteBytes(kitFolder / "SSABuild.exe", "old kit");
        SHELL_EXPECT(InstallKitZip(zip, kitFolder, error) && ReadBytes(kitFolder / "SSABuild") == "binary" &&
                     ReadBytes(kitFolder / "res" / "a.txt") == "a");
        SHELL_EXPECT(!std::filesystem::exists(kitFolder.string() + ".old") &&
                     !std::filesystem::exists(kitFolder.string() + ".new"));
        MakeZip(zip, { { "readme.txt", "no builder here" } });
        SHELL_EXPECT(!InstallKitZip(zip, kitFolder, error) && error.find("kit") != std::string::npos &&
                     ReadBytes(kitFolder / "SSABuild") == "binary");
        MakeZip(zip, { { "../evil.txt", "x" } });
        SHELL_EXPECT(!ExtractZip(zip, updates / "unz", error) && error.find("damaged") != std::string::npos &&
                     !std::filesystem::exists(updates / "evil.txt"));
        SHELL_EXPECT(!ExtractZip(updates / "r1" / "latest.json", updates / "unz2", error));
        // A directory creation failure must not report a successfully extracted
        // archive.
        MakeZip(zip, { { "blocked/child/", "" } });
        WriteBytes(updates / "blocked-unzip" / "blocked", "keep");
        SHELL_EXPECT(!ExtractZip(zip, updates / "blocked-unzip", error));
        SHELL_EXPECT(ReadBytes(updates / "blocked-unzip" / "blocked") == "keep");
        // Mark the first entry as a Unix symlink in the central directory. A later
        // entry must not follow it.
        MakeZip(zip, { { "escape", "../outside" }, { "escape/keep.txt", "overwritten" } });
        std::string linkedZip = ReadBytes(zip);
        const size_t central = linkedZip.find(std::string("PK\1\2", 4));
        SHELL_EXPECT(central != std::string::npos);
        linkedZip[central + 5] = 3;
        const unsigned attributes = 0120777u << 16;
        for (int byte = 0; byte < 4; byte++)
            linkedZip[central + 38 + byte] = char(attributes >> (byte * 8));
        WriteBytes(zip, linkedZip);
        WriteBytes(updates / "outside" / "keep.txt", "original");
        SHELL_EXPECT(!ExtractZip(zip, updates / "linked-unzip", error));
        SHELL_EXPECT(ReadBytes(updates / "outside" / "keep.txt") == "original");
        // A zip past its budget (entries, one size, the sum, names one file apart by case) or the free space is
        // refused before anything is written. The sizes are declared only: miniz stores a 1-byte stand-in.
        const auto budgetZip = [&](const std::vector<std::pair<std::string, uint64_t>>& entries) {
            mz_zip_archive archive{};
            void* data = nullptr;
            size_t size = 0;
            mz_zip_writer_init_heap(&archive, 0, 0);
            for (const auto& [name, bytes] : entries)
                mz_zip_writer_add_mem_ex(&archive, name.c_str(), bytes ? "x" : nullptr, bytes ? 1 : 0, nullptr, 0,
                    bytes ? MZ_ZIP_FLAG_COMPRESSED_DATA : 0, bytes, 0);
            mz_zip_writer_finalize_heap_archive(&archive, &data, &size);
            WriteBytes(zip, std::string(static_cast<const char*>(data), size));
            mz_zip_writer_end(&archive);
        };
        std::vector<std::pair<std::string, uint64_t>> many;
        for (int i = 0; i <= 20000; i++)
            many.push_back({ "e" + std::to_string(i), 0 });
        budgetZip(many);
        SHELL_EXPECT(!ExtractZip(zip, updates / "budget", error) && error.find("damaged") != std::string::npos &&
                     !std::filesystem::exists(updates / "budget"));
        budgetZip({ { "big", (1ull << 30) + 1 } });
        SHELL_EXPECT(!ExtractZip(zip, updates / "budget", error) && !std::filesystem::exists(updates / "budget"));
        budgetZip({ { "a", 1ull << 30 }, { "b", 1ull << 30 }, { "c", 1ull << 30 }, { "d", 1ull << 30 }, { "e", 1 } });
        SHELL_EXPECT(!ExtractZip(zip, updates / "budget", error) && !std::filesystem::exists(updates / "budget"));
        MakeZip(zip, { { "Kit/A.txt", "first" }, { "Kit/a.txt", "second" } });
        SHELL_EXPECT(!ExtractZip(zip, updates / "budget", error) && error.find("damaged") != std::string::npos &&
                     !std::filesystem::exists(updates / "budget"));
        MakeZip(zip, { { "Kit/", "" }, { "kit/", "" } });
        SHELL_EXPECT(!ExtractZip(zip, updates / "budget", error) && !std::filesystem::exists(updates / "budget"));
        MakeZip(zip, { { "Kit/a.txt", "abc" } });
        SHELL_EXPECT(!ExtractZip(zip, updates / "budget", error, 2) && error.find("space") != std::string::npos &&
                     !std::filesystem::exists(updates / "budget"));
        SHELL_EXPECT(
            ExtractZip(zip, updates / "budget", error, 3) && ReadBytes(updates / "budget" / "Kit" / "a.txt") == "abc");
        MakeZip(zip, { { "SSABuild", "first install" }, { "SSABuild.exe", "first install" } });
        SHELL_EXPECT(InstallKitZip(zip, updates / "fresh" / "ssa-kit", error) &&
                     ReadBytes(updates / "fresh" / "ssa-kit" / "SSABuild") == "first install");

        // The kit zip: Arkeyan-Builder at the root, or SSABuild (a kit for 0.4.x
        // launchers), wrapped or not.
        {
            MakeZip(zip, { { "skylanders-kit-test/Arkeyan-Builder", "new builder" },
                             { "skylanders-kit-test/Arkeyan-Builder.exe", "new builder" } });
            SHELL_EXPECT(InstallKitZip(zip, updates / "fresh" / "builder-kit", error) &&
                         ReadBytes(updates / "fresh" / "builder-kit" / "Arkeyan-Builder") == "new builder");
            MakeZip(zip, { { "Arkeyan-Builder", "root" }, { "Arkeyan-Builder.exe", "root" }, { "SSABuild", "copy" },
                             { "SSABuild.exe", "copy" } });
            SHELL_EXPECT(InstallKitZip(zip, updates / "fresh" / "both-kit", error) &&
                         ReadBytes(updates / "fresh" / "both-kit" / "SSABuild") == "copy");
            // The kit folder is found with either builder and either folder name.
            std::filesystem::path builderKit = updates / "kits" / "skylanders-kit-test";
#if defined(_WIN32)
            WriteBytes(builderKit / "Arkeyan-Builder.exe", "x");
#else
            WriteBytes(builderKit / "Arkeyan-Builder", "x");
#endif
            auto kit = InstallKitIn(builderKit);
            SHELL_EXPECT(kit && kit->builder.filename().string().starts_with("Arkeyan-Builder"));
            auto oldKit = InstallKitIn(updates / "game" / "ssa-kit");
            SHELL_EXPECT(oldKit && oldKit->builder.filename().string().starts_with("SSABuild"));
            // A kit up to 0.7.2 has SkyBuild: still installed from its zip and found;
            // Arkeyan-Builder wins beside it.
            MakeZip(zip, { { "skylanders-kit-test/SkyBuild", "older builder" },
                             { "skylanders-kit-test/SkyBuild.exe", "older builder" } });
            SHELL_EXPECT(InstallKitZip(zip, updates / "fresh" / "older-kit", error) &&
                         ReadBytes(updates / "fresh" / "older-kit" / "SkyBuild") == "older builder");
            auto olderKit = InstallKitIn(updates / "fresh" / "older-kit");
            SHELL_EXPECT(olderKit && olderKit->builder.stem() == "SkyBuild");
            WriteBytes(updates / "fresh" / "older-kit" / "Arkeyan-Builder", "x");
            WriteBytes(updates / "fresh" / "older-kit" / "Arkeyan-Builder.exe", "x");
            olderKit = InstallKitIn(updates / "fresh" / "older-kit");
            SHELL_EXPECT(olderKit && olderKit->builder.stem() == "Arkeyan-Builder");
        }

        // The manager: a check against the fake latest.json, then the kit update from
        // it.
        TestSetEnv("ARKEYAN_LAUNCHER_DATA", (updates / "data").string().c_str());
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "r1" / "latest.json").c_str());
        UpdateManager manager;
        UpdateManager::Settings settings;
        manager.Check(settings);
        WaitFor(manager);
        UpdateManager::State state = manager.Snapshot();
        SHELL_EXPECT(state.checked && state.launcherNewer && state.launcher.tag == "v99.0.0" && state.games.empty() &&
                     state.phase == UpdateManager::Phase::Idle);
        MakeRelease(updates / "r4", "v0.0.1", { { "ArkeyanLauncher.exe", "x" } }, {});
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "r4" / "latest.json").c_str());
        manager.Check(settings);
        WaitFor(manager);
        SHELL_EXPECT(manager.Snapshot().checked &&
                     manager.Snapshot().launcherNewer == IsBetaVersion(LauncherVersion()) &&
                     manager.Snapshot().downgrade == IsBetaVersion(LauncherVersion()));
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "none.json").c_str());
        manager.Check(settings);
        WaitFor(manager);
        SHELL_EXPECT(!manager.Snapshot().checked && !manager.Snapshot().checkError.empty());

        // Game updates: the hidden line of a release's notes lists each game's
        // version (here Giants alone is ahead of what is built); a body without the
        // line: no game updates and no complaint.
        ParseGamesLineChecks();
        const std::string withLine = "Notes.\n\n<!-- games: ssa=0.9.0 giants=0.8.2 x=? -->";
        MakeRelease(updates / "r5", "v2.0.0", { { "ArkeyanLauncher.exe", "x" } }, {}, true, withLine);
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "r5" / "latest.json").c_str());
        settings.kitRepo = "someone/kit";
        manager.Check(settings);
        WaitFor(manager);
        state = manager.Snapshot();
        SHELL_EXPECT(state.checked && state.games.size() == 2 && state.games[1].id == "giants" &&
                     state.games[1].version == "0.8.2" && state.games[1].kit == "v2.0.0");
        MakeRelease(updates / "r5c", "v2.0.0", { { "ArkeyanLauncher.exe", "x" } }, {});
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "r5c" / "latest.json").c_str());
        manager.Check(settings);
        WaitFor(manager);
        SHELL_EXPECT(manager.Snapshot().checked && manager.Snapshot().games.empty()); // a body without the line
        // Receive betas: the list of releases, the newest of its test builds and finals; off, the latest final only.
        // Drafts are never offered.
        auto releaseJson = [&](const std::string& name, const std::string& tag, bool prerelease, bool draft,
                               const std::string& notes) {
            MakeRelease(updates / "list" / name, tag, { { "ArkeyanLauncher.exe", "x" } }, {}, true, notes);
            std::string json = ReadBytes(updates / "list" / name / "latest.json");
            json.replace(json.find("\"prerelease\":false"), 18,
                std::string("\"prerelease\":") + (prerelease ? "true" : "false") +
                    ",\"draft\":" + (draft ? "true" : "false"));
            return json;
        };
        const std::string finalJson = releaseJson("final", "v99.0.0", false, false, "<!-- games: ssa=9.0.0 -->");
        WriteBytes(updates / "list" / "latest.json", finalJson);
        WriteBytes(updates / "list" / "releases.json",
            "[" + releaseJson("draft", "v99.2.0", false, true, "") + "," +
                releaseJson("b2", "v99.1.0b2", true, false, "") + "," +
                releaseJson("b10", "v99.1.0b10", true, false, "<!-- games: ssa=9.1.0 -->") + "," + finalJson + "]");
        TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "list" / "latest.json").c_str());
        settings.kitRepo = settings.repo;
        manager.Check(settings);
        WaitFor(manager);
        state = manager.Snapshot();
        SHELL_EXPECT(state.checked && state.launcherNewer && state.launcher.tag == "v99.0.0" &&
                     state.games.size() == 1 && state.games[0].kit == "v99.0.0");
        settings.betas = true;
        manager.Check(settings);
        WaitFor(manager);
        state = manager.Snapshot();
        SHELL_EXPECT(state.checked && state.launcherNewer && state.launcher.tag == "v99.1.0b10" &&
                     state.launcher.prerelease && state.games.size() == 1 && state.games[0].version == "9.1.0" &&
                     state.games[0].kit == "v99.1.0b10");
        WriteBytes(updates / "list" / "releases.json", "[" + releaseJson("final2", "v99.1.0", false, false, "") + "," +
                                                           releaseJson("b10", "v99.1.0b10", true, false, "") + "]");
        manager.Check(settings);
        WaitFor(manager);
        SHELL_EXPECT(manager.Snapshot().launcher.tag == "v99.1.0"); // the final version after its test builds
        WriteBytes(updates / "list" / "releases.json", "{\"message\":\"Not Found\"}");
        manager.Check(settings);
        WaitFor(manager);
        SHELL_EXPECT(
            !manager.Snapshot().checked && manager.Snapshot().checkError.find("Not Found") != std::string::npos);
        std::vector<ReleaseInfo> none;
        SHELL_EXPECT(NewestRelease(none, true) == nullptr);
        settings = {};
        // The kit download INSTALL starts with: the release of this launcher's tag,
        // else the latest, verified, then found.
        auto setEnv = [](const char* name, const std::string& value) { TestSetEnv(name, value.c_str()); };
        TestUnsetEnv("ARKEYAN_LAUNCHER_KIT");
        std::string launcherTag = "v" + LauncherVersion();
        std::string dlZip = MakeZip(updates / "dl" / KitAssetName(),
            { { "ssa-kit/", "" }, { "ssa-kit/SSABuild", "dl kit" }, { "ssa-kit/SSABuild.exe", "dl kit" },
                { "ssa-kit/kit.txt", "build=b9\n" } });
        MakeRelease(updates / "dl", launcherTag, { { KitAssetName(), dlZip } }, {});
        std::filesystem::create_directories(updates / "dl-other");
        std::filesystem::copy_file(updates / "dl" / "latest.json", updates / "dl-other" / (launcherTag + ".json"));
        MakeRelease(
            updates / "dl-other", "v77.0.0", { { KitAssetName(), "wrong zip" } }, {}); // the latest: must not be used
        setEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "dl-other" / "latest.json"));
        std::string kitError, kitTag;
        uint64_t lastBytes = 0;
        std::filesystem::path kitDir = DownloadKit(
            "x/y", launcherTag, DownloadedKitsFolder(), [&](uint64_t bytes, uint64_t) { lastBytes = bytes; }, nullptr,
            kitError, &kitTag);
        SHELL_EXPECT(!kitDir.empty() && kitDir == DownloadedKitsFolder() / launcherTag && kitTag == launcherTag &&
                     lastBytes == dlZip.size());
        SHELL_EXPECT(ReadBytes(kitDir / "SSABuild") == "dl kit" &&
                     !std::filesystem::exists(DownloadedKitsFolder() / ".download"));
        auto found = FindInstallKit({});
        SHELL_EXPECT(found && found->folder == kitDir && found->version == "b9");
        // A work folder left by a cut-short kit install is never a kit, however its name reads.
        WriteBytes(DownloadedKitsFolder() / "v99.0.0.old" / "SSABuild", "leftover");
        WriteBytes(DownloadedKitsFolder() / "v99.0.0.old" / "SSABuild.exe", "leftover");
        found = FindInstallKit({});
        SHELL_EXPECT(found && found->folder == kitDir);
        std::filesystem::remove_all(DownloadedKitsFolder() / "v99.0.0.old");
        // A newer downloaded kit wins, whatever the folder dates are.
        WriteBytes(DownloadedKitsFolder() / "v99.0.0" / "SSABuild", "newer");
        WriteBytes(DownloadedKitsFolder() / "v99.0.0" / "SSABuild.exe", "newer");
        found = FindInstallKit({});
        SHELL_EXPECT(found && found->folder == DownloadedKitsFolder() / "v99.0.0");
        std::filesystem::remove_all(DownloadedKitsFolder() / "v99.0.0");
        // No release of that tag: the latest.
        std::string latestZip = MakeZip(
            updates / "dl-latest" / KitAssetName(), { { "SSABuild", "latest kit" }, { "SSABuild.exe", "latest kit" } });
        MakeRelease(updates / "dl-latest", "v77.0.0", { { KitAssetName(), latestZip } }, {});
        setEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "dl-latest" / "latest.json"));
        kitDir = DownloadKit("x/y", launcherTag, updates / "data2" / "kit", {}, nullptr, kitError);
        SHELL_EXPECT(kitDir == updates / "data2" / "kit" / "v77.0.0" && ReadBytes(kitDir / "SSABuild") == "latest kit");
        // A bad hash and a SHA256SUMS without the line are refused, and nothing is
        // left behind.
        MakeRelease(updates / "dl-bad", "v78.0.0", { { KitAssetName(), latestZip } },
            { { KitAssetName(), std::string(64, 'b') } });
        setEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "dl-bad" / "latest.json"));
        kitDir = DownloadKit("x/y", launcherTag, updates / "data3" / "kit", {}, nullptr, kitError);
        SHELL_EXPECT(kitDir.empty() && kitError.find("damaged") != std::string::npos &&
                     !std::filesystem::exists(updates / "data3" / "kit" / "v78.0.0"));
        MakeRelease(updates / "dl-line", "v79.0.0", { { KitAssetName(), latestZip }, { "other.bin", "x" } }, {});
        WriteBytes(updates / "dl-line" / "SHA256SUMS", Sha("x") + "  other.bin\n");
        setEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "dl-line" / "latest.json"));
        kitDir = DownloadKit("x/y", launcherTag, updates / "data3" / "kit", {}, nullptr, kitError);
        SHELL_EXPECT(kitDir.empty() && kitError.find("can't be verified") != std::string::npos);
        MakeRelease(updates / "dl-noasset", "v80.0.0", { { "ArkeyanLauncher.exe", "x" } }, {});
        setEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "dl-noasset" / "latest.json"));
        SHELL_EXPECT(DownloadKit("x/y", launcherTag, updates / "data3" / "kit", {}, nullptr, kitError).empty() &&
                     kitError.find(KitAssetName()) != std::string::npos);
        // On a thread, as the card polls it.
        setEnv("ARKEYAN_LAUNCHER_UPDATE_URL", FileUrl(updates / "dl-latest" / "latest.json"));
        KitDownloader downloader;
        downloader.Start("x/y", launcherTag, updates / "data4" / "kit");
        for (int i = 0; i < 500 && downloader.Running(); i++)
            SDL_Delay(20);
        KitDownloader::Snapshot_ result = downloader.Snapshot();
        SHELL_EXPECT(result.state == KitDownloader::State::Done && result.tag == "v77.0.0" &&
                     std::filesystem::exists(result.folder / "SSABuild"));
        // A cancel, wherever it lands (the download or the unpacking), ends as cancelled: no install starts.
        downloader.Start("x/y", launcherTag, updates / "data5" / "kit");
        downloader.Cancel();
        for (int i = 0; i < 500 && downloader.Running(); i++)
            SDL_Delay(20);
        SHELL_EXPECT(downloader.Snapshot().state == KitDownloader::State::Cancelled);
        TestUnsetEnv("ARKEYAN_LAUNCHER_DATA");
        TestUnsetEnv("ARKEYAN_LAUNCHER_UPDATE_URL");
        printf("Updater: versions, release JSON, SHA-256 check, swap with rollback, "
               "kit zip and the manager checked\n");
    }

    // Settings > Game data: the game's save backups, listed and restored; a restore
    // is refused while the game runs.
    void SaveBackupChecks(const std::filesystem::path& scratch)
    {
        const std::filesystem::path saves = scratch / "save-backup" / "saves";
        const std::filesystem::path save = saves / "00000002" / "Skylanders - Global Data" / "GLOBAL.DAT";
        savebackup::SetGameRunning(false, saves);
        WriteBytes(save, "the save as the game left it");

        // A backup the game made before overwriting the save.
        savebackup::Backup backup = savebackup::BackupFile(saves, save, "20261025-093000");
        SHELL_EXPECT(backup.ok && backup.copied && backup.stamp == "20261025-093000");
        std::vector<savebackup::Entry> entries = savebackup::List(saves);
        SHELL_EXPECT(entries.size() == 1 && entries.front().date == "2026-10-25" && entries.front().time == "09:30:00");
        SHELL_EXPECT(entries.front().bytes == std::string("the save as the game left it").size());

        // A newer save on top of it; a running game refuses the restore and leaves
        // both alone.
        WriteBytes(save, "the new save");
        savebackup::SetGameRunning(true, saves);
        savebackup::Restore refused = savebackup::RestoreBackup(saves, "20261025-093000");
        SHELL_EXPECT(!refused.ok && refused.error == "the game is running" && ReadBytes(save) == "the new save");
        savebackup::SetGameRunning(false, saves);

        // Restored byte for byte, with the new save kept as a backup of its own.
        savebackup::Restore restored = savebackup::RestoreBackup(saves, "20261025-093000");
        SHELL_EXPECT(restored.ok && restored.files == 1 && ReadBytes(save) == "the save as the game left it");
        SHELL_EXPECT(savebackup::List(saves).size() == 2); // the restore's own safety copy and the restored one
        SHELL_EXPECT(!savebackup::RestoreBackup(saves, "20260101-000000").ok);
        printf("Save backups: listed, refused while the game runs, restored byte for "
               "byte\n");
    }
} // namespace

namespace
{
    void ReportChecks(const std::filesystem::path& scratch)
    {
        launcher_report::Identity identity;
        identity.userName = "alice";
        identity.computerName = "Alices-MacBook-Pro.local";
        identity.homeFolder = "/Users/alice";
        identity.isoFolder = "/Volumes/My Games/SSA";

        // The three home folders, with both separator spellings on Windows.
        SHELL_EXPECT(launcher_report::Redact("/Users/alice/Library/Application Support/Skylanders", identity) ==
                     "~/Library/Application Support/Skylanders");
        SHELL_EXPECT(
            launcher_report::Redact("/home/alice/.local/share/Skylanders", identity) == "~/.local/share/Skylanders");
        SHELL_EXPECT(launcher_report::Redact("C:\\Users\\alice\\AppData\\Roaming\\Skylanders", identity) ==
                     "~\\AppData\\Roaming\\Skylanders");
        SHELL_EXPECT(launcher_report::Redact("C:/Users/alice/AppData/Roaming/Skylanders", identity) ==
                     "~/AppData/Roaming/Skylanders");
        SHELL_EXPECT(launcher_report::Redact("C:\\Users\\alice\\AppData", identity) == "~\\AppData");
        // Another account is not touched, and neither is a longer name that starts
        // with ours.
        SHELL_EXPECT(launcher_report::Redact("/Users/alicia/x C:\\Users\\alice2\\x", identity) ==
                     "/Users/alicia/x C:\\Users\\alice2\\x");

        // The account name inside other text, whole only.
        SHELL_EXPECT(launcher_report::Redact("Logged in as alice; alicia stayed.", identity) ==
                     "Logged in as <user>; alicia stayed.");
        SHELL_EXPECT(launcher_report::Redact("mail alice@example.test", identity) == "mail <user>@example.test");
        SHELL_EXPECT(launcher_report::Redact("alice's files", identity) == "<user>'s files");

        // The computer name, and its short form.
        SHELL_EXPECT(launcher_report::Redact("host Alices-MacBook-Pro.local, name Alices-MacBook-Pro", identity) ==
                     "host <computer>, name <computer>");

        // The disc image's folder, before the home folder it may sit in.
        SHELL_EXPECT(launcher_report::Redact("/Volumes/My Games/SSA/disc.iso", identity) == "<iso folder>/disc.iso");
        SHELL_EXPECT(launcher_report::Redact("D:\\Games\\SSA\\disc.iso", identity) == "D:\\Games\\SSA\\disc.iso");
        launcher_report::Identity windows = identity;
        windows.isoFolder = "D:\\Games\\SSA";
        SHELL_EXPECT(launcher_report::Redact("D:\\Games\\SSA\\disc.iso", windows) == "<iso folder>\\disc.iso");
        SHELL_EXPECT(
            launcher_report::Redact("/Volumes/My Games/SSA2/disc.iso", identity) == "/Volumes/My Games/SSA2/disc.iso");

        // Nothing else changes: a text without the identity is returned as it is,
        // byte for byte.
        std::string plain = "line one\r\n\tspaced  two\n[]{}%$#@! caf\xC3\xA9\n";
        SHELL_EXPECT(launcher_report::Redact(plain, identity) == plain);
        SHELL_EXPECT(launcher_report::Redact("before /Users/alice after", identity) == "before ~ after");
        SHELL_EXPECT(launcher_report::Redact("", identity).empty());

        // launcher.ini names every game's disc and the Games folder: none of those folders is in a report, whatever game
        // it is for.
        {
            const std::filesystem::path other = scratch / "reportfolders";
            std::filesystem::create_directories(other);
            WriteBytes(other / "launcher.ini", "[launcher]\ngames=E:\\Alice SSD\\Games\n[ssa]\niso=D:\\Discs\\SSA.iso\n"
                                               "[giants]\niso=/Volumes/Alice Backup/Giants.iso\n");
            launcher_report::Sources paths;
            paths.settingsFile = other / "launcher.ini";
            paths.runtimeFolder = paths.logFolder = other;
            paths.iso = "D:\\Discs\\SSA.iso";
            const std::string anonymous = launcher_report::BuildReport(paths);
            SHELL_EXPECT(anonymous.find("Alice SSD") == std::string::npos);
            SHELL_EXPECT(anonymous.find("Alice Backup") == std::string::npos);
            // A disc the settings no longer name, quoted by an older log (the report's and Copy game log's).
            const std::string quoted = "[disc] image /Volumes/Alice Old/SSA.iso opened\n[disc] H:\\Alice USB\\G.ISO\n";
            WriteBytes(other / "install.prev.log", quoted);
            const std::string older = launcher_report::BuildReport(paths);
            SHELL_EXPECT(older.find("Alice Old") == std::string::npos && older.find("Alice USB") == std::string::npos);
            const std::string copied = launcher_report::Anonymous(quoted, {});
            SHELL_EXPECT(copied.find("Alice") == std::string::npos && copied.find("SSA.iso") != std::string::npos);
            // A removable or second drive's name and folders are often the player's, whatever the path points at.
            for (const char* line : { "[texpack] folder /run/media/<user>/Alice Deck/Packs",
                     "[portal] dump /media/<user>/Alice Stick/figures/spyro.sky", "games=/Volumes/Alice SSD",
                     "kit=/mnt/Alice Drive/kits", "[save] E:\\Alice Perso\\saves", "[save] F:/Alice Perso/saves",
                     "[copy] \\\\NAS\\Alice share\\copy",
                     "[log] /var/run/media/<user>/Alice Deck/Arkeyan.log, started" })
                SHELL_EXPECT(launcher_report::Anonymous(line, {}).find("Alice") == std::string::npos);
            SHELL_EXPECT(launcher_report::Anonymous("[disc] /run/media/<user>/Alice Deck/SSA.iso", {}) ==
                         "[disc] <folder>/SSA.iso"); // a disc image's folder has its own word
            // What names nothing of the player's is left as it is.
            for (const char* plain : { "see https://github.com/a/b", "[gpu] C:\\Windows\\System32\\d3d12.dll",
                     "[perf] 60 fps, 16.6 ms p99", "~/media/notes", "/usr/lib/libSDL3.so" })
                SHELL_EXPECT(launcher_report::Anonymous(plain, {}) == plain);
        }
        // The cleaning runs at every start: a second pass changes nothing, whatever the account or computer is called,
        // and words a log is made of are never taken for a name.
        {
            const char* corpus = "[log] C:\\Users\\User\\AppData\\Roaming\\Skylanders\\SSA\\Arkeyan.log\n"
                                 "# game ssa\n[input] user 1 connected\n[log] started\n[system] host computer\n"
                                 "[save] <drive>/a.sky <folder>/b.iso <computer> <user> <iso folder>\n";
            for (const auto& [user, computer] : std::vector<std::pair<const char*, const char*>>{ { "User", "" },
                     { "user", "" }, { "game", "" }, { "log", "" }, { "folder", "computer" }, { "drive", "Mac" } })
            {
                launcher_report::Identity who;
                who.userName = user;
                who.computerName = computer;
                const std::string once = launcher_report::Anonymous(corpus, who);
                SHELL_EXPECT(launcher_report::Anonymous(once, who) == once);
                for (const char* kept : { "# game ssa\n", "[input] user 1 connected\n", "[log] started\n",
                         "<drive>/a.sky <folder>/b.iso <computer> <user> <iso folder>" })
                    SHELL_EXPECT(once.find(kept) != std::string::npos);
            }
            // A disc kept straight in the home folder hides that disc's folder, not every home path.
            launcher_report::Identity sam;
            sam.userName = "sam";
            sam.homeFolder = "/Users/sam";
            SHELL_EXPECT(launcher_report::Anonymous("[disc] /Users/sam/SSA.iso\n[log] /Users/sam/Library/x.log\n",
                             sam) == "[disc] ~/SSA.iso\n[log] ~/Library/x.log\n");
            launcher_report::Identity fromSettings = sam;
            WriteBytes(scratch / "home-disc.ini",
                "[ssa]\niso=/Users/sam/SSA.iso\n[giants]\niso=/Users/sam/Discs/G.iso\n"
                "[ssa_wiiu]\nlanguages_disc=/Volumes/Sam Wii/S.rvz\n");
            launcher_report::AddSettingsFolders(fromSettings, scratch / "home-disc.ini");
            SHELL_EXPECT(
                (fromSettings.otherFolders == std::vector<std::string>{ "/Users/sam/Discs", "/Volumes/Sam Wii" }));
            // The launcher's capture names the game and its disc on one line: each path keeps what it needs.
            SHELL_EXPECT(launcher_report::Anonymous("# /Users/sam/Games/SSA.app /Volumes/Ext Disk/Discs/SSA.iso",
                             sam) == "# ~/Games/SSA.app <folder>/SSA.iso");
            // Any account's folder, in any spelling: a short name, doubled separators, another account, a second home root.
            for (const auto& [in, out] : std::vector<std::pair<const char*, const char*>>{
                     { "[tmp] C:\\Users\\JEANDU~1\\AppData\\Local\\Temp\\x.log",
                         "[tmp] C:\\Users\\<user>\\AppData\\Local\\Temp\\x.log" },
                     { "{\"iso\":\"C:\\\\Users\\\\jeand\\\\x.bin\"}", "{\"iso\":\"C:\\\\Users\\\\<user>\\\\x.bin\"}" },
                     { "[log] /home/other/.local/x", "[log] /home/<user>/.local/x" },
                     { "[log] /var/home/jean/.local/x", "[log] /var/home/<user>/.local/x" },
                     { "[log] C:/Users/Public/x", "[log] C:/Users/Public/x" } })
                SHELL_EXPECT(launcher_report::Anonymous(in, {}) == out);
            SHELL_EXPECT(
                launcher_report::Anonymous("games=/var/mnt/Jean Perso/Games", {}).find("Jean") == std::string::npos);
            // The online room's address and password never leave in a report.
            const std::filesystem::path online = scratch / "online-report";
            std::filesystem::create_directories(online);
            WriteBytes(
                online / "launcher.ini", "[ssa.online]\naddress=203.0.113.9:47640\npassword=hunter2\nport=47640\n");
            launcher_report::Sources room;
            room.settingsFile = online / "launcher.ini";
            room.runtimeFolder = room.logFolder = online;
            const std::string roomReport = launcher_report::BuildReport(room);
            SHELL_EXPECT(roomReport.find("hunter2") == std::string::npos);
            SHELL_EXPECT(roomReport.find("203.0.113.9") == std::string::npos);
            SHELL_EXPECT(roomReport.find("port=47640") != std::string::npos);
        }
        // At start-up the cleaning runs off the window's thread, and whoever reads a log waits for it: the copy is clean.
        {
            const std::filesystem::path logs = scratch / "logclean-start";
            std::filesystem::create_directories(logs);
            const std::string home = launcher_report::CurrentIdentity("").homeFolder;
            WriteBytes(logs / "Arkeyan.log", "[log] " + home + "/Library/Skylanders/SSA/Arkeyan.log\n");
            WriteBytes(logs / CaptureLogName, "# game ssa\n[disc] /Volumes/Alice SSD/SSA.iso\n");
            TestSetEnv("ARKEYAN_LAUNCHER_LOG_DIR", logs.string().c_str());
            CleanGameLogsInBackground(scratch / "no-settings.ini");
            const std::string copied = GameLogText();
            SHELL_EXPECT(!copied.empty() && copied.find("Alice") == std::string::npos);
            WaitGameLogs();
            std::ifstream in(logs / "Arkeyan.log", std::ios::binary);
            const std::string own((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            SHELL_EXPECT(home.size() < 2 || own.find(home) == std::string::npos);
            std::ifstream capture(logs / CaptureLogName, std::ios::binary);
            const std::string captured((std::istreambuf_iterator<char>(capture)), std::istreambuf_iterator<char>());
            SHELL_EXPECT(captured.starts_with("# game ssa\n") && captured.find("Alice") == std::string::npos);
        }
        // The game logs on disk, which players attach by hand, are redacted where they are: same time (the newest log is
        // found by it), and a second pass changes nothing.
        {
            const std::filesystem::path file = scratch / "logclean" / "Arkeyan.log";
            std::filesystem::create_directories(file.parent_path());
            WriteBytes(file, "[log] /home/alice/.local/share/Skylanders/SSA/Arkeyan.log\r\n"
                             "[disc] /run/media/alice/Alice Deck/SSA.iso\n[perf] 60 fps\n");
            const auto written = std::filesystem::last_write_time(file) - std::chrono::hours(3);
            std::filesystem::last_write_time(file, written);
            launcher_report::Identity player;
            player.userName = "alice";
            player.homeFolder = "/home/alice";
            SHELL_EXPECT(launcher_report::AnonymiseFile(file, player));
            std::string clean;
            {
                std::ifstream in(file, std::ios::binary);
                clean.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            SHELL_EXPECT(clean == "[log] ~/.local/share/Skylanders/SSA/Arkeyan.log\r\n"
                                  "[disc] <folder>/SSA.iso\n[perf] 60 fps\n");
            const auto moved = std::filesystem::last_write_time(file) - written;
            SHELL_EXPECT(moved < std::chrono::seconds(2) && moved > -std::chrono::seconds(2));
            SHELL_EXPECT(!launcher_report::AnonymiseFile(file, player));
        }
        // The whole report: every file, the versions and the GPU line, all redacted.
        std::filesystem::path data = scratch / "reportdata";
        std::filesystem::path game = data / "SSA";
        std::filesystem::create_directories(game / "install-logs");
        std::filesystem::create_directories(data / "logs");
        WriteBytes(data / "launcher.ini", "[video]\nvsync=1\n[ssa]\niso=/Users/alice/Documents/SSA.iso\n");
        WriteBytes(game / "SSARecomp.log", "[log] /Users/alice/Library/Application "
                                           "Support/Skylanders/SSA/SSARecomp.log\n"
                                           "[version] SSARecomp 1.0.0, build abc123\n[system] macOS "
                                           "15\n[system] CPU Test CPU 3000\n"
                                           "[gpu] adapter Apple M2: vendor 106B, integrated, unified memory, "
                                           "8192 MB of video memory, driver n/a\n"
                                           "[gpu] Metal on Apple M2, swapchain output\n");
        WriteBytes(game / "SSARecomp.prev.log", "previous run\n\nFault (signal 11 segv) at host address 0x0\n"
                                                "[crash] where: guest thread 7, lr 0x8262D6D4, ctr 0x82850DA8, r1 "
                                                "0x700B7D30, r3 0x40070600, r31 0x82BB0000\n"
                                                "[crash] guest function: sub_822A95C0, called from sub_8262D690\n");
        WriteBytes(game / "install.log", "@done /Users/alice/Applications/SSARecomp\n");
        WriteBytes(game / "install.prev.log", "previous install\n");
        WriteBytes(game / "install-logs" / "compile.txt", "compiled on Alices-MacBook-Pro.local\n");
        WriteBytes(data / "logs" / "skylauncher-game.log", "started\n");
        WriteBytes(data / "logs" / "migration.log", "moved /Users/alice/Library/Application Support/SSARecomp\n");

        launcher_report::Sources sources;
        sources.runtimeFolder = game;
        sources.logFolder = data / "logs";
        sources.settingsFile = data / "launcher.ini";
        sources.iso = "/Users/alice/Documents/SSA.iso";
        sources.userName = identity.userName;
        sources.computerName = identity.computerName;
        sources.homeFolder = identity.homeFolder;
        sources.versions = launcher_report::ReadVersions("0.4.0", "1.2.3", game);
        std::string report = launcher_report::BuildReport(sources);
        SHELL_EXPECT(
            report.find("Launcher: 0.4.0\n") != std::string::npos && report.find("Kit: 1.2.3\n") != std::string::npos);
        SHELL_EXPECT(report.find("Version: SSARecomp 1.0.0, build abc123\n") != std::string::npos);
        SHELL_EXPECT(report.find("GPU: Apple M2") != std::string::npos);
        SHELL_EXPECT(report.find("OS: macOS 15\n") != std::string::npos);
        SHELL_EXPECT(report.find("\n-- launcher.ini --\n") != std::string::npos);
        SHELL_EXPECT(report.find("\n-- migration.log --\n") != std::string::npos);
        // One copy of the last run: the capture, written with the game's log (the
        // same run), under one heading; then the run before.
        SHELL_EXPECT(
            report.find("\n-- Log: unknown game, last written ") != std::string::npos &&
            report.find(" (local time), skylauncher-game.log --\n[main/INFO]: started\n") != std::string::npos);
        SHELL_EXPECT(report.find("SSARecomp.log --") == std::string::npos);
        SHELL_EXPECT(report.find("\n-- The run before: SSARecomp.prev.log --\n") != std::string::npos);
        {
            // The capture of this launcher, newer than an older launcher's beside it, is the one quoted.
            launcher_report::Sources fresh = sources;
            fresh.logFolder = scratch / "reportcapture";
            WriteBytes(fresh.logFolder / "skylauncher-game.log", "older launcher\n");
            std::filesystem::last_write_time(fresh.logFolder / "skylauncher-game.log",
                std::filesystem::file_time_type::clock::now() - std::chrono::minutes(5));
            WriteBytes(fresh.logFolder / "arkeyan-game.log", "current launcher\n");
            const std::string text = launcher_report::BuildReport(fresh);
            SHELL_EXPECT(
                text.find(" (local time), arkeyan-game.log --\n[main/INFO]: current launcher\n") != std::string::npos &&
                text.find("older launcher") == std::string::npos);
            SHELL_EXPECT(CaptureLog(fresh.logFolder) == fresh.logFolder / "arkeyan-game.log");
            std::filesystem::remove(fresh.logFolder / "arkeyan-game.log");
            SHELL_EXPECT(CaptureLog(fresh.logFolder) == fresh.logFolder / "skylauncher-game.log");
            std::filesystem::remove(fresh.logFolder / "skylauncher-game.log");
            SHELL_EXPECT(CaptureLog(fresh.logFolder) == fresh.logFolder / "arkeyan-game.log");
        }
        SHELL_EXPECT(report.find("\n-- install.log --\n") != std::string::npos);
        SHELL_EXPECT(report.find("\n-- install.prev.log --\n") != std::string::npos);
        SHELL_EXPECT(report.find("\n-- install-logs/compile.txt --\n") != std::string::npos);
        SHELL_EXPECT(
            report.find("previous run") != std::string::npos && report.find("previous install") != std::string::npos);
        {
            // A game from the new kit writes Arkeyan.log; an older SSARecomp.log beside
            // it is not quoted over the newer one.
            launcher_report::Sources current = sources;
            current.runtimeFolder = scratch / "reportnew";
            WriteBytes(current.runtimeFolder / "SSARecomp.log", "[version] SSARecomp 0.7.2, build old\n");
            WriteBytes(current.runtimeFolder / "Arkeyan.log", "[version] ArkeyanRuntime 0.7.3, build new\n");
            WriteBytes(current.runtimeFolder / "Arkeyan.prev.log", "previous new run\n");
            current.versions = launcher_report::ReadVersions("0.7.3", "0.7.3", current.runtimeFolder);
            std::string fresh = launcher_report::BuildReport(current);
            SHELL_EXPECT(fresh.find("Version: ArkeyanRuntime 0.7.3, build new\n") != std::string::npos);
            SHELL_EXPECT(
                fresh.find("SSARecomp.log --") == std::string::npos && fresh.find("build old") == std::string::npos);
            // A capture an hour older than the game's own log is another run: the
            // game's log is the one quoted.
            std::filesystem::last_write_time(current.logFolder / "skylauncher-game.log",
                std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
            fresh = launcher_report::BuildReport(current);
            SHELL_EXPECT(
                fresh.find(", Arkeyan.log --\n") != std::string::npos && fresh.find("started\n") == std::string::npos);
        }
        {
            // The last run, for Copy game log and the report (issue #20): the newest
            // log of any game, or the capture of the same run, which names its game.
            const std::filesystem::path logs = scratch / "lastrun";
            const auto now = std::filesystem::file_time_type::clock::now();
            const std::filesystem::path capture = logs / "skylauncher-game.log",
                                        giants = logs / "Giants" / "Arkeyan.log", ssa = logs / "SSA" / "Arkeyan.log";
            SHELL_EXPECT(NewestGameLog(capture, { { "ssa", ssa } }).file.empty());
            WriteBytes(ssa, "[log] ssa\n");
            WriteBytes(giants, "[log] giants\n");
            WriteBytes(capture, "# runtime disc\n# game giants\n[log] giants\n");
            std::filesystem::last_write_time(ssa, now - std::chrono::hours(2));
            std::filesystem::last_write_time(giants, now - std::chrono::seconds(4));
            std::filesystem::last_write_time(capture, now - std::chrono::hours(1));
            GameLog last = NewestGameLog(capture, { { "ssa", ssa }, { "giants", giants } });
            SHELL_EXPECT(last.file == giants && last.game == "giants");
            std::filesystem::last_write_time(capture, now);
            last = NewestGameLog(capture, { { "ssa", ssa }, { "giants", giants } });
            SHELL_EXPECT(last.file == capture && last.game == "giants");
            const std::string heading = GameLogHeading(last);
            SHELL_EXPECT(heading.starts_with("Giants, last written 20") &&
                         heading.ends_with(" (local time), skylauncher-game.log"));
            // An older launcher's capture names no game: the game log of the same run
            // does.
            WriteBytes(capture, "# runtime disc\n[log] giants\n");
            std::filesystem::last_write_time(capture, now);
            SHELL_EXPECT(NewestGameLog(capture, { { "giants", giants } }).game == "giants");
            std::filesystem::last_write_time(giants, now - std::chrono::hours(3));
            SHELL_EXPECT(NewestGameLog(capture, { { "giants", giants } }).game.empty());
        }
        // Where the game stopped: the last fault block of the log, from this run's
        // log or else the previous run's, quoted once under its own heading; the CPU line comes from the log.
        SHELL_EXPECT(report.find("CPU: Test CPU 3000\n") != std::string::npos);
        SHELL_EXPECT(
            report.find("\nDescription: In the run before this one: Crash: signal 11 segv") != std::string::npos);
        SHELL_EXPECT(report.find("\nFault (signal 11 segv)") == report.rfind("\nFault (signal 11 segv)"));
        SHELL_EXPECT(
            report.find("[crash] guest function: sub_822A95C0, called from sub_8262D690") != std::string::npos);
        SHELL_EXPECT(launcher_report::CrashDetails("no fault here\n").empty());
        SHELL_EXPECT(launcher_report::CrashDetails("Fault (a)\nold\nFault (b)\nnew\n") == "Fault (b)\nnew\n");
        SHELL_EXPECT(
            report.find("alice") == std::string::npos && report.find("Alices-MacBook-Pro") == std::string::npos);
        SHELL_EXPECT(report.find("~") != std::string::npos && report.find("<iso folder>/SSA.iso") != std::string::npos);
        SHELL_EXPECT(launcher_report::FileName().starts_with("ArkeyanLauncher-report-") &&
                     launcher_report::FileName().ends_with(".txt"));
        // The file the Support page and the crash dialog write: the first folder that
        // takes it, else the next.
        {
            std::filesystem::path blocked = scratch / "reportblocked";
            WriteBytes(blocked, "a file where a folder is needed");
            std::filesystem::path desktop = scratch / "reportdesktop";
            std::filesystem::path saved =
                launcher_report::SaveToFirstFolder("text", "r.txt", { blocked / "Desktop", desktop });
            SHELL_EXPECT(saved == desktop / "r.txt" && std::filesystem::exists(saved));
            SHELL_EXPECT(launcher_report::SaveToFirstFolder("text", "r.txt", { blocked / "Desktop" }).empty());
        }
        printf("Report: the three home folders, names in text, computer and ISO "
               "folder redacted; nothing else changed\n");
    }
} // namespace

namespace
{
// Which kit a launcher builds with: what it builds (games=), from which
// release, and the kit next to the launcher against the downloaded ones
// (docs/updates.md, "The kit follows the launcher").
#if defined(_WIN32)
    bool Superuser() { return true; } // folder permissions don't block listing the same way
#else
    bool Superuser() { return geteuid() == 0; }
#endif

    // Folder walks never throw: a missing, plain-file or unreadable folder lists as
    // empty (the start crash of 0.4.1).
    void DirectoryListChecks(const std::filesystem::path& scratch)
    {
        namespace fs = std::filesystem;
        fs::path root = scratch / "dir-list";
        fs::remove_all(root);
        fs::create_directories(root / "a");
        std::ofstream(root / "b.txt") << "x";
        std::error_code error;
        SHELL_EXPECT(ListDirectory(root, error).size() == 2 && !error);
        SHELL_EXPECT(ListDirectory(root / "missing", error).empty());
        SHELL_EXPECT(ListDirectory(root / "b.txt", error).empty());
        fs::create_directories(root / "locked");
        std::ofstream(root / "locked" / "c.txt") << "x";
        fs::permissions(root / "locked", fs::perms::none, error);
        bool threw = false;
        try
        {
            SHELL_EXPECT(ListDirectory(root / "locked", error).empty() || Superuser());
        }
        catch (...)
        {
            threw = true;
        }
        SHELL_EXPECT(!threw);
        fs::permissions(root / "locked", fs::perms::owner_all, error);
        fs::remove_all(root, error);
    }

    // A player upgrading from 0.7.2: launcher.ini as it wrote it, a game its kit
    // built (log SSARecomp.log, work folder ssabuild-work). The new launcher finds
    // that game with the same keys and writes every key back unchanged.
    void UpgradeChecks(const std::filesystem::path& scratch)
    {
        const std::filesystem::path root = scratch / "upgrade", game = root / "SSA";
#if defined(_WIN32)
        const std::filesystem::path runtime = game / "Skylanders Spyro's Adventure.exe";
        WriteBytes(runtime, "old game");
#else
        const std::filesystem::path runtime = game / "Skylanders Spyro's Adventure.app";
        WriteBytes(runtime / "Contents" / "MacOS" / "Skylanders Spyro's Adventure", "old game");
#endif
        WriteBytes(game / "SSARecomp.log", "[version] SSARecomp 0.7.2, build old\n");
        WriteBytes(game / "ssabuild-work" / "ppc" / "ppc_config.h", "kept");
        const std::string ini = "[launcher]\nkit=" + root.string() +
                                "/kit/v0.7.2\nlanguage=fr\n"
                                "[ssa]\niso=/discs/ssa.iso\nvsync=0\n"
                                "[install.abcdef]\nruntime=" +
                                runtime.string() + "\nkit=0.7.2\nversion=1.0\n";
        WriteBytes(root / "launcher.ini", ini);
        LauncherConfig config = LoadLauncherConfig((root / "launcher.ini").string());
        InstalledGame installed = FindInstalledGame(config, "abcdef");
        SHELL_EXPECT(installed.kitVersion == "0.7.2" && installed.gameVersion == "1.0" && !installed.runtime.empty());
        SHELL_EXPECT(config["ssa"]["iso"] == "/discs/ssa.iso" && config["launcher"]["language"] == "fr");
        SHELL_EXPECT(SaveLauncherConfig((root / "launcher.ini").string(), config));
        LauncherConfig again = LoadLauncherConfig((root / "launcher.ini").string());
        SHELL_EXPECT(again == config && again["install.abcdef"]["runtime"] == runtime.string());
        SHELL_EXPECT(runtime_names::ReadLog(game).filename() == "SSARecomp.log");
        SHELL_EXPECT(ReadBytes(game / "ssabuild-work" / "ppc" / "ppc_config.h") == "kept");
    }

    void KitFollowChecks(const std::filesystem::path& scratch)
    {
        std::filesystem::path root = scratch / "kitfollow";
        auto setEnv = [](const char* name, const std::string& value) { TestSetEnv(name, value.c_str()); };
        auto kit = [&](const std::filesystem::path& folder, const std::string& text) {
            WriteBytes(folder / "SSABuild", "x");
            WriteBytes(folder / "SSABuild.exe", "x");
            WriteBytes(folder / "kit.txt", text);
        };
        TestUnsetEnv("ARKEYAN_LAUNCHER_KIT");
        setEnv("ARKEYAN_LAUNCHER_DATA", (root / "data").string());

        // What a kit builds: games= in kit.txt; a kit from before 0.5.0 says nothing
        // and builds Spyro's Adventure only.
        kit(root / "old", "version=0.3.1\nbuild=a\n");
        kit(root / "multi", "version=0.5.0\nbuild=b\ngames=ssa, giants\n");
        std::optional<InstallKit> old = InstallKitIn(root / "old"), multi = InstallKitIn(root / "multi");
        SHELL_EXPECT(old && old->Builds("ssa") && !old->Builds("giants"));
        SHELL_EXPECT(multi && multi->Builds("ssa") && multi->Builds("giants") && !multi->Builds("swapforce"));
        kit(root / "three", "version=0.6.0\nbuild=d\ngames=ssa,giants,swapforce\n");
        std::optional<InstallKit> three = InstallKitIn(root / "three");
        SHELL_EXPECT(three && three->Builds("ssa") && three->Builds("giants") && three->Builds("swapforce") &&
                     !three->Builds("trapteam"));

        kit(root / "four", "version=0.6.0\nbuild=e\ngames=ssa,giants,swapforce,trapteam\n");
        WriteBytes(root / "four" / "Arkeyan-Builder", "x");
        WriteBytes(root / "four" / "Arkeyan-Builder.exe", "x");
        std::optional<InstallKit> four = InstallKitIn(root / "four");
        SHELL_EXPECT(four && four->Builds("trapteam") && four->builder.stem() == "Arkeyan-Builder");

        // From an older release than the launcher: the kit.txt version, or the
        // folder's release tag; the player's own never.
        SHELL_EXPECT(KitOlderThanLauncher(*old, "0.4.0") && !KitOlderThanLauncher(*old, "0.3.1") &&
                     !KitOlderThanLauncher(*multi, "0.4.0"));
        old->tag = "v0.4.0";
        SHELL_EXPECT(!KitOlderThanLauncher(*old, "0.4.0") && KitOlderThanLauncher(*old, "0.4.1"));
        old->chosen = true;
        SHELL_EXPECT(!KitOlderThanLauncher(*old, "9.0.0"));
        kit(root / "none", "build=c\n");
        SHELL_EXPECT(!KitOlderThanLauncher(*InstallKitIn(root / "none"), "9.0.0"));

        // Next to the launcher or downloaded: the kit next to it, unless a downloaded
        // one comes from a newer release.
        setEnv("ARKEYAN_LAUNCHER_BASE_PATH", (root / "base").string());
        kit(root / "base" / "ssa-kit-windows-x64", "version=0.3.1\nbuild=beside\n");
        auto found = FindInstallKit({});
        SHELL_EXPECT(found && found->version == "beside" && found->tag.empty() && !found->chosen);
        kit(DownloadedKitsFolder() / "v0.4.0", "version=0.5.0\nbuild=downloaded\ngames=ssa,giants\n");
        found = FindInstallKit({});
        SHELL_EXPECT(found && found->version == "downloaded" && found->tag == "v0.4.0" && found->Builds("giants"));
        kit(root / "base" / "ssa-kit-windows-x64", "version=0.5.0\nbuild=beside\n");
        found = FindInstallKit({});
        SHELL_EXPECT(found && found->version == "beside");
        // The player's own choice wins over both, and is never called old.
        setEnv("ARKEYAN_LAUNCHER_KIT", (root / "old").string());
        found = FindInstallKit({});
        SHELL_EXPECT(found && found->chosen && found->version == "a" && !KitOlderThanLauncher(*found, "9.0.0"));
        TestUnsetEnv("ARKEYAN_LAUNCHER_KIT");
        TestUnsetEnv("ARKEYAN_LAUNCHER_BASE_PATH");
        TestUnsetEnv("ARKEYAN_LAUNCHER_DATA");
        printf("Kit: games=, the release it comes from, next to the launcher against "
               "downloaded, the player's own\n");
    }
} // namespace

// The kit of a fake release for ArkeyanLauncherTest's launcher checks
// (tests/launcher_test.cpp): `kitFolder`'s files in a zip, as the kit asset of
// a release for each of `tags`, the last one the latest; `<tag>.json` is the
// release of that tag, as the launcher asks for its own; `gamesLine` (when not
// empty) is the release's hidden games line, "ssa=0.9.0 giants=0.8.1". `folder`
// is what ARKEYAN_LAUNCHER_UPDATE_URL points into. Where `zip` exists the Unix
// modes are kept (so the kit's SSABuild runs once unpacked).
void MakeKitRelease(const std::filesystem::path& folder, const std::vector<std::string>& tags,
    const std::filesystem::path& kitFolder, const std::string& gamesLine)
{
    std::filesystem::create_directories(folder);
    std::filesystem::path zip = folder / KitAssetName();
    std::filesystem::remove(zip);
    std::filesystem::remove_all(folder / "ssa-kit");
    std::filesystem::copy(kitFolder, folder / "ssa-kit", std::filesystem::copy_options::recursive);
    bool zipped = false;
#if !defined(_WIN32)
    zipped = std::system(("cd '" + folder.string() + "' && zip -qr '" + KitAssetName() + "' ssa-kit").c_str()) == 0;
#endif
    if (!zipped)
    {
        mz_zip_archive archive{};
        mz_zip_writer_init_file(&archive, zip.string().c_str(), 0);
        for (const auto& entry : std::filesystem::directory_iterator(kitFolder))
            if (entry.is_regular_file())
                mz_zip_writer_add_file(&archive, ("ssa-kit/" + entry.path().filename().string()).c_str(),
                    entry.path().string().c_str(), nullptr, 0, 6);
        mz_zip_writer_finalize_archive(&archive);
        mz_zip_writer_end(&archive);
    }
    std::filesystem::remove_all(folder / "ssa-kit");
    std::string bytes = ReadBytes(zip);
    for (const std::string& tag : tags)
    {
        std::map<std::string, std::string> assets{ { KitAssetName(), bytes } };
        MakeRelease(folder, tag, assets, {}, true,
            "What\xE2\x80\x99s new\n- a thing" +
                (gamesLine.empty() ? std::string() : "\n\n<!-- games: " + gamesLine + " -->"));
        std::filesystem::copy_file(
            folder / "latest.json", folder / (tag + ".json"), std::filesystem::copy_options::overwrite_existing);
    }
}

int PortalTextChecks(); // tests/portal_text_test.cpp

int ShellChecks(const std::filesystem::path& scratch)
{
    g_shellFailures += PortalTextChecks();
    {
        TestSetEnv("FAKE_ARKEYAN_BUILDER_CLOSE_OUTPUT", "1");
        GameInstaller installer;
        SHELL_EXPECT(
            installer.Start(InstallKitIn(LAUNCHER_FAKE_KIT), "synthetic.iso", scratch / "closed-output-install"));
        SDL_Delay(100);
        const uint64_t started = SDL_GetTicks();
        installer.Cancel();
        while (installer.Running())
            SDL_Delay(10);
        SHELL_EXPECT(
            SDL_GetTicks() - started < 4500 && installer.Snapshot().state == InstallProgress::State::Cancelled);
        TestUnsetEnv("FAKE_ARKEYAN_BUILDER_CLOSE_OUTPUT");
    }
    GpuCheckChecks();
    PortalDriverChecks();
    ChecklistChecks(scratch);
    GameRunChecks(scratch);
    GameSessionChecks(scratch);
    GameControlChecks(scratch);
    UpdaterChecks(scratch);
    DirectoryListChecks(scratch);
    KitFollowChecks(scratch);
    UpgradeChecks(scratch);
    SaveBackupChecks(scratch);
    ReportChecks(scratch);
    return g_shellFailures;
}
