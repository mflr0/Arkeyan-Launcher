#pragma once

#include "launcher/problem_report.h"
#include "launcher/shortcut.h"
#include "launcher/single_instance.h"
#include "launcher/ui/launcher_app.h"
#include "shared/collection/datadir.h"
#include "shared/env.h"
#include <imgui_internal.h>
#include <thread>
#if !defined(_WIN32)
#include <sys/resource.h>
#include <csignal>
#endif

namespace launcher_ui
{
    // Each UI case runs in its own process, including its ImGui context and scratch environment.
    struct ReviewChecks
    {
        static int Run(const std::filesystem::path& root, const std::string& mode)
        {
            namespace fs = std::filesystem;
            int failures = 0;
            auto expect = [&](bool ok, const char* what) {
                if (!ok)
                {
                    fprintf(stderr, "FAIL review %s: %s\n", mode.c_str(), what);
                    ++failures;
                }
            };
            // Every spelling: one inherited from the parent under another name would win (shared/env.h).
            auto set = [&](const char* name, const fs::path& value) {
                for (const std::string& each : arkeyanenv::AllNames(name))
                    if (!each.empty())
                        TestSetEnv(each.c_str(), datadir::Text(value).c_str());
            };
            fs::create_directories(root);
            for (const char* name : { "HOME", "CFFIXED_USER_HOME", "USERPROFILE" })
                set(name, root / "home");
            set("ARKEYAN_DATA", root / "data");
            set("ARKEYAN_LAUNCHER_DATA", root / "data");
            set("ARKEYAN_LAUNCHER_INI", root / "data" / "launcher.ini");
            set("ARKEYAN_SETTINGS", root / "data" / "settings.ini");
            set("ARKEYAN_COLLECTION", root / "collection");
            set("ARKEYAN_SAVE_DIR", root / "data" / "SSA" / "saves");
            set("ARKEYAN_LAUNCHER_DESKTOP", root / "desktop");
            TestSetEnv("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
            TestSetEnv("SDL_VIDEO_DRIVER", "offscreen");
            TestSetEnv("SDL_AUDIO_DRIVER", "dummy");
            LauncherConfig config;
            config["launcher"]["language"] = "en";
            App app(*FindGame("ssa"), LauncherConfigPath(), config);
            if (mode == "pad-shortcuts")
            {
                fs::create_directories(root / "data");
                const auto pads = ToyboxPads();
                auto begin = [&](size_t row) {
                    app.m_toyboxPadCapturing = &pads[row];
                    app.m_toyboxPadFirst = -1;
                    app.m_toyboxPadTriggers = {};
                };
                auto press = [&](SDL_GamepadButton button) {
                    SDL_Event event{};
                    event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                    event.gbutton.button = button;
                    expect(app.CaptureToyboxPad(event), "capture consumes the physical button");
                };
                begin(0);
                press(SDL_GAMEPAD_BUTTON_SOUTH);
                expect(app.m_config["input"]["pad_wheel"] == "a" && app.m_toyboxPadCapturing == nullptr,
                    "one button finishes the wheel capture");
                begin(1);
                press(SDL_GAMEPAD_BUTTON_BACK);
                expect(app.m_toyboxPadCapturing != nullptr && app.m_toyboxPadFirst == 9,
                    "the first button waits for the second");
                press(SDL_GAMEPAD_BUTTON_BACK);
                expect(app.m_config["input"]["pad_toybox"] == "back" && app.m_toyboxPadCapturing == nullptr,
                    "the same button twice is used alone");
                begin(1);
                press(SDL_GAMEPAD_BUTTON_GUIDE);
                press(SDL_GAMEPAD_BUTTON_GUIDE);
                expect(app.m_config["input"]["pad_toybox"] == "home", "Home can be used alone");
                begin(1);
                press(SDL_GAMEPAD_BUTTON_BACK);
                press(SDL_GAMEPAD_BUTTON_NORTH);
                expect(app.m_config["input"]["pad_toybox"] == "back+y", "buttons are stored in capture order");
                begin(2);
                press(SDL_GAMEPAD_BUTTON_EAST);
                SDL_Event escape{};
                escape.type = SDL_EVENT_KEY_DOWN;
                escape.key.key = SDLK_ESCAPE;
                expect(app.CaptureToyboxPad(escape) && app.m_toyboxPadCapturing == nullptr &&
                           app.m_config["input"].count("pad_menu") == 0,
                    "Escape cancels a partial chord without writing it");
                begin(2);
                SDL_Event trigger{};
                trigger.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
                trigger.gaxis.axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
                trigger.gaxis.value = 24000;
                app.CaptureToyboxPad(trigger);
                app.CaptureToyboxPad(trigger);
                expect(app.m_toyboxPadCapturing != nullptr && app.m_toyboxPadFirst == 6,
                    "holding a trigger does not supply a second button");
                trigger.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                app.CaptureToyboxPad(trigger);
                expect(app.m_config["input"]["pad_menu"] == "lt+rt", "both triggers can be captured");
                begin(0);
                SDL_Event lost{};
                lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                app.CaptureToyboxPad(lost);
                expect(app.m_toyboxPadCapturing == nullptr && app.m_config["input"]["pad_wheel"] == "a",
                    "losing focus cancels without changing the binding");
                begin(4);
                press(SDL_GAMEPAD_BUTTON_BACK);
                expect(app.m_toyboxPadCapturing != nullptr, "Clear the figures takes two buttons");
                press(SDL_GAMEPAD_BUTTON_EAST);
                expect(app.m_config["input"]["pad_toybox_clear"] == "back+b" && app.m_toyboxPadCapturing == nullptr,
                    "Clear the figures stores its two buttons");
                expect(LoadLauncherConfig(LauncherConfigPath())["input"]["pad_menu"] == "lt+rt",
                    "the capture saves the settings file");
                return failures == 0 ? 0 : 1;
            }
            if (mode == "recomplauncher")
            {
                // PLAY in RecompLauncher never shows this window: why a game didn't start, or that it crashed, is the
                // exit code.
                TestSetEnv("RECOMPLAUNCHER", "1");
                fs::create_directories(root / "data");
                LauncherOptions play;
                play.openGame = play.play = play.startGames = true;
                auto unseen = [](App& each) { return (SDL_GetWindowFlags(each.m_window) & SDL_WINDOW_HIDDEN) != 0; };
                auto refused = [&](const std::string& iso, int code, const char* what) {
                    config["ssa"]["iso"] = iso;
                    App each(*FindGame("ssa"), LauncherConfigPath(), config, play);
                    // A window that stays is a failure, not a check that never ends.
                    const SDL_TimerID limit = SDL_AddTimer(
                        20000,
                        [](void*, SDL_TimerID, Uint32) -> Uint32 {
                            SDL_Event quit{};
                            quit.type = SDL_EVENT_QUIT;
                            SDL_PushEvent(&quit);
                            return 0;
                        },
                        nullptr);
                    each.Run();
                    SDL_RemoveTimer(limit);
                    expect(unseen(each), "no window when the game can't start");
                    expect(PlayExitCode() == code, what);
                };
                refused("", playexit::NotSetUp, "a game never set up");
                refused(datadir::Text(root / "gone.iso"), playexit::Files, "a file that is gone");
                std::ofstream(root / "junk.iso") << "not a disc";
                refused(datadir::Text(root / "junk.iso"), playexit::Files, "a file that is not the game");

                // What its page sets reaches the game, and the game's own settings stay as they are.
                {
                    LauncherConfig own;
                    own["ssa"] = { { "language", "de" }, { "disc_text_languages", "en,fr,de" } };
                    own["ssa.video"] = { { "resolution_scale", "1" }, { "fps_limit", "30" } };
                    own["racing"]["language"] = "de";
                    const std::string ini = datadir::Text(root / "choices.ini");
                    auto passed = [&](const char* id, const GameLaunch& launch) {
                        std::string text = id;
                        for (const std::string& argument : launch.arguments)
                            text += " " + argument;
                        for (const auto& [name, value] : launch.variables)
                            if (name == "ARKEYAN_LANGUAGE")
                                text += " " + value;
                        return text;
                    };
                    auto start = [&](const char* id) {
                        return passed(id, PrepareGameLaunch(*FindGame(id), own, ini, datadir::Text(SelfExecutable())));
                    };
                    expect(start("ssa") == "ssa de", "nothing set: the game's own");
                    const LauncherConfig before = LoadLauncherConfig(ini);
                    const char* argv[] = { "launcher", "--scale=3", "--fps-limit=60", "--vsync=0", "--language=fr" };
                    SetRunChoices(ParseLauncherArguments(5, argv).run);
                    expect(start("ssa") == "ssa --scale=3 --fps-limit=60 --vsync=0 fr", "the page's choices");
                    expect(start("racing") == "racing fr", "Racing on Wii takes the language alone");
                    expect(LoadLauncherConfig(ini) == before, "the settings file is unchanged");
                    SetRunChoices({});
                }

                // The test binary stands in for the game: it is started with the disc's path, "--fake-game", and crashes.
                fs::current_path(root);
                std::ofstream("--fake-game") << "disc";
                set("ARKEYAN_LAUNCHER_RUNTIME", SelfExecutable());
                TestSetEnv("ARKEYAN_FAKE_GAME_MODE", "crash");
                TestSetEnv("ARKEYAN_FAKE_GAME_SAVES", datadir::Text(root / "fake-saves").c_str());
                auto crashed = [&](App& each) {
                    expect(each.Init(), "the window opens");
                    each.m_s->disc = DiscState::Ready;
                    each.m_s->discPath = "--fake-game";
                    each.m_s->ownRuntime = datadir::Text(SelfExecutable());
                    each.AutoPlay();
                    expect(!each.m_session.Running().empty(), "the game starts");
                    for (const uint64_t start = SDL_GetTicks();
                        !each.m_session.Running().empty() && SDL_GetTicks() - start < 20000; SDL_Delay(10))
                        each.PollGame();
                };
                {
                    App each(*FindGame("ssa"), LauncherConfigPath(), config, play);
                    crashed(each);
                    expect(unseen(each) && !each.m_running && !each.m_gameStopped, "no dialog after a crash");
                    expect(PlayExitCode() == playexit::Other, "a crash's exit code");
                }
                {
                    // "Play online" in the game's menu is set up in this window.
                    App each(*FindGame("ssa"), LauncherConfigPath(), config, play);
                    const fs::path saves = FoldersOf("ssa").saves;
                    fs::create_directories(saves);
                    std::ofstream(saves / "open-online.txt") << "ssa\n";
                    crashed(each);
                    expect(!unseen(each) && each.m_running, "the window opens for online play");
                }
                {
                    // A second start: another game does not show the window, Arkeyan Launcher itself does.
                    App each(*FindGame("ssa"), LauncherConfigPath(), config, play);
                    expect(each.Init(), "the window opens");
                    each.m_requests = true;
                    auto ask = [&](single_instance::Request::Kind kind) {
                        expect(single_instance::SendRequest(datadir::Root(), { kind, "giants" }), "a request is left");
                        each.m_requestAt = 0;
                        SDL_Delay(210);
                        each.PollRequests();
                    };
                    ask(single_instance::Request::Kind::Play);
                    expect(unseen(each) && each.m_s->game.id == std::string_view("ssa"), "one game at a time, unseen");
                    // Quitting waits for a disc being read: on a slow drive the game would still seem to run.
                    each.m_discQueue = { "giants" };
                    each.CheckQueuedDiscs();
                    expect(each.m_discQueue.size() == 1, "unseen, the other games' discs are left alone");
                    ask(single_instance::Request::Kind::Focus);
                    expect(!unseen(each), "Arkeyan Launcher asked for is shown");
                    each.CheckQueuedDiscs();
                    expect(each.m_discQueue.empty(), "shown, it checks them");
                }
                return failures == 0 ? 0 : 1;
            }
            if (mode == "portal-toys-page")
            {
                // A wireless portal's battery: the toys helper keeps the portal active, so it runs only while a page
                // that shows its toys is open and, on a game's page, used; or until a save it was sent ends.
                TestSetEnv("ARKEYAN_PORTAL", "fake-real");
                TestSetEnv("ARKEYAN_FAKE_PORTAL_TOYS", "1");
                uint64_t now = SDL_GetTicks() + 10000;
                app.m_page = Page::Settings;
                app.UpdatePortalToys(now);
                expect(!app.m_portalToys.Running(), "no toys helper on a page without its toys");
                app.m_page = Page::Collection;
                app.UpdatePortalToys(now);
                expect(app.m_portalToys.Running(), "the toys helper runs on the Collection page");
                app.m_s->collection->m_toyWrites.push_back({ 2 });
                app.m_page = Page::Settings;
                app.UpdatePortalToys(now);
                expect(app.m_portalToys.Running(), "a save to a toy finishes after the page is left");
                app.m_s->collection->m_toyWrites.clear();
                app.UpdatePortalToys(now);
                expect(!app.m_portalToys.Running(), "the toys helper stops once the save ended");

                app.m_page = Page::Play;
                app.m_portalToysUsedMs = now;
                app.UpdatePortalToys(now + 999);
                expect(!app.m_portalToys.Running(), "a portal just let go has a second to rest");
                app.UpdatePortalToys(now += 1000);
                expect(app.m_portalToys.Running(), "the toys helper runs on a game's page");
                for (int i = 0; i < 300 && app.m_portalToys.Current().toys.empty(); i++)
                    SDL_Delay(10);
                app.m_portalToysGaveUp = true; // the fake never says it answered: no restart here
                app.UpdatePortalToys(now += 60000);
                expect(app.m_portalToys.Current().toys.size() == 1 && app.m_portalToysUsedMs == now,
                    "a toy put on the portal counts as use");
                app.UpdatePortalToys(now + 119999);
                expect(app.m_portalToys.Running(), "it stays while the page is used");
                app.UpdatePortalToys(now += 120000);
                expect(!app.m_portalToys.Running(), "it rests once nobody touched the launcher for two minutes");
                SDL_Event pressed{};
                pressed.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN; // ImGui needs a window for the mouse and the keys
                app.m_portalToysUsedMs = 0;
                ImGui::CreateContext();
                app.HandleEvent(pressed);
                ImGui::DestroyContext();
                expect(app.m_portalToysUsedMs != 0, "a press counts as use");
                app.m_portalToysUsedMs = now;
                app.UpdatePortalToys(now += 1000);
                expect(app.m_portalToys.Running(), "it starts again when the launcher is touched");

                // A helper that ends by itself: three more tries, a second apart, then none until the page is opened again.
                app.m_page = Page::Settings;
                app.UpdatePortalToys(now);
                TestUnsetEnv("ARKEYAN_FAKE_PORTAL_TOYS");
                app.m_page = Page::Collection;
                int starts = 0;
                for (int i = 0; i < 8; i++)
                {
                    app.UpdatePortalToys(now += 1000);
                    if (!app.m_portalToys.Running())
                        continue;
                    starts++;
                    for (int j = 0; j < 300 && !app.m_portalToys.Current().failed; j++)
                        SDL_Delay(10);
                    app.UpdatePortalToys(now);
                    if (app.m_portalToysGaveUp)
                        break;
                }
                expect(starts == 1 + portaltoys::MaxRestarts && app.m_portalToysGaveUp && !app.m_portalToys.Running(),
                    "a helper that ends is started again three times");
                app.m_page = Page::Settings;
                app.UpdatePortalToys(now += 1000);
                TestSetEnv("ARKEYAN_FAKE_PORTAL_TOYS", "1");
                app.m_page = Page::Collection;
                app.UpdatePortalToys(now += 1000);
                expect(app.m_portalToys.Running() && !app.m_portalToysGaveUp, "opening the page again tries again");
                app.m_portalToys.Stop();
                TestUnsetEnv("ARKEYAN_PORTAL");
                TestUnsetEnv("ARKEYAN_FAKE_PORTAL_TOYS");
                return failures == 0 ? 0 : 1;
            }
            if (mode == "paths")
            {
                const fs::path word = fs::path(u8"donn\u00e9es-\u30c7\u30fc\u30bf");
                const std::string original = collection::Create(14);
                expect(!original.empty(), "synthetic figure created");
                const fs::path figure = datadir::FromText(collection::Folder()) / fs::path(u8"\u30c7\u30fc\u30bf.sky");
                fs::rename(datadir::FromText(original), figure);
                CollectionModel model;
                model.gameId = "ssa";
                model.Load();
                expect(model.Find(datadir::Text(figure)) != nullptr, "collection signatures accept Unicode file names");
                const fs::path folder = root / word / "game";
                fs::create_directories(folder);
                std::ofstream(folder / "runtime.exe") << "stand-in";
                std::ofstream(folder / word) << "stand-in";
                config["install.synthetic"]["runtime"] = datadir::Text(folder / "runtime.exe");
                expect(UninstallGame({ folder, folder / "saves" }, config).ok, "Unicode game folder removed");
                expect(config.count("install.synthetic") == 0, "Unicode install record forgotten");
                uninstall::LauncherRemoval removal;
                removal.ok = true;
                removal.paths = { root / word / "a'b.exe" };
                const std::string script = uninstall::WindowsScript(removal, 1);
                expect(script.find(datadir::Text(root / word)) != std::string::npos,
                    "PowerShell receives UTF-8 path text");
                return failures == 0 ? 0 : 1;
            }
            if (mode == "data")
            {
                const fs::path game = root / "data" / "SSA", runtime = game / "runtime";
                fs::create_directories(game);
                std::ofstream(runtime) << "stand-in";
                const auto launch =
                    PrepareGameLaunch(*FindGame("ssa"), config, datadir::Text(game), datadir::Text(runtime));
                expect(launch.runtime.empty() && !launch.error.empty(),
                    "unwritable settings prevent starting with stale game settings");
                const auto result = DeleteGameData({ game, game });
                expect(!result.ok && fs::exists(runtime),
                    "a saves override naming the game folder cannot delete the game");
                fs::create_directories(root / "concurrent");
                const std::string file = datadir::Text(root / "concurrent" / "launcher.ini");
                std::atomic<int> refused{ 0 };
                std::vector<std::thread> writers;
                for (int writer = 0; writer < 4; ++writer)
                    writers.emplace_back([&, writer] {
                        LauncherConfig value;
                        value["launcher"]["payload"] = std::string(4096, char('a' + writer));
                        for (int write = 0; write < 10; ++write)
                            if (!SaveLauncherConfig(file, value))
                                ++refused;
                    });
                for (auto& writer : writers)
                    writer.join();
                const auto saved = LoadLauncherConfig(file);
                const std::string payload = SettingGet(saved, "launcher", "payload");
                expect(refused == 0 && payload.size() == 4096 &&
                           std::all_of(payload.begin(), payload.end(), [&](char c) { return c == payload.front(); }),
                    "concurrent settings writes each produce a complete file");
                return failures == 0 ? 0 : 1;
            }
            if (mode == "migration")
            {
                const std::string figure = collection::Create(14);
                config["portal"]["place"] = figure;
                const fs::path session = datadir::FromText(SessionFile(*collection::Catalogue::Get().FindGame("ssa")));
                fs::create_directories(session);
                std::ofstream(session / "keep") << "keep";
                app.m_s->collection->Open();
                expect(config["portal"]["place"] == figure && config["collection"]["moved"] != "1",
                    "failed migration retains the old portal settings for retry");
                return failures == 0 ? 0 : 1;
            }
            if (mode == "catalogue")
            {
                const fs::path file = datadir::FromText(collection::Folder()) / "catalogue.json";
                fs::create_directories(file.parent_path());
                const std::string damaged = "{\"format\":1,\"toys\":[";
                std::ofstream(file) << damaged;
                expect(!NameUnknownToy(3502, "Synthetic toy", collection::Category::Core, "ssa"),
                    "damaged catalogue refuses a rewrite");
                {
                    std::ifstream in(file);
                    expect(std::string(std::istreambuf_iterator<char>(in), {}) == damaged,
                        "damaged catalogue stays available for recovery");
                }
                fs::remove(file);
#if !defined(_WIN32)
                const std::string previous = "{\"format\":1,\"toys\":[]}";
                std::ofstream(file) << previous;
                rlimit limit{};
                expect(getrlimit(RLIMIT_FSIZE, &limit) == 0, "file-size limit read");
                const rlimit previousLimit = limit;
                limit.rlim_cur = 128;
                expect(setrlimit(RLIMIT_FSIZE, &limit) == 0, "write failure enabled");
                std::signal(SIGXFSZ, SIG_IGN);
                const bool saved = NameUnknownToy(3502, std::string(1024, 'x'), collection::Category::Core, "ssa");
                std::ifstream in(file);
                const std::string current(std::istreambuf_iterator<char>(in), {});
                setrlimit(RLIMIT_FSIZE, &previousLimit);
                expect(!saved, "failed catalogue write is reported");
                expect(current == previous, "failed catalogue rewrite preserves the previous names");
#else
                printf("SKIP catalogue short-write injection: requires a file-size limit\n");
#endif
                return failures == 0 ? 0 : 1;
            }
            if (mode == "uninstall")
            {
                fs::create_directories(root / "data" / "SSA");
                std::ofstream(root / "data" / "SSA" / "runtime") << "stand-in";
                app.OpenUninstall();
                savebackup::SetGameRunning(true, savebackup::Root("ssa"));
                app.RunUninstallEverything();
                expect(fs::exists(root / "data" / "SSA" / "runtime"), "a game started after the plan: nothing removed");
                expect(!app.m_uninstalled, "the running game refuses uninstall");
                savebackup::SetGameRunning(false, savebackup::Root("ssa"));
                return failures == 0 ? 0 : 1;
            }
            expect(app.Init(), "offscreen window initialized");
            if (failures != 0)
                return 1;
            i18n::SetLanguage("en");
            if (mode == "notes")
            {
                std::ofstream(root / "release.json")
                    << "{\"tag_name\":\"v99.0.0\",\"body\":\"#\\n###\\n# Title\",\"assets\":[]}";
                TestSetEnv("ARKEYAN_LAUNCHER_UPDATE_URL", TestFileUrl(root / "release.json").c_str());
                app.m_updates.Check({});
                while (app.m_updates.Busy())
                    SDL_Delay(5);
                expect(app.m_updates.Snapshot().checked, "local release read");
                app.m_whatsNewOpen = true;
                try
                {
                    app.Frame();
                    app.Frame();
                }
                catch (const std::out_of_range&)
                {
                    expect(false, "empty Markdown headings render without an exception");
                }
                return failures == 0 ? 0 : 1;
            }
            CollectionPage& page = *app.m_s->collection;
            app.m_page = Page::Collection;
            page.Open();
            std::vector<uint32_t> items;
            auto item = [&](const char* label) {
                for (uint32_t id : items)
                    if (ui::Ctx().testNavigationLabels[id] == label)
                        return id;
                return uint32_t(0);
            };
            ui::Ctx().testNavigationItems = &items;
            if (mode == "backups")
            {
                const std::string first = collection::Create(14), second = collection::Create(16);
                expect(!first.empty() && !second.empty(), "synthetic figures created");
                const std::string backup = collection::Backup(first);
                expect(!backup.empty(), "synthetic backup created");
                page.Reload();
                page.m_overlay = CollectionPage::Overlay::Manage;
                page.m_manageTab = 1;
                page.m_backupsOf = first;
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t restore = item("Restore");
                expect(restore != 0, "restore button submitted");
                if (restore != 0)
                {
                    ui::Ctx().testHeld = restore;
                    bool done = false;
                    ui::Ctx().hold = HoldConfirm{};
                    ui::Ctx().hold.Update(restore, true, true, SDL_GetTicks() + 1, done);
                    SDL_Delay(HoldConfirm::HoldMs + 5);
                    app.Frame(); // Restore reloads the collection while this list is being drawn.
                    expect(page.m_model.Find(first) != nullptr && page.m_model.Find(second) != nullptr,
                        "both figures remain after restore");
                }
            }
            else if (mode == "pictures")
            {
                // The pictures are read on the loader's thread (picture_loader.h): the page draws nothing in a picture's
                // place until it is ready, and a card already drawn never looks its picture up again.
                const fs::path portraits = root / "portraits";
                fs::create_directories(portraits);
                set("ARKEYAN_PORTRAITS", portraits);
                const collection::Toy* eruptor = collection::Catalogue::Get().Find(9);
                expect(eruptor != nullptr, "catalogue toy");
                if (eruptor == nullptr)
                    return 1;
                collection::Image square{ 4, 4, std::vector<uint32_t>(16, 0xFF336699u) };
                expect(collection::SavePng(square, datadir::Text(portraits / "eruptor.png")), "synthetic portrait");
                const size_t decoded = app.m_pictures.Decoded();
                const auto kind = collection::VariantKind::Base;
                const FigureIconTexture& asked = page.Icon(eruptor, kind, false, 0);
                expect(asked.pending && asked.texture == nullptr, "a picture is not read on the UI thread");
                std::thread::id worker;
                app.m_pictures.Request("check", [&] {
                    worker = std::this_thread::get_id();
                    return DecodedPicture{};
                });
                app.FinishPictures();
                expect(worker != std::thread::id() && worker != std::this_thread::get_id(),
                    "pictures are decoded on the loader's thread");
                const FigureIconTexture& ready = page.Icon(eruptor, kind, false, 0);
                expect(!ready.pending && ready.texture != nullptr && !ready.generated && ready.width == 4,
                    "the loader's picture becomes the card's texture");
                const size_t listed = collection::PictureFolderListings();
                bool same = true;
                for (int i = 0; i < 50; i++)
                    same = same && page.Icon(eruptor, kind, false, 0).texture == ready.texture;
                expect(same && app.m_pictures.Decoded() == decoded + 2 && !app.m_pictures.Pending() &&
                           collection::PictureFolderListings() == listed,
                    "a card already drawn neither reads nor looks up its picture again");
                page.ClearIcons(); // the disc's pictures arrived
                expect(page.Icon(eruptor, kind, false, 0).pending, "cleared pictures are read again");
                app.FinishPictures();
                expect(page.Icon(eruptor, kind, false, 0).texture != nullptr, "and come back");
                // A figure without a disc picture: its drawn icon, also from the loader.
                const collection::Toy* other = collection::Catalogue::Get().Find(14);
                expect(other != nullptr && page.Icon(other, kind, false, 0).pending, "drawn icons are queued too");
                app.FinishPictures();
                expect(
                    other != nullptr && page.Icon(other, kind, false, 0).generated, "a drawn icon without a picture");
                expect(FadeIn(0) == 1 && FadeIn(SDL_GetTicks()) < 0.1f && FadeIn(SDL_GetTicks() - 1000) == 1,
                    "pictures fade in once");
                // A logo cut to its opaque part and shrunk, off the UI thread (DecodeArt).
                collection::Image logo{ 8, 4, std::vector<uint32_t>(32, 0) };
                for (int y = 1; y < 3; y++)
                    for (int x = 2; x < 6; x++)
                        logo.rgba[size_t(y) * 8 + x] = 0xFF0000FFu;
                expect(collection::SavePng(logo, datadir::Text(root / "logo.png")), "synthetic logo");
                const DecodedPicture art = DecodeArt(datadir::Text(root / "logo.png"), true, 2);
                expect(
                    art.width == 2 && art.height == 1 && art.aspect == 2 && art.rgba.size() == 8 && art.rgba[3] == 255,
                    "art decoded, cropped and shrunk without a renderer");
                // The collection read again on a thread when its folder changes.
                const std::string made = collection::Create(16);
                const uint64_t later = SDL_GetTicks() + 1'000'000;
                expect(!page.m_model.PollInBackground(later) && page.m_model.Find(made) == nullptr,
                    "the reading starts on its own thread");
                page.m_model.WaitForReload();
                expect(page.m_model.PollInBackground(later) && page.m_model.Find(made) != nullptr,
                    "the new figure is swapped in");
                const std::string another = collection::Create(14);
                expect(!page.m_model.PollInBackground(later + 2000), "another reading starts");
                page.m_model.Load(); // the page reloaded meanwhile (a seat set, a figure deleted)
                page.m_model.WaitForReload();
                expect(!page.m_model.PollInBackground(later + 2000) && page.m_model.Find(another) != nullptr,
                    "a reading older than the last load is dropped");
            }
            else if (mode == "shelf-refresh")
            {
                // Another game's page added figures. The game page's portal card polls this page's model outside
                // Draw; the shelf must still show what that poll read, and a seat set later must not hide new ones.
                auto listed = [&](const std::string& path) {
                    const collection::Figure* figure = page.m_model.Find(path);
                    for (const collection::Figure& shown : page.m_list)
                        if (figure != nullptr && shown.path == figure->path)
                            return true;
                    return false;
                };
                page.m_allGames = true;
                page.Rebuild();
                const std::string made = collection::Create(16);
                const uint64_t later = SDL_GetTicks() + 1'000'000;
                page.m_model.PollInBackground(later);
                page.m_model.WaitForReload();
                expect(page.m_model.PollInBackground(later) && page.m_model.Find(made) != nullptr,
                    "the portal card's poll reads the new figure");
                app.Frame();
                expect(listed(made), "the shelf shows a figure read by the portal card's poll");
                const std::string another = collection::Create(14);
                expect(page.m_model.SetSeat(0, made), "seat set");
                page.m_model.PollInBackground(later + 2000);
                page.m_model.WaitForReload();
                expect(page.m_model.PollInBackground(later + 2000) && page.m_model.Find(another) != nullptr,
                    "a seat set keeps a figure added meanwhile for the next poll");
                app.Frame();
                expect(listed(another), "and the shelf shows it");
            }
            else if (mode == "sheet")
            {
                const auto swapper = collection::CreateSwapper(2003, 1003);
                expect(!swapper.top.empty() && !swapper.bottom.empty(), "synthetic swapper created");
                page.Reload();
                page.OpenFigure(swapper.top);
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t favorite = item("Add to favorites");
                expect(favorite != 0, "favorite button submitted");
                ImGui::ActivateItemByID(favorite);
                app.Frame(); // The rest of the sheet still draws this swapper's bottom after the reload.
                const auto* figure = page.m_model.Find(swapper.top);
                expect(figure != nullptr && figure->favourite, "favorite action completed");
                // Swap halves opens the carousel; Original bottom puts the top's own bottom back.
                items.clear();
                app.Frame();
                const uint32_t swapHalves = item("Swap halves");
                expect(swapHalves != 0, "Swap halves button submitted");
                ImGui::ActivateItemByID(swapHalves);
                app.Frame();
                expect(page.m_swap.open, "the carousel opens");
                page.m_swap.pick[1] = { {}, 1005, 0 };
                items.clear();
                app.Frame();
                const uint32_t original = item("Original bottom");
                expect(original != 0, "Original bottom button submitted");
                ImGui::ActivateItemByID(original);
                app.Frame();
                expect(page.m_swap.pick[1].path == swapper.bottom, "Original bottom picks the swapper's own bottom");
            }
            else if (mode == "drag")
            {
                // A dragged figure greys the seats PutOn would refuse, with the same words as its toast; a seat's figure
                // moves to an empty seat, and two players change places once the question is answered.
                const std::string gill = collection::Create(14), spyro = collection::Create(16),
                                  anvil = collection::Create(200);
                expect(!gill.empty() && !spyro.empty() && !anvil.empty(), "synthetic figures created");
                page.Reload();
                const collection::Game* game = page.m_model.Game();
                expect(game != nullptr && game->seats.size() == 4, "the game's seats");
                if (game == nullptr)
                    return 1;
                for (const std::string& path : { gill, anvil })
                    for (size_t seat = 0; seat < game->seats.size(); seat++)
                    {
                        const collection::Figure* figure = page.m_model.Find(path);
                        expect(figure != nullptr, "figure found");
                        if (figure == nullptr)
                            continue;
                        const std::string refused = page.Refusal(seat, *figure);
                        app.m_toasts.Clear();
                        page.PutOn(seat, path);
                        const auto& toasts = app.m_toasts.Items();
                        const bool seated = page.m_model.SeatOf(path) == int(seat);
                        expect(refused.empty() ? seated : !seated && !toasts.empty() && toasts.back().text == refused,
                            "the grey and the toast agree");
                        if (seated)
                            page.TakeOff(seat);
                    }
                const collection::Figure* magic = page.m_model.Find(anvil);
                expect(magic != nullptr && page.Refusal(0, *magic).find("doesn't go on Player 1") != std::string::npos,
                    "an item is refused by a player's seat");
                page.PutOn(0, gill);
                page.MoveSeat(0, 1);
                expect(
                    page.m_model.seats[0].empty() && page.m_model.seats[1] == gill, "a figure moves to an empty seat");
                page.PutOn(0, spyro);
                page.MoveSeat(1, 0);
                expect(page.m_model.seats[0] == spyro && page.m_model.seats[1] == gill && page.m_swapFrom == 1 &&
                           page.m_swapTo == 0,
                    "a player onto a taken player seat asks first");
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t swap = item("Swap");
                expect(swap != 0, "the question is asked");
                if (swap != 0)
                {
                    ImGui::ActivateItemByID(swap);
                    app.Frame();
                    app.Frame();
                }
                expect(page.m_model.seats[0] == gill && page.m_model.seats[1] == spyro && page.m_swapFrom < 0,
                    "the players change places");
                page.PutOn(2, anvil);
                page.MoveSeat(2, 0);
                expect(page.m_model.seats[0] == gill && page.m_model.seats[2] == anvil && page.m_swapFrom < 0,
                    "a seat that refuses the figure keeps its own");
            }
            else if (mode == "add-later")
            {
                // A later game's figure reads "needs Giants" until Giants is installed, then as the game's own do.
                page.OpenAdd();
                const collection::Toy* giantsToy = nullptr;
                for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
                    if (toy.game == "giants" && !collection::Catalogue::Get().Accepts("ssa", toy.type))
                    {
                        giantsToy = &toy;
                        break;
                    }
                expect(giantsToy != nullptr, "a Giants toy that Spyro's Adventure does not read");
                if (giantsToy == nullptr)
                    return 1;
                const std::string needs = AddToyRequirement(*giantsToy);
                expect(page.AddToyLine(*giantsToy, 1) == needs, "not installed: the card says what it needs");
                app.SlotFor(*FindGame("giants")).installed.runtime = (root / "giants-runtime").string();
                const std::string line = page.AddToyLine(*giantsToy, 1);
                expect(line != needs && line.ends_with("not owned"), "installed: the card shows what is owned");
                expect(page.AddToyLine(*giantsToy, 0).ends_with("not owned"), "a game's own figure is unchanged");
                // The game's own toys first; the later games' behind a last Show all figures row (#576).
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t showAll = item("Show all figures");
                expect(showAll != 0 && !page.m_addShowAll, "the later games' toys wait behind Show all figures");
                expect(item("Fire") != 0, "a chip per element, Fire among them");
                expect(item("Traps") == 0 && item("Minis and sidekicks") == 0,
                    "no chip for a kind: the Type menu picks it");
                if (showAll != 0)
                {
                    ImGui::ActivateItemByID(showAll);
                    app.Frame();
                    items.clear();
                    app.Frame();
                    expect(page.m_addShowAll && item("Show all figures") == 0, "Show all figures shows them");
                }
                // A version whose name its row cuts shows it whole in a bubble; one that fits has none.
                page.m_addToy = 201;
                app.Frame();
                items.clear();
                app.Frame();
                auto bubbleOn = [&](const char* title) {
                    const uint32_t id = item(title);
                    expect(id != 0, title);
                    ImGuiContext& context = *ImGui::GetCurrentContext();
                    context.NavId = id;
                    ImGui::SetNavCursorVisible(true);
                    app.Frame();
                    app.Frame();
                    for (const ImGuiWindow* window : context.Windows)
                        if (window->Active && std::strncmp(window->Name, "##bubble", 8) == 0)
                            return true;
                    return false;
                };
                expect(bubbleOn("Platinum Hidden Treasure (unreleased)"), "a cut name shows whole in a bubble");
                expect(!bubbleOn("Hidden Treasure"), "a name that fits has no bubble");
                // The same on a toy's card, narrow in a phone's window.
                app.m_testUiScale = app.m_uiScale = 1;
                SDL_SetWindowMinimumSize(app.m_window, 0, 0);
                SDL_SetWindowSize(app.m_window, 640, 480);
                for (const auto& [search, cut] : { std::pair("Lightning Rod", true), std::pair("Zap", false) })
                {
                    snprintf(page.m_addSearch, sizeof(page.m_addSearch), "%s", search);
                    app.Frame();
                    items.clear();
                    app.Frame();
                    expect(bubbleOn("##toy") == cut, search);
                }
            }
            else if (mode == "sort")
            {
                // One button for the sort and the filters; the sort is saved and Clear all keeps it.
                expect(
                    !collection::Create(14).empty() && !collection::Create(200).empty(), "synthetic figures created");
                page.Reload();
                app.Frame();
                app.Frame();
                expect(page.m_filter.sort == collection::Sort::Game && !page.m_sections.empty() &&
                           page.m_sections[0].kind == collection::Section::Kind::Game,
                    "by game until the player picks a sort");
                auto buttons = [&] {
                    std::vector<uint32_t> found;
                    for (const auto& [id, label] : ui::Ctx().testNavigationLabels)
                        if (label.find("###sortandfilter") != std::string::npos)
                            found.push_back(id);
                    return found;
                };
                const std::vector<uint32_t> button = buttons();
                expect(button.size() == 1, "one Sort and filter button");
                page.ChangeSort(collection::Sort::Category);
                app.Frame();
                app.Frame();
                expect(collection::GetSort("launcher") == "category" && collection::GetSort("game").empty(),
                    "the sort is saved for the launcher alone");
                expect(!page.m_sections.empty() && page.m_sections[0].kind == collection::Section::Kind::Category,
                    "the sections follow the sort");
                expect(buttons() == button, "the button keeps its id, so the focus, whatever it says");
                if (button.size() == 1)
                {
                    ImGui::ActivateItemByID(button[0]);
                    app.Frame();
                    app.Frame();
                    expect(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the button opens the panel");
                }
                page.m_filter.element = int(collection::Element::Water);
                page.ClearFilters();
                expect(page.m_filter.element < 0 && page.m_filter.sort == collection::Sort::Category,
                    "Clear all keeps the sort");
                page.m_filter.sort = collection::Sort::Game;
                page.Open();
                expect(page.m_filter.sort == collection::Sort::Category, "the sort comes back when the page opens");
                expect(collection::SetSort("launcher", "name"), "another profile's sort");
                page.ProfileChanged();
                expect(page.m_filter.sort == collection::Sort::Name, "another profile brings its own sort");
            }
            else if (mode == "trophy")
            {
                // A racing trophy's Edit (#256): one switch per villain it can capture, Save writes them. Add a figure
                // offers the trophies, never a racing villain or its vehicle (a trophy brings them).
                const std::string trophy = collection::Create(3500);
                expect(!trophy.empty(), "synthetic trophy created");
                page.Reload();
                page.OpenFigure(trophy);
                const collection::Figure* figure = page.m_model.Find(trophy);
                expect(figure != nullptr, "the trophy is on the shelf");
                if (figure == nullptr)
                    return 1;
                page.OpenEdit(*figure);
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t first = item("##captured0"), fourth = item("##captured3");
                expect(first != 0 && fourth != 0 && item("##captured4") == 0, "one switch per villain, four");
                ImGui::ActivateItemByID(first);
                app.Frame();
                ImGui::ActivateItemByID(fourth);
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t save = item("Save");
                expect(save != 0, "Save submitted");
                ImGui::ActivateItemByID(save);
                app.Frame();
                app.Frame();
                collection::Figure read;
                expect(collection::Read(trophy, read) && figures::TrophyVillains(read.stats) == 0x09,
                    "Save writes the villains captured");
                expect(!page.m_editing, "and closes the Edit");
                page.m_addFits = false;
                page.m_addCategory = -1;
                const collection::Catalogue& catalogue = collection::Catalogue::Get();
                expect(!page.MatchesAddToy(*catalogue.Find(3440), "") &&
                           !page.MatchesAddToy(*catalogue.Find(3470), "") &&
                           page.MatchesAddToy(*catalogue.Find(3500), ""),
                    "Add a figure: the trophies, never their villains");
            }
            else if (mode == "vehicle")
            {
                // A SuperChargers vehicle's Edit (#669): never driven, nothing but its name; once the game used it, its
                // gearbits and the garage's two gauges, which Save writes beside the bytes the game keeps there.
                const std::string car = collection::Create(3227);
                expect(!car.empty(), "synthetic vehicle created");
                auto edit = [&]() -> bool {
                    page.Reload();
                    page.OpenFigure(car);
                    const collection::Figure* figure = page.m_model.Find(car);
                    if (figure == nullptr)
                        return false;
                    page.OpenEdit(*figure);
                    app.Frame();
                    items.clear();
                    app.Frame();
                    return true;
                };
                expect(edit(), "the vehicle is on the shelf");
                expect(item("##gauge0") == 0, "never driven: no gauges");
                page.m_editing = false;
                figures::FigureStats used;
                used.platforms = 2;
                used.giantsExperience = 9;
                expect(collection::WriteStats(car, used), "the game's first use");
                expect(edit(), "the vehicle is on the shelf");
                expect(item("##gauge0") != 0 && item("##gauge1") != 0, "driven: both gauges");
                page.m_edit.upgrades = collection::VehicleLevelBits(
                    collection::VehicleLevelBits(page.m_edit.upgrades, 0, 3), 1, 2); // what the two sliders write
                figures::SetGearbits(page.m_edit, 500);
                items.clear();
                app.Frame();
                const uint32_t save = item("Save");
                expect(save != 0, "Save submitted");
                ImGui::ActivateItemByID(save);
                app.Frame();
                app.Frame();
                collection::Figure read;
                expect(collection::Read(car, read) && figures::Gearbits(read.stats) == 500 &&
                           figures::VehicleShieldLevel(read.stats) == 3 &&
                           figures::VehicleWeaponLevel(read.stats) == 2 && read.stats.giantsExperience == 9,
                    "Save writes the gearbits and the levels below the ones ticked, the rest kept");
                expect(!page.m_editing, "and closes the Edit");
            }
            else if (mode == "swapper-edit")
            {
                // A swapper's Edit (#338): Top and Bottom, each half's changes kept while switching, Save writes both.
                // The bottom keeps only its upgrades: its experience, gold and nickname stay as they were.
                const auto swapper = collection::CreateSwapper(2003, 1003);
                expect(!swapper.top.empty() && !swapper.bottom.empty(), "synthetic swapper created");
                page.Reload();
                page.OpenFigure(swapper.bottom);
                collection::Figure top, bottom;
                expect(collection::Read(swapper.top, top) && collection::Read(swapper.bottom, bottom), "halves read");
                const collection::Figure* figure = page.m_model.Find(page.m_figure);
                expect(figure != nullptr && figure->path == swapper.top, "the sheet is the top's");
                if (figure == nullptr)
                    return 1;
                page.OpenEdit(*figure);
                app.Frame();
                items.clear();
                app.Frame();
                expect(item("Top") != 0, "a Top choice");
                const uint32_t lower = item("Bottom");
                expect(lower != 0, "a Bottom choice");
                const uint16_t gold = uint16_t(top.stats.gold + 123);
                page.m_edit.gold = gold;
                ImGui::ActivateItemByID(lower);
                app.Frame();
                app.Frame();
                expect(page.m_edit.upgrades == bottom.stats.upgrades, "Bottom edits the bottom");
                const uint16_t upgrades = uint16_t(bottom.stats.upgrades ^ 0x0006);
                page.m_edit.upgrades = upgrades;
                items.clear();
                app.Frame();
                const uint32_t save = item("Save");
                expect(save != 0, "Save submitted");
                ImGui::ActivateItemByID(save);
                app.Frame();
                app.Frame();
                collection::Figure topNow, bottomNow;
                expect(collection::Read(swapper.top, topNow) && collection::Read(swapper.bottom, bottomNow),
                    "halves read again");
                expect(bottomNow.stats.upgrades == upgrades, "Save writes the bottom's upgrades");
                expect(topNow.stats.gold == gold, "and the top's change made before switching");
                expect(topNow.stats.upgrades == top.stats.upgrades, "the top's upgrades stay");
                expect(bottomNow.stats.experience == bottom.stats.experience &&
                           bottomNow.stats.swapForceExperience == bottom.stats.swapForceExperience &&
                           bottomNow.stats.gold == bottom.stats.gold &&
                           figures::NicknameUtf8(bottomNow.stats) == figures::NicknameUtf8(bottom.stats),
                    "the bottom's experience, gold and nickname stay");
                expect(!page.m_editing, "and closes the Edit");
            }
            else if (mode == "seat-add")
            {
                // An empty seat's + opens Add a figure for that seat, and the figure made there goes straight onto it;
                // the rest of the seat still chooses among the shelf's figures; the pad's X on an empty seat opens it too.
                const std::string gill = collection::Create(14), anvil = collection::Create(200),
                                  pack = collection::Create(300);
                expect(!gill.empty() && !anvil.empty() && !pack.empty(), "synthetic figures created");
                page.Reload();
                page.PutOn(0, gill);
                page.PutOn(2, anvil);
                page.PutOn(3, pack);
                expect(page.m_model.seats.size() == 4 && page.m_model.seats[1].empty() && page.m_model.seats[3] == pack,
                    "only Player 2's seat is empty");
                app.Frame();
                items.clear();
                app.Frame();
                uint32_t plus = 0;
                for (const auto& [id, label] : ui::Ctx().testNavigationLabels)
                    if (label == "##seat-add")
                        plus = plus == 0 ? id : uint32_t(-1);
                expect(plus != 0 && plus != uint32_t(-1), "one + for the one empty seat");
                // Every game's seats: an icon for what goes there.
                for (const collection::Game& game : collection::Catalogue::Get().Games())
                    for (const collection::Seat& seat : game.seats)
                    {
                        auto takes = [&](collection::Category category) {
                            return std::find(seat.accepts.begin(), seat.accepts.end(), category) != seat.accepts.end();
                        };
                        const ui::Icon icon = takes(collection::Category::Core)        ? ui::Icon::Person
                                              : takes(collection::Category::MagicItem) ? ui::Icon::Flask
                                              : takes(collection::Category::Adventure) ? ui::Icon::Compass
                                              : takes(collection::Category::Trap)      ? ui::Icon::Crystal
                                              : takes(collection::Category::Vehicle)   ? ui::Icon::Wheel
                                                                                       : ui::Icon::Person;
                        expect(SeatIcon(seat) == icon, (game.id + " " + seat.id + ": its seat's icon").c_str());
                    }
                std::vector<uint32_t> seats;
                for (uint32_t id : items)
                    if (ui::Ctx().testNavigationLabels[id] == "##seat")
                        seats.push_back(id);
                expect(seats.size() == 4, "four seats");
                if (plus != 0 && plus != uint32_t(-1))
                {
                    ImGui::ActivateItemByID(plus);
                    app.Frame();
                    app.Frame();
                }
                expect(page.m_overlay == CollectionPage::Overlay::Add && page.m_addSeat == 1 && page.m_choosing < 0,
                    "the + opens Add a figure for its seat");
                const collection::Toy* spyroToy = collection::Catalogue::Get().Find(16);
                const collection::Toy* itemToy = collection::Catalogue::Get().Find(201);
                expect(spyroToy != nullptr && itemToy != nullptr, "catalogue toys");
                if (spyroToy == nullptr || itemToy == nullptr)
                    return 1;
                expect(page.m_addFits && page.m_addCategory < 0 && page.MatchesAddToy(*spyroToy, "") &&
                           !page.MatchesAddToy(*itemToy, ""),
                    "the + lists only what its seat takes");
                page.m_addFits = false;
                expect(page.MatchesAddToy(*itemToy, ""), "All types widens the list");
                // An item made from Player 2's + does not go there: Add a figure stays, offering the seat it fits.
                page.m_addVersion = 0;
                page.CreateAddFigure(itemToy, itemToy->name);
                expect(page.m_model.seats[1].empty() && page.m_overlay == CollectionPage::Overlay::Add &&
                           !page.m_created.empty(),
                    "a figure the seat refuses stays off it");
                page.CreateAddFigure(spyroToy, spyroToy->name);
                const std::string made = page.m_created.empty() ? page.m_model.seats[1] : std::string();
                expect(!made.empty() && page.m_model.Find(made) != nullptr && page.m_model.Find(made)->type == 16,
                    "the figure made from the + is on its seat");
                expect(
                    page.m_overlay == CollectionPage::Overlay::None && page.m_addSeat < 0, "and Add a figure closes");
                // From the header's Add a figure, a new figure stays off the portal.
                page.TakeOff(1);
                page.m_addCategory = int(collection::Category::Trap);
                page.OpenAdd();
                expect(!page.m_addFits && page.m_addCategory < 0 && page.MatchesAddToy(*itemToy, ""),
                    "Add a figure from the header opens on every type");
                page.CreateAddFigure(spyroToy, spyroToy->name);
                expect(page.m_model.seats[1].empty() && page.m_overlay == CollectionPage::Overlay::Add,
                    "Add a figure from the header puts nothing on a seat");
                page.m_overlay = CollectionPage::Overlay::None;
                app.Frame();
                items.clear();
                app.Frame();
                // The rest of the seat: choosing for it, as before.
                if (seats.size() == 4)
                {
                    ImGui::ActivateItemByID(seats[1]);
                    app.Frame();
                    app.Frame();
                }
                expect(page.m_choosing == 1 && page.m_overlay == CollectionPage::Overlay::None,
                    "the rest of the seat chooses for it");
                page.Choose(-1);
                // The pad: X on the focused empty seat (the test's pad keys count with no pad plugged in).
                app.m_testPadInput = true;
                page.TestFocusSeat(1);
                app.Frame();
                app.Frame();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, true);
                app.Frame();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, false);
                app.Frame();
                expect(page.m_overlay == CollectionPage::Overlay::Add && page.m_addSeat == 1,
                    "the pad's X on an empty seat opens Add a figure for it");
            }
            else if (mode == "select")
            {
                // Select mode (issue #187): the bar's Select or the pad's X on a card; A ticks and unticks, Shift a range
                // in the shelf's order, Select all what the search shows and keeps what it hides; one question deletes
                // every pick and empties its seat; B leaves.
                const std::string gill = collection::Create(14), spyro = collection::Create(16),
                                  anvil = collection::Create(200);
                expect(!gill.empty() && !spyro.empty() && !anvil.empty(), "synthetic figures created");
                page.Reload();
                page.PutOn(0, gill);
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t select = item("Select");
                expect(select != 0, "the bar's Select button");
                if (select != 0)
                {
                    ImGui::ActivateItemByID(select);
                    app.Frame();
                    app.Frame();
                }
                expect(page.m_selecting && page.m_picked.empty() && page.TakesBack(), "Select starts the mode");
                page.Pick(gill, false);
                page.Pick(spyro, false);
                page.Pick(spyro, false);
                expect(page.m_picked == std::set<std::string>{ gill }, "a press ticks, a second one unticks");
                std::vector<std::string> order;
                for (const collection::Section& section : page.m_sections)
                    for (size_t index : section.items)
                        order.push_back(page.PickKey(page.m_list[index]));
                expect(order.size() == 3, "three cards on the shelf");
                if (order.size() == 3)
                {
                    page.StartSelecting(order[0]);
                    page.Pick(order[2], true);
                    expect(page.m_picked.size() == 3, "Shift ticks the range between");
                }
                page.StartSelecting(gill);
                const collection::Toy* anvilToy = collection::Catalogue::Get().Find(200);
                expect(anvilToy != nullptr, "catalogue toy");
                if (anvilToy == nullptr)
                    return 1;
                snprintf(page.m_search, sizeof(page.m_search), "%s", anvilToy->name.c_str());
                app.Frame();
                page.PickAll();
                expect((page.m_picked == std::set<std::string>{ gill, anvil }), "Select all keeps the hidden pick");
                page.m_search[0] = 0;
                page.m_batchConfirm = "delete";
                app.Frame();
                items.clear();
                app.Frame();
                const uint32_t move = item("Move to the trash");
                expect(move != 0, "one question for the batch");
                if (move != 0)
                {
                    ImGui::ActivateItemByID(move);
                    app.Frame();
                    app.Frame();
                }
                expect(page.m_model.Find(gill) == nullptr && page.m_model.Find(anvil) == nullptr &&
                           page.m_model.Find(spyro) != nullptr && page.m_model.seats[0].empty() && !page.m_selecting,
                    "both picks go to the trash, the seat empties, the mode ends");
                page.ClearIcons();
                page.m_overlay = CollectionPage::Overlay::Manage;
                page.m_manageTab = 0;
                app.Frame();
                app.Frame();
                expect(std::any_of(page.m_icons->textures.begin(), page.m_icons->textures.end(),
                           [](const auto& icon) { return icon.first.find("icon 14 ") != std::string::npos; }),
                    "the trash draws the figure's portrait");
                page.m_overlay = CollectionPage::Overlay::None;
                app.Frame();
                // The pad: X on the focused card starts the mode on it, B leaves.
                app.m_testPadInput = true;
                page.m_focusCard = true;
                app.Frame();
                app.Frame();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, true);
                app.Frame();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, false);
                app.Frame();
                expect(page.m_selecting && page.m_picked == std::set<std::string>{ spyro }, "X picks the focused card");
                ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceRight, true);
                app.Frame();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceRight, false);
                app.Frame();
                expect(!page.m_selecting && page.m_overlay == CollectionPage::Overlay::None &&
                           app.m_page == Page::Collection,
                    "B leaves the mode, not the page");
            }
            ui::Ctx().testHeld = 0;
            ui::Ctx().testNavigationItems = nullptr;
            return failures == 0 ? 0 : 1;
        }
    };
}
