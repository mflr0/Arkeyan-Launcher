// Files of the consoles the launcher cannot play yet (launcher issue #165): each is recognised by its header and named.
// Synthetic files only: the tables of each format around an invented title, no game data.
static void ConsoleFileChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    using enum GamePlatform;
    using Data = std::vector<uint8_t>;
    const fs::path root = scratch / fs::path(u8"consoles é™");
    fs::remove_all(root);
    fs::create_directories(root);
    auto text = [](Data& data, size_t at, std::string_view value) {
        data.resize(std::max(data.size(), at + value.size()));
        std::copy(value.begin(), value.end(), data.begin() + ptrdiff_t(at));
    };
    auto le32 = [](Data& data, size_t at, uint32_t value) {
        data.resize(std::max(data.size(), at + 4));
        for (int i = 0; i < 4; i++)
            data[at + size_t(i)] = uint8_t(value >> (8 * i));
    };
    auto be32 = [&](Data& data, size_t at, uint32_t value) { le32(data, at, SDL_Swap32(value)); };
    auto put = [](Data& data, size_t at, const Data& part) {
        data.resize(std::max(data.size(), at + part.size()));
        std::copy(part.begin(), part.end(), data.begin() + ptrdiff_t(at));
    };
    // What a file is, and that no cut of it is read past its end or taken for a playable one.
    auto given = [&](const char* name, const Data& data) {
        for (size_t cut = 0; cut < data.size(); cut += std::max<size_t>(data.size() / 40, 1))
        {
            WriteFile(root / "cut", Data(data.begin(), data.begin() + ptrdiff_t(cut)));
            const auto part = ReadConsoleFile(datadir::Text(root / "cut"));
            EXPECT(!part || part->game == nullptr || part->game->platform != WiiU);
        }
        WriteFile(root / name, data);
        return datadir::Text(root / name);
    };
    auto is = [](const std::string& path, GamePlatform platform, const char* id) {
        const auto file = ReadConsoleFile(path);
        return file && file->platform == platform &&
               (id == nullptr ? file->game == nullptr : file->game == FindGame(id));
    };

    auto sfo = [&](std::string_view title) {
        Data data;
        text(data, 0, std::string_view("\0PSF", 4));
        le32(data, 0x08, 0x34); // the keys, the values, how many
        le32(data, 0x0C, 0x50);
        le32(data, 0x10, 2);
        le32(data, 0x14, 0x02040000); // the key's offset, its type
        le32(data, 0x18, 3);
        le32(data, 0x24, 0x02040009);
        le32(data, 0x28, uint32_t(title.size() + 1));
        le32(data, 0x30, 8);
        text(data, 0x34, std::string_view("CATEGORY\0TITLE\0", 15));
        text(data, 0x50, "DG");
        text(data, 0x58, title);
        data.push_back(0);
        return data;
    };
    // PS3: a disc image, a folder, a package (its title is encrypted).
    Data disc;
    auto record = [&](size_t at, uint32_t sector, uint32_t size, std::string_view name) {
        const uint8_t length = uint8_t(33 + name.size() + (name.size() + 1) % 2);
        disc.resize(std::max(disc.size(), at + length));
        disc[at] = length;
        le32(disc, at + 2, sector);
        le32(disc, at + 10, size);
        disc[at + 32] = uint8_t(name.size());
        text(disc, at + 33, name);
        return at + length;
    };
    text(disc, 16 * 2048, "\1CD001");
    record(16 * 2048 + 156, 18, 4096, std::string_view("\0", 1));
    record(18 * 2048, 18, 4096, std::string_view("\0", 1));
    record(19 * 2048, 20, 2048, "PS3_GAME"); // the folder's second sector
    record(record(20 * 2048, 22, 9, "ICON0.PNG;1"), 21, 0x80, "PARAM.SFO;1");
    put(disc, 21 * 2048, sfo("Skylanders Giants"));
    disc.resize(23 * 2048);
    const std::string ps3 = given("a.iso", disc);
    EXPECT(is(ps3, PS3, "giants") && NotPlayableText(ps3) == "Giants on PS3 isn't playable yet");
    put(disc, 21 * 2048, sfo("Another game"));
    const std::string another = given("b.iso", disc);
    EXPECT(is(another, PS3, nullptr) && NotPlayableText(another) == "The launcher can't play this PS3 game");
    fs::create_directories(root / "ps3" / "PS3_GAME");
    WriteFile(root / "ps3" / "PS3_GAME" / "PARAM.SFO", sfo("Skylanders: Spyro's Adventure\xE2\x84\xA2"));
    EXPECT(is(datadir::Text(root / "ps3"), PS3, "ssa") && is(datadir::Text(root / "ps3" / "PS3_GAME"), PS3, "ssa"));
    Data package;
    text(package, 0, "\x7FPKG");
    EXPECT(is(given("ps3.pkg", package), PS3, nullptr));

    // PS4: a package, a folder.
    Data ps4;
    text(ps4, 0,
        "\x7F"
        "CNT");
    be32(ps4, 0x10, 2);
    be32(ps4, 0x18, 0x80);
    be32(ps4, 0x80, 0x10);
    be32(ps4, 0xA0, 0x1000);
    be32(ps4, 0xB0, 0x100);
    be32(ps4, 0xB4, 0x80);
    put(ps4, 0x100, sfo("Skylanders\xC2\xAE Imaginators"));
    EXPECT(is(given("ps4.pkg", ps4), PS4, "imaginators"));
    be32(ps4, 0x10, 0xFFFFFFFF); // tables that lie
    be32(ps4, 0x18, 0xFFFFFFF0);
    EXPECT(is(given("ps4 bad.pkg", ps4), PS4, nullptr));
    fs::create_directories(root / "ps4" / "sce_sys");
    WriteFile(root / "ps4" / "sce_sys" / "param.sfo", sfo("Skylanders SWAP Force"));
    EXPECT(is(datadir::Text(root / "ps4"), PS4, "swapforce"));

    // 3DS: a cartridge, a program alone, an installable title; an encrypted one names no game.
    Data program;
    text(program, 0x100, "NCCH");
    le32(program, 0x1A0, 2);
    text(program, 0x400, ".code");
    text(program, 0x410, "icon");
    le32(program, 0x418, 0x40);
    text(program, 0x640, "SMDH");
    const std::string_view title = "Skylanders SuperChargers Racing";
    for (size_t i = 0; i < title.size(); i++)
        text(program, 0x640 + 8 + 0x200 + i * 2, title.substr(i, 1)); // English is the second language
    program.resize(0x640 + 0x2008);
    Data cartridge;
    text(cartridge, 0x100, "NCSD");
    le32(cartridge, 0x120, 0x20);
    put(cartridge, 0x4000, program);
    Data installable;
    le32(installable, 0x00, 0x2020);
    le32(installable, 0x08, 0xA00);
    le32(installable, 0x0C, 0x350);
    le32(installable, 0x10, 0xB34);
    put(installable, 0x2040 + 0xA00 + 0x380 + 0xB40, program);
    const std::string n3ds = given("a.3ds", cartridge);
    EXPECT(is(n3ds, N3DS, "racing") && !NotPlayableText(n3ds).empty());
    EXPECT(is(given("a.cxi", program), N3DS, "racing") && is(given("a.cia", installable), N3DS, "racing"));
    // Spyro's Adventure: its short title is only "Skylanders", its long one names the game.
    Data spyro = program;
    auto utf16 = [&](size_t at, std::string_view value) {
        std::fill_n(spyro.begin() + ptrdiff_t(at), 0x80, '\0');
        for (size_t i = 0; i < value.size(); i++)
            text(spyro, at + i * 2, value.substr(i, 1));
    };
    utf16(0x640 + 8 + 0x200, "Skylanders");
    utf16(0x640 + 8 + 0x200 + 0x80, "Skylanders\nSpyro's Adventure");
    EXPECT(is(given("spyro.cxi", spyro), N3DS, "ssa"));
    text(cartridge, 0x4410, "\x9A\x01\x02\x03");
    EXPECT(is(given("encrypted.3ds", cartridge), N3DS, nullptr));

    // Wii: every kind of image. The Racing game is played, from an .rvz only.
    Data wii;
    text(wii, 0, "SKYP52");
    be32(wii, 0x18, 0x5D1C9EA3);
    text(wii, 0x20, "Skylanders Giants");
    wii.resize(0x80);
    Data wbfs, rvz;
    text(wbfs, 0, "WBFS");
    wbfs.resize(0x200);
    wbfs[8] = 9;
    put(wbfs, 0x200, wii);
    text(rvz, 0, "RVZ\1");
    put(rvz, 0x58, wii);
    EXPECT(is(given("wii.iso", wii), Wii, "giants") && is(given("wii.wbfs", wbfs), Wii, "giants"));
    const std::string giants = given("wii.rvz", rvz);
    EXPECT(is(giants, Wii, "giants") && NotPlayableText(giants) == "Giants on Wii isn't playable yet");
    for (Data* image : { &wii, &rvz })
        text(*image, (image == &rvz ? 0x58 : 0) + 0x20, "Skylanders Superchargers Racing");
    EXPECT(NotPlayableText(given("racing.rvz", rvz)).empty());
    EXPECT(NotPlayableText(given("racing.iso", wii)) == "Choose a Wii disc image (.rvz).");

    // Wii U: a game no kit builds yet, one it does build, another region's, an encrypted disc.
    auto wiiu = [&](const char* folder, const std::string& id, const std::string& name) {
        fs::create_directories(root / folder / "code");
        fs::create_directories(root / folder / "content");
        fs::create_directories(root / folder / "meta");
        std::ofstream(root / folder / "code" / "app.xml")
            << "<app><title_id type=\"hexBinary\" length=\"8\">" << id
            << "</title_id><title_version type=\"hexBinary\" length=\"2\">0001</title_version></app>";
        std::ofstream(root / folder / "meta" / "meta.xml", std::ios::binary)
            << "<menu><longname_en type=\"string\" length=\"512\">" << name << "</longname_en></menu>";
        return datadir::Text(root / folder);
    };
    EXPECT(NotPlayableText(wiiu("trap", "0005000010181F00", "Skylanders Trap Team")) ==
           "Trap Team on Wii U isn't playable yet");
    EXPECT(is(wiiu("japan", "0005000010999900", "スカイランダーズ"), WiiU, "ssa"));
    EXPECT(NotPlayableText(wiiu("known", "00050000101BFC00", "Skylanders SuperChargers")).empty());
    EXPECT(NotPlayableText(wiiu("region", "00050000101BFD00", "Skylanders SuperChargers")) ==
           "This disc edition isn't supported yet. Choose another edition.");
    WriteFile(root / "damaged.wua", Data(4096, 1));
    EXPECT(!ReadConsoleFile(datadir::Text(root / "damaged.wua")));
    EXPECT(NotPlayableText(datadir::Text(root / "damaged.wua")) == "This file is damaged.");
    fs::remove_all(root / "known" / "meta"); // a dump without its texts still is the game
    EXPECT(NotPlayableText(datadir::Text(root / "known")).empty());
    Data wux;
    text(wux, 0, "WUX0");
    EXPECT(NotPlayableText(given("disc.wux", wux)) ==
           "This Wii U disc image is encrypted. Choose a .wua or the game's decrypted folder.");

    // The dialog of an edition offers its own console's files only, and only those that install.
    for (const auto& [platform, own] : { std::pair(GamePlatform::Xbox360, "iso"), std::pair(GamePlatform::Wii, "rvz"),
             std::pair(GamePlatform::WiiU, "wua"), std::pair(GamePlatform::N3DS, "3ds;cci;cia;cxi"),
             std::pair(GamePlatform::Android, "xapk;apk") })
        EXPECT(std::string_view(FileTypesOf(platform).extensions) == own);

    // An Xbox 360 disc, and what is no game at all, are the disc check's to judge.
    WriteDiscImage(root / "xbox.iso", "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2));
    EXPECT(!ReadConsoleFile(datadir::Text(root / "xbox.iso")));
    EXPECT(!ReadConsoleFile(given("notes.txt", Data(4096, 'x'))) && !ReadConsoleFile(datadir::Text(root)) &&
           !ReadConsoleFile(datadir::Text(root / "gone")));

    // The version's label, and the consoles still to come: never one the launcher plays.
    EXPECT(VersionLabel(*FindGame("ssa"), "0.2.8") == "360-0.2.8" && VersionLabel(*FindGame("ssa"), "").empty());
    EXPECT(VersionLabel(*FindGame("superchargers_wiiu"), "0.1.0") == "WiiU-0.1.0" &&
           VersionLabel(*FindGame("racing"), "0.1.0") == "Wii-0.1.0" &&
           VersionLabel(*FindGame("lostislands"), "0.1.0") == "Android-0.1.0");
    for (const GameInfo& game : g_games)
        for (const GamePlatform planned : PlannedConsoles(game.editionOf != nullptr ? game.editionOf : game.id))
            EXPECT(planned != game.platform);
}
