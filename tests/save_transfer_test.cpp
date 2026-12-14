// Export and import of the saves (src/launcher/save_transfer.h) on stand-in folders: a round trip that makes the saves
// exactly the file's, one game or several, the backup kept first, a running game refusing the whole import, and files that
// are not saves files (no manifest, a newer format, names that leave the folder, not a zip). Scratch folders only.
#include "launcher/save_transfer.h"
#include "shared/collection/save_backup.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <miniz.h>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL save_transfer_test line %d: %s\n", __LINE__, #condition);                            \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    namespace fs = std::filesystem;

    void Write(const fs::path& path, const std::string& text)
    {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    // A zip made by hand: each entry's name and bytes.
    void Zip(const fs::path& zip, const std::vector<std::pair<std::string, std::string>>& entries)
    {
        mz_zip_archive archive{};
        mz_zip_writer_init_heap(&archive, 0, 4096);
        for (const auto& [name, bytes] : entries)
            mz_zip_writer_add_mem(&archive, name.c_str(), bytes.data(), bytes.size(), MZ_DEFAULT_COMPRESSION);
        void* buffer = nullptr;
        size_t size = 0;
        mz_zip_writer_finalize_heap_archive(&archive, &buffer, &size);
        mz_zip_writer_end(&archive);
        std::ofstream(zip, std::ios::binary | std::ios::trunc)
            .write(static_cast<const char*>(buffer), std::streamsize(size));
        mz_free(buffer);
    }

    savetransfer::GameSaves Game(const fs::path& root, const char* id, const char* folder)
    {
        return { id, root / folder / "saves", root / folder };
    }
}

int SaveTransferChecks(const fs::path& scratch)
{
    const fs::path root = scratch / "save-transfer";
    fs::remove_all(root);
    const fs::path player = root / "player";
    const savetransfer::GameSaves ssa = Game(player, "ssa", "SSA"), giants = Game(player, "giants", "Giants"),
                                  trapteam = Game(player, "trapteam", "TrapTeam");
    const fs::path ssaSlot = ssa.saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT";
    const fs::path giantsNand = giants.saves / "nand" / "PROFILE";
    Write(ssaSlot, "ssa slot one");
    Write(ssa.saves / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT.savetmp", "a write in flight");
    Write(ssa.progress / "achievements.txt", "ssa unlocks");
    Write(ssa.progress / "playtime.txt", "ssa time");
    Write(ssa.progress / "portal.txt", "seats: not a save");
    Write(giantsNand, "giants profile");

    // Nothing to export: said, no file.
    const fs::path zip = root / "saves.zip";
    EXPECT(!savetransfer::HasSaves(trapteam));
    EXPECT(savetransfer::Export({ trapteam }, zip, "E000000000000001") == "No saves to export yet");
    EXPECT(!fs::exists(zip));

    // Refused while a game runs.
    savebackup::SetGameRunning(true, giants.saves);
    EXPECT(savetransfer::Export({ ssa, giants }, zip, "E000000000000001") == "Quit the game first");
    savebackup::SetGameRunning(false, giants.saves);
    // And while another holds the saves' lock (a game before its marker, a restore): no file, the lock let go after.
    {
        savebackup::SavesLock held;
        EXPECT(held.Acquire(giants.saves));
        EXPECT(savetransfer::Export({ ssa, giants }, zip, "E000000000000001") == "Quit the game first");
    }
    EXPECT(!fs::exists(zip));

    EXPECT(savetransfer::HasSaves(ssa) && savetransfer::HasSaves(giants));
    EXPECT(savetransfer::Export({ ssa, giants, trapteam }, zip, "E000000000000001").empty());
    EXPECT(fs::is_regular_file(zip));

    // Later changes on this computer: slot 1 rewritten, a slot 2, no play time, Giants changed.
    const fs::path ssaSlot2 = ssa.saves / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT";
    Write(ssaSlot, "ssa slot one, later");
    Write(ssaSlot2, "ssa slot two");
    fs::remove(ssa.progress / "playtime.txt");
    Write(giantsNand, "giants profile, later");

    // The file: its games and profile; only saves were taken.
    const fs::path unpack = root / "unpack";
    savetransfer::Opened opened = savetransfer::Open(zip, unpack);
    EXPECT(opened.error.empty());
    EXPECT(opened.xuid == "E000000000000001");
    EXPECT(opened.games == std::vector<std::string>({ "ssa", "giants" }));
    EXPECT(!fs::exists(unpack / "ssa" / "saves" / "00000002" / "Skylanders - Slot 1" / "SLOT.DAT.savetmp"));
    EXPECT(!fs::exists(unpack / "ssa" / "portal.txt"));

    // A game the file does not hold.
    std::vector<std::string> done;
    EXPECT(savetransfer::Import(opened, { trapteam }, done) == "This file has no saves of Trap Team" && done.empty());

    // One game: its saves become the file's exactly, the other game's stay.
    EXPECT(savetransfer::Import(opened, { ssa }, done).empty());
    EXPECT(done == std::vector<std::string>({ "ssa" }));
    EXPECT(Read(ssaSlot) == "ssa slot one" && !fs::exists(ssaSlot2));
    EXPECT(Read(ssa.progress / "playtime.txt") == "ssa time");
    EXPECT(Read(ssa.progress / "portal.txt") == "seats: not a save");
    EXPECT(Read(giantsNand) == "giants profile, later");
    // What was there is the newest backup, progress included.
    const std::vector<savebackup::Entry> backups = savebackup::List(ssa.saves);
    EXPECT(!backups.empty());
    if (!backups.empty())
    {
        const fs::path kept = savebackup::BackupRoot(ssa.saves) / backups.front().stamp;
        EXPECT(Read(kept / "00000002" / "Skylanders - Slot 2" / "SLOT.DAT") == "ssa slot two");
        EXPECT(!fs::exists(kept / savebackup::ProgressBackup / "playtime.txt"));
        EXPECT(Read(kept / savebackup::ProgressBackup / "achievements.txt") == "ssa unlocks");
    }

    // Every game: refused whole while one of them runs, then done.
    savebackup::SetGameRunning(true, giants.saves);
    done.clear();
    EXPECT(savetransfer::Import(opened, { ssa, giants, trapteam }, done) == "Quit Giants before importing saves");
    EXPECT(done.empty() && Read(giantsNand) == "giants profile, later");
    savebackup::SetGameRunning(false, giants.saves);
    EXPECT(savetransfer::Import(opened, { ssa, giants, trapteam }, done).empty());
    EXPECT(done == std::vector<std::string>({ "ssa", "giants" }));
    EXPECT(Read(giantsNand) == "giants profile");
    EXPECT(!fs::exists(trapteam.saves));

    // Into a computer that never ran the game: its folders are made.
    const savetransfer::GameSaves fresh = Game(root / "other", "giants", "Giants");
    done.clear();
    EXPECT(savetransfer::Import(opened, { fresh }, done).empty() &&
           Read(fresh.saves / "nand" / "PROFILE") == "giants profile");

    // Files that are not saves files.
    const fs::path bad = root / "bad.zip";
    Write(bad, "not a zip at all");
    EXPECT(savetransfer::Open(bad, unpack).error == "This isn't a saves file");
    Zip(bad, { { "ssa/saves/GLOBAL.DAT", "x" } });
    EXPECT(savetransfer::Open(bad, unpack).error == "This isn't a saves file");
    Zip(bad, { { "arkeyan-saves.ini", "format=2\ngames=ssa\n" }, { "ssa/saves/GLOBAL.DAT", "x" } });
    EXPECT(savetransfer::Open(bad, unpack).error ==
           "This file comes from a newer launcher: update Arkeyan Launcher first");
    Zip(bad, { { "arkeyan-saves.ini", "format=1\r\ngames=nogame\r\n" } });
    EXPECT(savetransfer::Open(bad, unpack).error == "This isn't a saves file");
    EXPECT(savetransfer::Open(root / "missing.zip", unpack).error == "Couldn't read the file");

    // Names that leave the folder, or are not a game's saves, are never unpacked.
    Zip(bad, { { "arkeyan-saves.ini", "format=1\r\nxuid=E0000000000000AB\r\ngames=ssa\r\n" },
                 { "ssa/saves/../../../escaped.txt", "x" }, { "../escaped.txt", "x" }, { "ssa/../escaped.txt", "x" },
                 { "/escaped.txt", "x" }, { "ssa/saves/C:/escaped.txt", "x" }, { "ssa/other.txt", "x" },
                 { "ssa/saves/GLOBAL.DAT", "global" } });
    opened = savetransfer::Open(bad, unpack);
    EXPECT(opened.error.empty() && opened.xuid == "E0000000000000AB");
    EXPECT(Read(unpack / "ssa" / "saves" / "GLOBAL.DAT") == "global");
    EXPECT(!fs::exists(unpack / "ssa" / "other.txt"));
    EXPECT(!fs::exists(root / "escaped.txt") && !fs::exists(scratch / "escaped.txt") &&
           !fs::exists(unpack / "escaped.txt"));

    fs::remove_all(root);
    printf("Save transfer: %d failures\n", g_failures);
    return g_failures;
}
