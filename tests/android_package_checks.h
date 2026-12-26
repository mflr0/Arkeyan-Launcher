#pragma once

#include "launcher/android_package.h"
#include "miniz.h"

// An Android game's file (launcher/android_package.h), with invented packages and an invented game.
inline void AndroidPackageChecks(const std::filesystem::path& scratch)
{
    namespace fs = std::filesystem;
    using enum GameSourceStatus;
    const fs::path root = scratch / "android-package";
    fs::create_directories(root);

    using Files = std::vector<std::pair<std::string, std::vector<uint8_t>>>;
    auto zip = [&](const fs::path& path, const Files& files, mz_uint level) {
        mz_zip_archive archive{};
        void* bytes = nullptr;
        size_t size = 0;
        bool ok = mz_zip_writer_init_heap(&archive, 0, 1 << 16) != MZ_FALSE;
        for (const auto& [name, data] : files)
            ok = ok && mz_zip_writer_add_mem(&archive, name.c_str(), data.data(), data.size(), level) != MZ_FALSE;
        ok = ok && mz_zip_writer_finalize_heap_archive(&archive, &bytes, &size) != MZ_FALSE;
        EXPECT(ok);
        WriteFile(path, std::vector<uint8_t>(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size));
        mz_free(bytes);
        mz_zip_writer_end(&archive);
    };
    zip(root / "inner.apk", { { "AndroidManifest.xml", RandomBytes(100) } }, 0);
    std::ifstream in(root / "inner.apk", std::ios::binary);
    const std::vector<uint8_t> apk{ std::istreambuf_iterator<char>(in), {} };
    in.close();
    const std::vector<uint8_t> data = RandomBytes(3 << 20);
    const std::string apkHash = Sha256Hex(apk), dataHash = Sha256Hex(data);
    const AndroidRelease release = { "1.0", "org.example.phone", apkHash.c_str(), "main.1.org.example.phone.obb",
        dataHash.c_str() };
    const GameInfo game{ "phone", "Invented Phone Game", {}, "Phone", nullptr, GamePlatform::Android, nullptr,
        &release };
    const std::string dataEntry = std::string("Android/obb/org.example.phone/") + release.data;

    // The whole file, its entries stored or compressed.
    for (mz_uint level : { 0u, 6u })
    {
        const std::string path = datadir::Text(root / (level == 0 ? "good.xapk" : "Compressed.XAPK"));
        zip(datadir::FromText(path),
            { { "icon.png", RandomBytes(10) }, { "org.example.phone.apk", apk }, { dataEntry, data } }, level);
        const GameSourceCheck check = CheckGameSource(path, game);
        EXPECT(check.status == Ok && check.xexSha256 == "apk-" + apkHash);
        std::atomic<uint64_t> done{ 0 }, total{ 0 };
        const disccheck::Digest digest = disccheck::ComputeDigest(path, &done, &total);
        EXPECT(digest.outcome == disccheck::Digest::Outcome::Done && digest.sha256 == dataHash && done == data.size() &&
               total == data.size());
        const disccheck::Result result = disccheck::Compare(game, check.xexSha256, digest);
        EXPECT(result.verdict == disccheck::Verdict::Matches && result.edition == "1.0" && !result.disc);
        const std::atomic<bool> cancel{ true };
        EXPECT(
            disccheck::ComputeDigest(path, nullptr, nullptr, &cancel).outcome == disccheck::Digest::Outcome::Cancelled);
        // A console game's page says whose file it is only when it knows that game.
        EXPECT(CheckGameSource(path, *FindGame("ssa")).status == NotXboxDisc);
        EXPECT(CheckGameSource(path, *FindGame("racing")).status == NotXboxDisc);
    }

    // The .apk alone, then with its data beside it.
    fs::create_directories(root / "pair");
    WriteFile(root / "pair" / "game.apk", apk);
    const std::string pair = datadir::Text(root / "pair" / "game.apk");
    EXPECT(CheckGameSource(pair, game).status == Damaged);
    WriteFile(root / "pair" / release.data, data);
    EXPECT(CheckGameSource(pair, game).status == Ok);
    EXPECT(disccheck::ComputeDigest(pair).sha256 == dataHash);

    // Its data damaged, missing, or the file cut short.
    std::vector<uint8_t> changed = data;
    changed[12345] ^= 1;
    zip(root / "changed.xapk", { { "a.apk", apk }, { dataEntry, changed } }, 0);
    const std::string damaged = datadir::Text(root / "changed.xapk");
    EXPECT(CheckGameSource(damaged, game).status == Ok);
    const disccheck::Result differs = disccheck::Compare(game, "apk-" + apkHash, disccheck::ComputeDigest(damaged));
    EXPECT(differs.verdict == disccheck::Verdict::Differs && disccheck::Damaged(differs.verdict) &&
           disccheck::ResultText(differs) == "This file is damaged.");
    zip(root / "nodata.xapk", { { "a.apk", apk } }, 0);
    EXPECT(CheckGameSource(datadir::Text(root / "nodata.xapk"), game).status == Damaged);
    fs::copy_file(root / "good.xapk", root / "short.xapk", fs::copy_options::overwrite_existing);
    fs::resize_file(root / "short.xapk", fs::file_size(root / "short.xapk") / 2);
    EXPECT(CheckGameSource(datadir::Text(root / "short.xapk"), game).status == Damaged);

    // Another release of it, another app, a zip that is neither, a console disc, a folder, nothing.
    std::vector<uint8_t> other = apk;
    other.push_back(0);
    zip(root / "other.xapk", { { "org.example.phone.apk", other }, { dataEntry, data } }, 0);
    const GameSourceCheck version = CheckGameSource(datadir::Text(root / "other.xapk"), game);
    EXPECT(version.status == WrongVersion && version.discDetails.find(Sha256Hex(other)) != std::string::npos &&
           version.discDetails.find(datadir::Text(root)) == std::string::npos);
    zip(root / "app.xapk", { { "org.other.apk", other } }, 0);
    EXPECT(CheckGameSource(datadir::Text(root / "app.xapk"), game).status == NotXboxDisc);
    WriteDiscImage(root / "xbox.iso", "default.xex", FakeXex(0x415608AB, 0x53CE7B97, 2));
    const GameSourceCheck xbox = CheckGameSource(datadir::Text(root / "xbox.iso"), game);
    EXPECT(xbox.status == WrongGame && xbox.otherGame == "ssa");
    WriteFile(root / "notes.txt", RandomBytes(4096));
    EXPECT(CheckGameSource(datadir::Text(root / "notes.txt"), game).status == NotXboxDisc);
    EXPECT(CheckGameSource(datadir::Text(root), game).status == Folder);
    EXPECT(CheckGameSource(datadir::Text(root / "absent.xapk"), game).status == NotFound);

    // A phone game of the table, named by its package whatever the release: its own page is offered, in a folder too.
    for (const GameInfo& known : g_games)
    {
        if (known.android == nullptr)
            continue;
        EXPECT(known.platform == GamePlatform::Android && std::string(known.android->apkSha256).size() == 64 &&
               std::string(known.android->dataSha256).size() == 64 &&
               std::string(known.android->data).find(known.android->package) != std::string::npos);
        const fs::path folder = root / known.id;
        fs::create_directories(folder);
        zip(folder / "game.xapk", { { std::string(known.android->package) + ".apk", other } }, 0);
        const GameSourceCheck wrong = CheckGameSource(datadir::Text(folder / "game.xapk"), *FindGame("ssa"));
        EXPECT(wrong.status == WrongGame && wrong.otherGame == known.id);
        const std::vector<FoundDisc> found = FindDiscs(datadir::Text(folder));
        EXPECT(found.size() == 1 && found[0].game == known.id);
        const InstallChecklist list = MakeInstallChecklist({}, 0, known.id);
        EXPECT(std::none_of(list.rows.begin(), list.rows.end(),
            [](const auto& row) { return row.id == "shaders" || row.id == "movies"; }));
    }
    EXPECT(IsDiscImage("games/Game.XAPK", {}) && !IsDiscImage("Battlegrounds/game-files/main.1.obb", {}));

    // Its pictures: an archive inside the data file, found by the end of its path.
    const art::Disc files = androidpackage::ReadData(datadir::Text(root / "good.xapk"));
    EXPECT(files.size("archives\\Game.iga") == 0); // invented data holds no archive
    // A Unity game's data file is a zip of its own, read in place inside the package.
    zip(root / "unity.obb", { { "assets/bin/Data/level0", RandomBytes(300) }, { "assets/bin/Data/shared", other } }, 6);
    std::ifstream obbIn(root / "unity.obb", std::ios::binary);
    const std::vector<uint8_t> obb{ std::istreambuf_iterator<char>(obbIn), {} };
    obbIn.close();
    zip(root / "unity.xapk", { { "org.example.phone.apk", apk }, { dataEntry, obb } }, 0);
    const art::Disc unity = androidpackage::ReadData(datadir::Text(root / "unity.xapk"));
    std::vector<uint8_t> shared(other.size());
    EXPECT(unity.size("assets/bin/Data/shared") == other.size() &&
           unity.read("assets/bin/Data/shared", 0, shared.size(), shared.data()) && shared == other &&
           unity.size("assets/bin/Data/absent") == 0);
    printf("Android packages: whole, compressed, paired, damaged, cut, other release and other app checked\n");
}
