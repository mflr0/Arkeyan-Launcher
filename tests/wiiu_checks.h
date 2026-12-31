// A Wii U game (launcher issue #165) from its decrypted folders and its .wua archives, with and without its update: the check, the build's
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

    const GameInfo* spyro = FindGame("ssa_wiiu");
    EXPECT(spyro != nullptr && std::string(spyro->editionOf) == "ssa" && !HasUpdate(*spyro) && JapaneseOnly(*spyro));
    EXPECT(
        HasUpdate(*known) && !JapaneseOnly(*known) && !HasUpdate(*FindGame("ssa")) && !JapaneseOnly(*FindGame("ssa")));
    // Its titles are numbered 1 to 19: not the Xbox 360 edition's achievements of those numbers.
    EXPECT(!SharesAchievements(*spyro) && SharesAchievements(*known) &&
           SharesAchievements(*FindGame("imaginators_wiiu")) && !SharesAchievements(*FindGame("ssa")));
    EXPECT(datadir::GameFolderName("ssa_wiiu") == "SSAWiiU" && !GameKeys("ssa_wiiu").empty());
    EXPECT(LauncherTheme::StyleOf("ssa_wiiu").fill == LauncherTheme::SpyrosAdventureStyle.fill);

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
    title(other, "0005000E10999800", "0010", "third");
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
    EXPECT(VersionText(game, alone).find("97") == std::string::npos);
    EXPECT(CheckGameSource(text(base / "content"), game).xexSha256 == alone.xexSha256); // a folder inside
    // With the update: another build, and its version said.
    const GameSourceCheck updated = CheckGameSource(text(base), game, {}, text(update));
    EXPECT(updated.status == Ok && updated.xexSha256 == "wiiu-" + second && updated.version == "97");
    EXPECT(updated.updateBeside.empty() && VersionText(game, updated).find("97") != std::string::npos);
    // The update alone, a wrong one, one that is gone, another region, no game.
    const GameSourceCheck updateAlone = CheckGameSource(text(update), game);
    EXPECT(updateAlone.status == NotXboxDisc && updateAlone.message.find("only the update") != std::string::npos);
    for (const fs::path& wrong : { other, base })
        EXPECT(CheckGameSource(text(base), game, {}, text(wrong)).status == WrongVersion);
    EXPECT(CheckGameSource(text(base), game, {}, text(root / "gone")).status == NotFound);
    EXPECT(CheckGameSource(text(region), game).status == WrongGame);
    EXPECT(CheckGameSource(text(root), game).status == NotXboxDisc);
    EXPECT(CheckGameSource(text(root / "gone"), game).status == NotFound);
    // A version the table does not know: refused when it is no whole executable, tried when it is.
    EXPECT(CheckGameSource(text(base), *known).status == Damaged);
    {
        // The smallest one: code, two functions' names and a compiler's label.
        auto be = [](uint32_t value, int count) {
            std::string bytes;
            while (count-- > 0)
                bytes += count < 4 ? char(value >> (8 * count)) : '\0';
            return bytes;
        };
        const std::string code = be(0x4E800020, 4) + be(0x4E800020, 4),
                          names = std::string("\0first__Fv\0second\0..label\0", 26);
        std::string symbols(16, '\0'), sections;
        for (const auto& [name, at] : { std::pair(1, 0), std::pair(11, 4), std::pair(18, 4) })
            symbols += be(uint32_t(name), 4) + be(uint32_t(0x02000020 + at), 4) + be(4, 4) + be(0x12000001, 4);
        uint32_t offset = 52 + 4 * 40;
        sections = std::string(40, '\0');
        for (const auto& [type, flags, data, link] :
            { std::tuple(1u, 6u, code, 0u), std::tuple(2u, 0u, symbols, 3u), std::tuple(3u, 0u, names, 0u) })
        {
            sections += be(0, 4) + be(type, 4) + be(flags, 4) + be(type == 1 ? 0x02000020 : 0, 4) + be(offset, 4) +
                        be(uint32_t(data.size()), 4) + be(link, 4) + be(0, 12);
            offset += uint32_t(data.size());
        }
        const std::string whole = std::string("\x7F"
                                              "ELF\1\2\1\xCA\xFE",
                                      9) +
                                  std::string(7, '\0') + be(0xFE010014, 4) + be(1, 4) + be(0x02000020, 4) + be(0, 4) +
                                  be(52, 4) + be(0, 4) + be(52, 2) + be(0, 4) + be(40, 2) + be(4, 2) + be(3, 2) +
                                  sections + code + symbols + names;
        auto product = [](const fs::path& folder, const std::string& code) {
            std::ofstream(folder / "meta" / "meta.xml", std::ios::binary)
                << "<menu>\n  <product_code type=\"string\" length=\"32\">WUP-P-" << code
                << "</product_code>\n</menu>\n";
        };
        // Another region: its own title ID, the game's product code.
        const fs::path america = root / "america" / "Game", patch = root / "america" / "Update";
        title(america, "00050000101BFD00", "0000", whole);
        title(patch, "0005000E101BFD00", "0050", whole + "later");
        product(america, "BS5E");
        const GameSourceCheck untested = CheckGameSource(text(america), *known);
        EXPECT(untested.status == Ok && untested.untested && untested.xexSha256 == "wiiu-" + hash(whole));
        EXPECT(untested.version == "1.0" && VersionText(*known, untested) == "Version 1.0, never tested");
        for (const char* part :
            { "Skylanders: SuperChargers (Wii U) (superchargers_wiiu)", "BS5E (North America)", "00050000101BFD00" })
            EXPECT(untested.discDetails.find(part) != std::string::npos);
        const GameSourceCheck patched = CheckGameSource(text(america), *known, {}, text(patch));
        EXPECT(patched.status == Ok && patched.untested && patched.version == "80");
        EXPECT(patched.discDetails.find("Version: 80 (update)") != std::string::npos);
        EXPECT(NotPlayableText(text(america)).empty());
        EXPECT(!alone.untested && alone.discDetails.empty());
        const fs::path same = root / "america" / "same code";
        title(same, "00050000101BFD00", "0000", "first");
        product(same, "BS5E");
        EXPECT(CheckGameSource(text(same), game).status == Ok && !CheckGameSource(text(same), game).untested);

        // "Ask for this version": each executable and what a hook could name in it, hashed.
        const EditionFile file = MakeEditionFile(text(america), untested.discDetails, text(patch));
        EXPECT(file.summary.starts_with(untested.discDetails));
        EXPECT(file.summary.find("\nExecutable: " + fmt::format("{}", whole.size()) + " bytes, SHA-256 " +
                                 hash(whole)) != std::string::npos);
        EXPECT(file.summary.find("\nExecutable of the update: ") != std::string::npos);
        // zlib.crc32(b"first__Fv"), of b"second"; "..label" is no name a hook takes.
        EXPECT(file.text.find("\nExecutable, CRC-32 of its 2 names:\n170ce581b61f1169\n") != std::string::npos);
        EXPECT(file.text.find("first__Fv") == std::string::npos && file.text.find("america") == std::string::npos);
        const EditionFile without = MakeEditionFile(text(america), untested.discDetails);
        EXPECT(without.text.find("of the update") == std::string::npos);

        // The product code says which game it is, to the other one's page too.
        product(america, "BL6E");
        const GameSourceCheck imaginators = CheckGameSource(text(america), *known);
        EXPECT(imaginators.status == WrongGame && imaginators.otherGame == "imaginators_wiiu");
        fs::remove_all(root / "america");
    }

    // Whose folder it is, for another game's page, a drop and a folder of games.
    bool isUpdate = false;
    EXPECT(WiiUGameOfFolder(text(update), &isUpdate) == known && isUpdate);
    EXPECT(WiiUGameOfFolder(text(base / "code"), &isUpdate) == known && !isUpdate);
    EXPECT(WiiUGameOfFolder(text(other)) == nullptr);
    const GameSourceCheck onAnother = CheckGameSource(text(base), *FindGame("superchargers"));
    EXPECT(onAnother.status == WrongGame && onAnother.otherGame == known->id);
    const auto found = FindDiscs(text(root));
    EXPECT(found.size() == 1 && found[0].game == known->id && datadir::FromText(found[0].path) == base);

    // The same titles in .wua archives: the game, its update, and both in one.
    auto archive = [](const fs::path& path, const std::vector<std::array<std::string, 3>>& titles) {
        auto be = [](uint64_t value, int count) {
            std::string bytes;
            while (count-- > 0)
                bytes += count < 8 ? char(value >> (8 * count)) : '\0';
            return bytes;
        };
        const size_t count = titles.size();
        std::string stream, names, tree = be(0x7FFFFFFF, 4) + be(1, 4) + be(count, 4) + be(0, 4), codes, files;
        auto name = [&](const std::string& text) {
            const size_t at = names.size();
            names += char(text.size()) + text;
            return at;
        };
        auto file = [&](const std::string& label, const std::string& text) {
            files += be(0x80000000 | name(label), 4) + be(stream.size(), 4) + be(text.size(), 4) + be(0, 4);
            stream += text;
        };
        for (size_t i = 0; i < count; i++)
        {
            const auto& [id, version, executable] = titles[i];
            tree += be(name(id + "_v" + version), 4) + be(1 + count + 2 * i, 4) + be(2, 4) + be(0, 4);
            codes += be(name("code"), 4) + be(1 + 3 * count + 2 * i, 4) + be(2, 4) + be(0, 4);
            codes += be(name("content"), 4) + be(0, 12);
            file("app.xml", "<app><title_id type=\"hexBinary\">" + id +
                                "</title_id><title_version type=\"hexBinary\">" + version + "</title_version></app>");
            file("nova-cafe-fin.rpx", executable);
        }
        tree += codes + files;
        stream.resize(0x10000); // one block, stored as it is
        const std::string records = be(0, 8) + be(0xFFFF, 2) + std::string(30, 0);
        std::string all, footer;
        for (const std::string& section : { stream, records, names, tree })
        {
            footer += be(all.size(), 8) + be(section.size(), 8);
            all += section;
        }
        footer += std::string(64, 0) + be(all.size() + 144, 8) + be(0x61BF3A01, 4) + be(0x169F52D6, 4);
        std::ofstream(path, std::ios::binary) << all << footer;
    };
    {
        const fs::path packed = root / "packed", gameWua = packed / "game.wua", updateWua = packed / "update.wua",
                       bothWua = root / "both" / "both.WUA", cut = root / "cut.wua";
        fs::create_directories(packed);
        fs::create_directories(bothWua.parent_path());
        const std::array<std::string, 3> gameTitle{ "00050000101bfc00", "0001", "first" },
            updateTitle{ "0005000e101bfc00", "0061", "second" };
        archive(gameWua, { gameTitle });
        archive(updateWua, { updateTitle });
        archive(bothWua, { gameTitle, updateTitle });
        const GameSourceCheck packedAlone = CheckGameSource(text(gameWua), game);
        EXPECT(packedAlone.status == Ok && packedAlone.xexSha256 == alone.xexSha256); // the folder's build
        EXPECT(datadir::FromText(packedAlone.updateBeside) == updateWua);
        for (const auto& [source, with] : { std::pair(gameWua, updateWua), std::pair(base, updateWua),
                 std::pair(gameWua, update), std::pair(bothWua, fs::path()) })
        {
            const GameSourceCheck check = CheckGameSource(text(source), game, {}, text(with));
            EXPECT(check.status == Ok && check.xexSha256 == updated.xexSha256 && check.version == "97");
        }
        EXPECT(CheckGameSource(text(updateWua), game).message == updateAlone.message);
        EXPECT(CheckGameSource(text(gameWua), game, {}, text(packed / "gone.wua")).status == NotFound);
        EXPECT(CheckGameSource(text(gameWua), *FindGame("superchargers")).otherGame == known->id);
        std::ofstream(cut, std::ios::binary) << savebackup::ReadFile(gameWua).substr(0, 0x10000);
        EXPECT(CheckGameSource(text(cut), game).status == Damaged);
        EXPECT(WiiUGameOfFolder(text(updateWua), &isUpdate) == known && isUpdate);
        EXPECT(WiiUGameOfFolder(text(bothWua), &isUpdate) == known && !isUpdate);
        const auto listed = FindDiscs(text(packed));
        EXPECT(listed.size() == 1 && listed[0].game == known->id && datadir::FromText(listed[0].path) == gameWua);
        EXPECT(IsDiscImage(gameWua, {}) && IsDiscImage(bothWua, {})); // no uninstall deletes one
        // An .iso kept in a Wii U game's folder is still an Xbox 360 disc's.
        std::ofstream(base / "content" / "disc.iso") << "not a disc";
        EXPECT(CheckGameSource(text(base / "content" / "disc.iso"), *FindGame("superchargers")).status != WrongGame);
        fs::remove(base / "content" / "disc.iso");
    }

    // Swap Force, its other edition: the first one's look, keys, frame rate, cheats, Nightmare and achievements.
    {
        const GameInfo* wiiu = FindGame("swapforce_wiiu");
        EXPECT(wiiu != nullptr && HasUpdate(*wiiu) && SharesAchievements(*wiiu) && !UpdateAddsLevels(*wiiu));
        EXPECT(datadir::GameFolderName("swapforce_wiiu") == "SwapForceWiiU");
        EXPECT(LauncherTheme::StyleOf("swapforce_wiiu").fill == LauncherTheme::SwapForceStyle.fill);
        EXPECT(GameKeys("swapforce_wiiu").data() == GameKeys("swapforce").data());
        EXPECT(std::string(DefaultFrameRate("swapforce_wiiu")) == "60");
        EXPECT(CheatsOffered("swapforce_wiiu") == CheatsOffered("swapforce"));
        EXPECT(NightmareFromStartOffered("swapforce_wiiu"));
        EXPECT(
            std::ranges::find(PlannedConsoles("swapforce"), GamePlatform::WiiU) == PlannedConsoles("swapforce").end());
    }

    // Imaginators, its other edition: the first one's look, keys, chests and cheats, its own update.
    {
        const GameInfo* wiiu = FindGame("imaginators_wiiu");
        EXPECT(wiiu != nullptr && wiiu->platform == GamePlatform::WiiU && wiiu->wiiu.size() == 2);
        EXPECT(datadir::GameFolderName("imaginators_wiiu") == "ImaginatorsWiiU");
        EXPECT(LauncherTheme::StyleOf("imaginators_wiiu").fill == LauncherTheme::ImaginatorsStyle.fill);
        EXPECT(LauncherTheme::StyleOf(nullptr).fill == LauncherTheme::Accent);
        EXPECT(GameKeys("imaginators_wiiu").data() == GameKeys("imaginators").data());
        EXPECT(ChestsOffered("imaginators_wiiu") && ChestKinds("imaginators_wiiu").size() == 9);
        EXPECT(CheatsOffered("imaginators_wiiu") == CheatsOffered("imaginators"));
        EXPECT(NightmareFromStartOffered("imaginators_wiiu") && !NightmareFromStartOffered("superchargers_wiiu"));
        EXPECT(wiiu != nullptr && UpdateAddsLevels(*wiiu) && !UpdateAddsLevels(*known));
        EXPECT(std::ranges::find(PlannedConsoles("imaginators"), GamePlatform::WiiU) ==
               PlannedConsoles("imaginators").end());
    }

    // Trap Team, whose achievements are the Xbox 360 edition's.
    {
        const GameInfo* wiiu = FindGame("trapteam_wiiu");
        EXPECT(wiiu != nullptr && HasUpdate(*wiiu) && SharesAchievements(*wiiu) && !UpdateAddsLevels(*wiiu));
        EXPECT(datadir::GameFolderName("trapteam_wiiu") == "TrapTeamWiiU");
        EXPECT(LauncherTheme::StyleOf("trapteam_wiiu").fill == LauncherTheme::TrapTeamStyle.fill);
        EXPECT(GameKeys("trapteam_wiiu").data() == GameKeys("trapteam").data());
        EXPECT(std::ranges::find(PlannedConsoles("trapteam"), GamePlatform::WiiU) == PlannedConsoles("trapteam").end());
    }

    // A game is one entry: the edition picked, else the one the player gave, else the first.
    for (const char* id : { "ssa", "superchargers", "imaginators" })
    {
        const GameInfo& first = *FindGame(id);
        const GameInfo* known = FindGame(std::string(id) + "_wiiu");
        const std::string name = GameName(id, GameNameForm::Short);
        EXPECT(GameTitle(first) == name + " (Xbox 360)" && GameTitle(*known) == name + " (Wii U)");
        EXPECT(GameTitle(*FindGame("racing")) == "SuperChargers Racing (Wii)");
        auto entry = [&](const LauncherConfig& config) {
            std::string ids;
            for (const LauncherGameEntry& each : LauncherGameCatalog(config))
                if (each.name == name)
                    ids += each.id;
            return ids;
        };
        LauncherConfig given;
        EXPECT(Editions(*known, given).size() == (first.id == std::string_view("ssa") ? 3 : 2) &&
               Editions(first, given) == Editions(*known, given));
        EXPECT(Editions(*FindGame("giants"), given).size() == 2);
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
