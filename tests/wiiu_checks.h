// A Wii U game (launcher issue #165) from its decrypted folders, with and without its update: the check, the build's
// identity, its record and the builder's arguments. Synthetic folders only: the title IDs are the game's, the executables
// invented.
static void WiiUChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    using enum GameSourceStatus;
    const GameInfo* known = FindGame("superchargers_wiiu");
    EXPECT(known != nullptr && known->platform == GamePlatform::WiiU && known->wiiu.size() == 2);
    if (known == nullptr)
        return;
    EXPECT(datadir::GameFolderName("superchargers_wiiu") == "SuperChargersWiiU");
    EXPECT(LauncherTheme::StyleOf("superchargers_wiiu").fill == LauncherTheme::SuperChargersStyle.fill);
    EXPECT(!GameKeys("superchargers_wiiu").empty() && FrameRateOffered("superchargers_wiiu"));

    const fs::path root = scratch / fs::path(u8"Wii U é");
    fs::remove_all(root);
    auto title = [](const fs::path& folder, const std::string& id, const std::string& version,
                     const std::string& executable) {
        fs::create_directories(folder / "code");
        fs::create_directories(folder / "content" / "archives");
        fs::create_directories(folder / "meta");
        std::ofstream(folder / "code" / "app.xml", std::ios::binary)
            << "<?xml version=\"1.0\"?>\n<app type=\"complex\">\n  <title_id type=\"hexBinary\" length=\"8\">" << id
            << "</title_id>\n  <title_version type=\"hexBinary\" length=\"2\">" << version
            << "</title_version>\n</app>\n";
        std::ofstream(folder / "code" / "nova-cafe-fin.rpx", std::ios::binary) << executable;
        std::ofstream(folder / "content" / "archives" / "global_en.pak", std::ios::binary) << "pak";
    };
    auto hash = [](const std::string& text) { return Sha256Hex(std::vector<uint8_t>(text.begin(), text.end())); };
    const fs::path base = root / "Game", update = root / "Game (update)", other = root / "other" / "Update",
                   region = root / "other" / "Game";
    title(base, "00050000101BFC00", "0001", "first");
    title(update, "0005000E101BFC00", "0061", "second");
    title(other, "0005000E10181F00", "0010", "third");
    title(region, "00050000101BFD00", "0001", "first");
    const std::string first = hash("first"), second = hash("second");
    const WiiURelease releases[] = { { "1.0", "code/nova-cafe-fin.rpx", first.c_str() },
        { "97", "code/nova-cafe-fin.rpx", second.c_str() } };
    GameInfo game = *known;
    game.wiiu = releases;
    auto text = [](const fs::path& path) { return datadir::Text(path); };

    // The base alone: the update beside it is only named, never used.
    const GameSourceCheck alone = CheckGameSource(text(base), game);
    EXPECT(alone.status == Ok && alone.xexSha256 == "wiiu-" + first && alone.version == "1.0");
    EXPECT(datadir::FromText(alone.updateBeside) == update);
    EXPECT(!disccheck::Damaged(disccheck::Compare(game, alone.xexSha256, {}).verdict)); // else Install stays greyed
    EXPECT(WiiUVersionText(game, alone).find("97") == std::string::npos);
    EXPECT(CheckGameSource(text(base / "content"), game).xexSha256 == alone.xexSha256); // a folder inside
    // With the update: another build, and its version said.
    const GameSourceCheck updated = CheckGameSource(text(base), game, {}, text(update));
    EXPECT(updated.status == Ok && updated.xexSha256 == "wiiu-" + second && updated.version == "97");
    EXPECT(updated.updateBeside.empty() && WiiUVersionText(game, updated).find("97") != std::string::npos);
    // The update alone, a wrong one, one that is gone, another region, no game.
    const GameSourceCheck updateAlone = CheckGameSource(text(update), game);
    EXPECT(updateAlone.status == NotXboxDisc && updateAlone.message.find("base game") != std::string::npos);
    for (const fs::path& wrong : { other, base })
        EXPECT(CheckGameSource(text(base), game, {}, text(wrong)).status == WrongVersion);
    EXPECT(CheckGameSource(text(base), game, {}, text(root / "gone")).status == NotFound);
    EXPECT(CheckGameSource(text(region), game).status == WrongGame);
    EXPECT(CheckGameSource(text(root), game).status == NotXboxDisc);
    EXPECT(CheckGameSource(text(root / "gone"), game).status == NotFound);
    // The real table does not know these executables: the details name what a report needs.
    const GameSourceCheck unknown = CheckGameSource(text(base), *known);
    EXPECT(unknown.status == WrongVersion && unknown.discDetails.find(first) != std::string::npos);

    // Whose folder it is, for another game's page, a drop and a folder of games.
    bool isUpdate = false;
    EXPECT(WiiUGameOfFolder(text(update), &isUpdate) == known && isUpdate);
    EXPECT(WiiUGameOfFolder(text(base / "code"), &isUpdate) == known && !isUpdate);
    EXPECT(WiiUGameOfFolder(text(other)) == nullptr);
    const GameSourceCheck onAnother = CheckGameSource(text(base), *FindGame("superchargers"));
    EXPECT(onAnother.status == WrongGame && onAnother.otherGame == known->id);
    const auto found = FindDiscs(text(root));
    EXPECT(found.size() == 1 && found[0].game == known->id && datadir::FromText(found[0].path) == base);

    // SuperChargers is one entry: the edition picked, else the one the player gave, else the first.
    {
        const GameInfo& first = *FindGame("superchargers");
        auto entry = [](const LauncherConfig& config) {
            std::string ids;
            for (const LauncherGameEntry& each : LauncherGameCatalog(config))
                if (std::string_view(each.name) == GameName("superchargers", GameNameForm::Short))
                    ids += each.id;
            return ids;
        };
        LauncherConfig given;
        EXPECT(Editions(*known, given).size() == 2 && Editions(first, given) == Editions(*known, given));
        EXPECT(Editions(*FindGame("giants"), given).size() == 1);
        EXPECT(entry(given) == first.id && &ShownEdition(*known, given) == &first);
        given[known->id]["iso"] = text(base);
        EXPECT(entry(given) == known->id && &ShownEdition(first, given) == known);
        given[first.id]["iso"] = "disc.iso";
        EXPECT(entry(given) == first.id);
        given[first.id]["edition"] = known->id;
        EXPECT(entry(given) == known->id);
        given[first.id]["edition"] = "gone";
        EXPECT(entry(given) == first.id);
    }

    // One folder holds one build: adding the update asks for an install again, removing it too, and the saves' folder
    // does not depend on it.
    const fs::path runtime = root / "built" / "game.exe";
    fs::create_directories(runtime.parent_path());
    std::ofstream(runtime) << "exe";
    LauncherConfig config;
    config["install.unrelated"]["runtime"] = "elsewhere";
    RecordInstalledGame(config, alone.xexSha256, text(runtime), "1");
    EXPECT(!FindInstalledGame(config, alone.xexSha256).runtime.empty() &&
           FindInstalledGame(config, updated.xexSha256).runtime.empty());
    RecordInstalledGame(config, updated.xexSha256, text(runtime), "1");
    EXPECT(!FindInstalledGame(config, updated.xexSha256).runtime.empty() &&
           FindInstalledGame(config, alone.xexSha256).runtime.empty());
    EXPECT(config.contains("install.unrelated"));

    // Each version has its own saves: a backup, a restore and an export hold both.
    const savetransfer::GameSaves saves{ known->id, root / "saves", root / "progress" };
    const fs::path withoutUpdate = saves.saves / "v1" / "80000001" / "slot", withUpdate = saves.saves / "v97" / "slot";
    for (const fs::path& save : { withoutUpdate, withUpdate })
    {
        fs::create_directories(save.parent_path());
        std::ofstream(save) << "kept";
    }
    EXPECT(savebackup::BackupAll(saves.saves));
    const auto backups = savebackup::List(saves.saves);
    EXPECT(backups.size() == 1 && backups[0].files == 2);
    for (const fs::path& save : { withoutUpdate, withUpdate })
        std::ofstream(save) << "later";
    EXPECT(!backups.empty() && savebackup::RestoreBackup(saves.saves, backups[0].stamp).ok);
    EXPECT(savebackup::ReadFile(withoutUpdate) == "kept" && savebackup::ReadFile(withUpdate) == "kept");
    EXPECT(savetransfer::Export({ saves }, root / "saves.zip", {}).empty() && fs::file_size(root / "saves.zip") > 0);

    // The builder gets the update only when there is one.
    const auto originalKit = InstallKitIn(LAUNCHER_FAKE_KIT);
    EXPECT(originalKit.has_value());
    if (!originalKit)
        return;
    const fs::path tools = root / "kit";
    fs::create_directories(tools);
    fs::copy_file(originalKit->builder, tools / originalKit->builder.filename());
    std::ofstream(tools / "kit.txt") << "version=0.0\nbuild=wiiu-test\ngames=ssa,superchargers_wiiu\n";
    const auto kit = InstallKitIn(tools);
    EXPECT(kit.has_value() && kit->Builds(known->id));
    TestSetEnv("FAKE_ARKEYAN_BUILDER_DELAY", "0");
    for (const std::string& with : { std::string(), text(update) })
    {
        const fs::path out = root / (with.empty() ? "alone" : "updated");
        GameInstaller installer;
        EXPECT(installer.Start(kit, text(base), out, false, {}, false, with));
        for (const uint64_t deadline = SDL_GetTicks() + 10000; installer.Running() && SDL_GetTicks() < deadline;)
            SDL_Delay(5);
        EXPECT(!installer.Running() && installer.Snapshot().state == InstallProgress::State::Done);
        EXPECT((ReadLogTail(out / "install.log").find("--update") != std::string::npos) == !with.empty());
    }
    TestUnsetEnv("FAKE_ARKEYAN_BUILDER_DELAY");

    // Uninstalling takes the build, never the player's folders (even kept next to it) nor a version's saves.
    const GameFolders folders{ root / "installed", root / "installed" / "saves", {}, {} };
    const fs::path keptUpdate = folders.game / "my update", slot = folders.saves / "v97" / "slot";
    title(keptUpdate, "0005000E101BFC00", "0061", "second");
    fs::create_directories(slot.parent_path());
    std::ofstream(slot) << "kept";
    std::ofstream(folders.game / "game.exe") << "built";
    LauncherConfig installed;
    installed[known->id]["iso"] = text(base);
    installed["install.wiiu-x"]["runtime"] = text(folders.game / "game.exe");
    EXPECT(UninstallGame(folders, installed).ok && !fs::exists(folders.game / "game.exe"));
    EXPECT(!installed.contains("install.wiiu-x") && savebackup::ReadFile(slot) == "kept");
    EXPECT(fs::exists(keptUpdate / "code" / "app.xml") && fs::exists(keptUpdate / "content" / "archives"));
    EXPECT(fs::exists(base / "code" / "app.xml") && fs::exists(base / "content" / "archives" / "global_en.pak"));
    printf("Wii U: the base, its update added and removed, a wrong one, the update alone\n");
}
