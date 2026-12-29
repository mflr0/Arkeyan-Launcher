// The five 3DS games (launcher issue #224) from the player's own file, read where it is: the check, the build's identity,
// the builder's arguments, what the game reads, and its keys. Synthetic files only: the product codes are the games', the programs invented.
static std::vector<uint8_t> CtrFile(const char* product, bool encrypted = false)
{
    std::vector<uint8_t> file(0x6000);
    auto put = [&](size_t at, uint32_t value) {
        for (size_t i = 0; i < 4; i++)
            file[at + i] = uint8_t(value >> (8 * i));
    };
    auto text = [&](size_t at, const char* value) { memcpy(file.data() + at, value, strlen(value)); };
    constexpr size_t Program = 0x4000; // a cartridge's first content
    text(0x100, "NCSD");
    put(0x120, Program / 0x200);
    put(0x124, 16);
    text(Program + 0x100, "NCCH");
    text(Program + 0x150, product);
    put(Program + 0x180, 0x400); // the extended header's size
    file[Program + 0x18D] = 2;
    file[Program + 0x18F] = encrypted ? 0 : 4;
    put(Program + 0x210, 0x100000);
    put(Program + 0x214, 1);
    put(Program + 0x218, 4);
    put(Program + 0x1A0, 5); // ExeFS: one file, .code
    put(Program + 0x1A4, 9);
    text(Program + 0xA00, ".code");
    put(Program + 0xA0C, 0x1000);
    text(Program + 0xC00, "TEST");
    return file;
}

static void CtrChecks(const std::filesystem::path& root, const std::string& self)
{
    namespace fs = std::filesystem;
    using enum GameSourceStatus;
    struct Entry
    {
        const char *id, *folder, *first, *product;
    };
    const Entry entries[] = {
        { "ssa_3ds", "SSA3DS", "ssa", "CTR-P-ASPP" },
        { "giants_3ds", "Giants3DS", "giants", "CTR-P-AG6P" },
        { "swapforce_3ds", "SwapForce3DS", "swapforce", "CTR-P-BSFP" },
        { "trapteam_3ds", "TrapTeam3DS", "trapteam", "CTR-P-BS9P" },
        { "racing_3ds", "Racing3DS", "racing", "CTR-P-BL5P" },
    };
    std::vector<uint8_t> code(0x1000);
    memcpy(code.data(), "TEST", 4);
    const std::string known = Sha256Hex(code);
    fs::remove_all(root);
    fs::create_directories(root);
    const auto originalKit = InstallKitIn(LAUNCHER_FAKE_KIT);
    EXPECT(originalKit.has_value());
    for (const Entry& entry : entries)
    {
        const GameInfo* game = FindGame(entry.id);
        EXPECT(game != nullptr && game->platform == GamePlatform::N3DS);
        if (game == nullptr)
            continue;
        EXPECT(datadir::GameFolderName(entry.id) == entry.folder && FirstEdition(*game) == entry.first);
        EXPECT(LauncherTheme::StyleOf(entry.id).fill == LauncherTheme::StyleOf(entry.first).fill);
        EXPECT(GameTitle(*game) == std::string(GameName(entry.first, GameNameForm::Short)) + " (3DS)");
        EXPECT(Editions(*FindGame(entry.first), {}).back() == game);
        EXPECT(
            std::ranges::find(PlannedConsoles(entry.first), GamePlatform::N3DS) == PlannedConsoles(entry.first).end());
        const LauncherConfig picked{ { entry.first, { { "edition", entry.id } } } };
        EXPECT(&ShownEdition(*FindGame(entry.first), picked) == game);
        // Its own keys and its own 60 images per second; nothing it does not have.
        EXPECT(GameKeys(entry.id).size() == GameKeys("ssa_3ds").size() && !GameKeys(entry.id).empty());
        EXPECT(MadeForSixty(entry.id) && !FrameRateOffered(entry.id) && CheatsOffered(entry.id) == 0);
        EXPECT(!SharesAchievements(*game) && !ChestsOffered(entry.id) && !NightmareFromStartOffered(entry.id));

        const fs::path folder = root / entry.folder, files = folder / fs::path(u8"é");
        const fs::path file = files / "game.3ds";
        fs::create_directories(files);
        WriteFile(file, CtrFile(entry.product));
        const std::string path = datadir::Text(file);
        GameInfo made = *game;
        made.ctrCodeSha256 = known.c_str();
        const GameSourceCheck check = CheckGameSource(path, made);
        EXPECT(check.status == Ok && check.xexSha256 == "ctr-" + known && !check.untested && check.discDetails.empty());
        EXPECT(VersionText(made, check) == "Europe" && CtrGameOfFile(path) == game && NotPlayableText(path).empty());
        EXPECT(!disccheck::Damaged(disccheck::Compare(made, check.xexSha256, {}).verdict)); // else Install stays greyed
        const auto found = FindDiscs(datadir::Text(files));
        EXPECT(found.size() == 1 && found[0].game == entry.id);
        if (!originalKit)
            continue;

        // The builder gets the player's file itself, and so does the game.
        const fs::path tools = folder / "kit", out = folder / "built";
        fs::create_directories(tools);
        fs::copy_file(originalKit->builder, tools / originalKit->builder.filename());
        std::ofstream(tools / "kit.txt") << "version=0.0\nbuild=ctr-test\ngames=" << entry.id << "\n";
        const auto kit = InstallKitIn(tools);
        EXPECT(kit.has_value() && kit->Builds(entry.id));
        std::string runtime = game->runtime;
#if defined(_WIN32)
        runtime += ".exe";
#endif
        TestSetEnv("FAKE_ARKEYAN_BUILDER_DELAY", "0");
        TestSetEnv("FAKE_ARKEYAN_BUILDER_RUNTIME", runtime.c_str());
        GameInstaller installer;
        EXPECT(installer.Start(kit, path, out));
        for (const uint64_t deadline = SDL_GetTicks() + 10000; installer.Running() && SDL_GetTicks() < deadline;)
            SDL_Delay(5);
        const InstallProgress built = installer.Snapshot();
        EXPECT(!installer.Running() && built.state == InstallProgress::State::Done);
        EXPECT(datadir::FromText(FindRuntimeInFolder(*game, out)) == datadir::FromText(built.runtime));
        EXPECT(ReadLogTail(out / "install.log").find("game.3ds") != std::string::npos);
        TestUnsetEnv("FAKE_ARKEYAN_BUILDER_RUNTIME");
        TestUnsetEnv("FAKE_ARKEYAN_BUILDER_DELAY");

        LauncherConfig config;
        config[entry.id]["iso"] = "synthetic.3ds";
        config[std::string(entry.id) + ".video"] = { { "screens", "swapped" }, { "inset_size", "40" } };
        const fs::path ini = folder / "launcher.ini";
        GameLaunch launch = PrepareGameLaunch(*game, config, ini.string(), self);
        EXPECT(launch.error.empty());
        LauncherConfig given = LoadLauncherConfig(ini.string());
        EXPECT(given[std::string(entry.id) + ".video"]["screens"] == "swapped" &&
               given[std::string(entry.id) + ".video"]["inset_size"] == "40");
        launch.variables.emplace_back("ARKEYAN_CTR_LAUNCH_CHECK", entry.id);
        GameSession session({ entry.id }, [](const std::string&) { return false; });
        std::string error;
        EXPECT(session.Start(entry.id, launch, "synthetic.3ds", error));
        std::optional<GameSession::Ended> ended;
        for (const uint64_t deadline = SDL_GetTicks() + 10000; !ended && SDL_GetTicks() < deadline; SDL_Delay(5))
            ended = session.Poll(SDL_GetTicks());
        EXPECT(ended && ended->ours && ended->exitCode == 0);
    }

    // Another region, and a program nobody tried: allowed, and said.
    const GameInfo& spyro = *FindGame("ssa_3ds");
    auto given = [&](const char* name, const std::vector<uint8_t>& bytes) {
        WriteFile(root / name, bytes);
        return datadir::Text(root / name);
    };
    const std::string america = given("america.CCI", CtrFile("CTR-P-ASPE"));
    const GameSourceCheck untested = CheckGameSource(america, spyro);
    EXPECT(untested.status == Ok && untested.untested && untested.xexSha256 == "ctr-" + known);
    EXPECT(VersionText(spyro, untested) == "North America, never tested");
    for (const std::string& part : { std::string("CTR-P-ASPE (North America)"), std::string("(ssa_3ds)"), known })
        EXPECT(untested.discDetails.find(part) != std::string::npos);
    EXPECT(untested.discDetails.find(datadir::Text(root)) == std::string::npos); // no path of the player's

    // Refused, each with its reason.
    const std::string encrypted = given("encrypted.3ds", CtrFile("CTR-P-ASPP", true));
    const char* const Encrypted = "This 3DS file is encrypted. Choose a decrypted copy.";
    EXPECT(CheckGameSource(encrypted, spyro).status == NotXboxDisc);
    EXPECT(CheckGameSource(encrypted, spyro).message == Encrypted && NotPlayableText(encrypted) == Encrypted);
    const GameSourceCheck other = CheckGameSource(given("giants.3ds", CtrFile("CTR-P-AG6P")), spyro);
    EXPECT(other.status == WrongGame && other.otherGame == "giants_3ds");
    const GameSourceCheck stranger = CheckGameSource(given("stranger.3ds", CtrFile("CTR-P-ZZZP")), spyro);
    EXPECT(stranger.status == WrongGame && stranger.otherGame.empty());
    std::vector<uint8_t> cut = CtrFile("CTR-P-ASPP");
    cut.resize(0x4C00);
    EXPECT(CheckGameSource(given("cut.3ds", cut), spyro).status == Damaged);
    EXPECT(CheckGameSource(given("text.3ds", { 'n', 'o' }), spyro).status == NotXboxDisc);
    EXPECT(CheckGameSource(given("dump.iso", CtrFile("CTR-P-ASPP")), spyro).status == NotXboxDisc);
    EXPECT(CheckGameSource(datadir::Text(root), spyro).status == NotXboxDisc);
    EXPECT(CheckGameSource(datadir::Text(root / "missing.3ds"), spyro).status == NotFound);
    // A 3DS file given to the Xbox 360 edition is named, so the launcher can switch.
    EXPECT(CheckGameSource(america, *FindGame("ssa")).otherGame == "ssa_3ds");

    InstallProgress failure;
    failure.error = "this 3DS game is not supported by this kit (product code CTR-P-ASPE)";
    EXPECT(UnsupportedVersion(failure));
    printf("3DS: five games checked, built and started from the player's file; other regions, encrypted and damaged "
           "files\n");
}
