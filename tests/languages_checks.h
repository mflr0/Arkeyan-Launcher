#pragma once

#include "shared/disc/languages.h"
#include "shared/disc/layer.h"

// Another disc's languages (docs/install.md, "More languages"): the kit's step alone and at the end of an install, with the
// fake builder, and the lists of the game that has them.
inline void LanguagesChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    const fs::path root = scratch / "languages";
    fs::remove_all(root);
    fs::create_directories(root);
    auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    auto wait = [](GameInstaller& installer) {
        const uint64_t deadline = SDL_GetTicks() + 5000;
        while (installer.Running() && SDL_GetTicks() < deadline)
            SDL_Delay(5);
        EXPECT(!installer.Running());
        if (installer.Running())
            installer.Cancel();
        return installer.Snapshot(3);
    };
    TestSetEnv("FAKE_ARKEYAN_BUILDER_DELAY", "0");
    const auto kit = InstallKitIn(LAUNCHER_FAKE_KIT);
    EXPECT(kit && kit->languages);
    if (!kit)
        return;

    // Added, then removed: one step each, in its own log.
    GameInstaller installer;
    const fs::path game = root / "game";
    fs::create_directories(game);
    EXPECT(installer.StartLanguages(kit, "synthetic", game, "wii disc.rvz"));
    auto state = wait(installer);
    EXPECT(state.state == InstallProgress::State::Done && state.steps.size() == 1 && state.steps[0].id == "languages" &&
           state.total == 20);
    EXPECT(read(game / "languages.log").find("--languages wii disc.rvz") != std::string::npos);
    EXPECT(
        !fs::exists(game / "install.log") && !fs::exists(game / "hd-textures.log") && !fs::exists(game / "layout.txt"));
    EXPECT(installer.StartLanguages(kit, "synthetic", game, ""));
    EXPECT(wait(installer).state == InstallProgress::State::Done);
    EXPECT(read(game / "languages.log").find("--languages off") != std::string::npos);

    // A failure keeps the builder's words; a kit too old starts nothing.
    TestSetEnv("FAKE_ARKEYAN_BUILDER_FAIL", "languages");
    EXPECT(installer.StartLanguages(kit, "synthetic", game, "wii disc.rvz"));
    state = wait(installer);
    EXPECT(state.state == InstallProgress::State::Failed && !state.startFailed &&
           state.error.find("Adding the languages failed") != std::string::npos);
    TestUnsetEnv("FAKE_ARKEYAN_BUILDER_FAIL");
    std::optional<InstallKit> old = kit;
    old->languages = false;
    EXPECT(!installer.StartLanguages(old, "synthetic", game, "wii disc.rvz") && installer.Snapshot().startFailed);

    // An install that was given the disc ends with the step, listed from the start; another one never shows it.
    EXPECT(installer.Start(kit, "synthetic.iso", root / "with", false, {}, false, {}, "wii disc.rvz"));
    {
        const InstallChecklist early = MakeInstallChecklist(installer.Snapshot(), SDL_GetTicks());
        EXPECT(!early.rows.empty() && early.rows.back().id == "languages");
    }
    state = wait(installer);
    EXPECT(state.state == InstallProgress::State::Done && state.steps.back().id == "languages" &&
           MakeInstallChecklist(state, SDL_GetTicks()).overall == 1.0f);
    EXPECT(installer.Start(kit, "synthetic.iso", root / "without"));
    state = wait(installer);
    for (const auto& row : MakeInstallChecklist(state, SDL_GetTicks()).rows)
        EXPECT(row.id != "languages");
    TestUnsetEnv("FAKE_ARKEYAN_BUILDER_DELAY");

    // The lists of the game: English first, Japanese last. Another game's never change.
    const char* dataBefore = getenv("ARKEYAN_DATA");
    const std::string before = dataBefore != nullptr ? dataBefore : "";
    TestSetEnv("ARKEYAN_DATA", (root / "data").string().c_str());
    const GameInfo& spyro = *FindGame("ssa_wiiu");
    const art::DiscLanguages own{ { "ja" }, { "ja" } };
    EXPECT(WithAddedLanguages(spyro, own).text == own.text);
    const fs::path folder = GameFileOf("ssa_wiiu", "languages");
    fs::create_directories(folder);
    for (const char* name :
        { "base.layer", "text-de.layer", "text-en.layer", "text-fr.layer", "voice-en.layer", "voice-fr.layer" })
    {
        disc::LayerWriter layer;
        EXPECT(layer.Open(folder / name, disc::LanguagesVersion) && layer.Finish());
    }
    const art::DiscLanguages more = WithAddedLanguages(spyro, own);
    EXPECT((more.text == std::vector<std::string>{ "en", "de", "fr", "ja" }) &&
           (more.voice == std::vector<std::string>{ "en", "fr", "ja" }));
    EXPECT(WithAddedLanguages(*FindGame("ssa"), own).text == own.text);

    // The names in the languages added: the launcher's, English when it was not added, the cached list's without the file.
    const fs::path cache = AchievementCacheFolder("ssa_wiiu");
    EXPECT(!cache.empty() &&
           achievements::WriteCache(cache, "k", AwardLists("ssa_wiiu", { { 14, { { "ja", "x" } } } }, {})));
    EXPECT(ReadGameProgress("ssa_wiiu", "fr").rows.at(0).name.empty());
    std::ofstream(folder / "names.json")
        << R"({"levels":{"invented":{"en":"Room","fr":"Salle"}},"awards":{"14":{"en":"Sergeant","fr":"Sergent"}}})";
    EXPECT(ReadGameProgress("ssa_wiiu", "fr").rows.at(0).name == "Sergent" &&
           !ReadGameProgress("ssa_wiiu", "fr").rows.at(0).description.empty());
    EXPECT(ReadGameProgress("ssa_wiiu", "pt").rows.at(0).name == "Sergeant");
    EXPECT(discordpresence::LevelName(AddedNames("ssa_wiiu").Dump(), "invented", "fr") == "Salle" &&
           discordpresence::LevelName(AddedNames("ssa_wiiu").Dump(), "invented", "pt") == "Room" &&
           discordpresence::LevelName(AddedNames("ssa").Dump(), "invented", "fr").empty());
    // Trap Team's Wii U files name no award: its list is the Xbox 360 edition's, once that disc was read.
    EXPECT(ReadGameProgress("trapteam_wiiu", "en").rows.empty());
    achievements::List xbox;
    xbox.items = { { .id = 3, .name = "Its name", .gamerscore = 10 } };
    EXPECT(achievements::WriteCache(AchievementCacheFolder("trapteam"), "k", { { "en", xbox } }));
    const GameProgress shared = ReadGameProgress("trapteam_wiiu", "en");
    EXPECT(shared.rows.size() == 1 && shared.rows[0].name == "Its name");
    std::ofstream(folder / "base.layer") << "damaged";
    EXPECT(WithAddedLanguages(spyro, own).text == own.text);
    if (dataBefore != nullptr)
        TestSetEnv("ARKEYAN_DATA", before.c_str());
    else
        TestUnsetEnv("ARKEYAN_DATA");

    // The disc: an unreadable file and one that is no disc of that game.
    std::ofstream(root / "not a disc.rvz") << "x";
    EXPECT(CheckLanguagesDisc((root / "not a disc.rvz").string()) == LanguagesDisc::Unreadable);
    printf("languages: added, removed, failure, too-old kit, the install's last step and the lists checked\n");
}
