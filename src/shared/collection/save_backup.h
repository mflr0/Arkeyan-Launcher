#pragma once

// Saves that cannot be lost: atomic save writes, the previous versions kept as backups, and restoring one of them.
// Shared by the game and Arkeyan Launcher (tools/sync_collection.sh, next to datadir); plain C++ and the C library only, so
// no SDL and no game data.
//
// Layout, for a saves folder <saves> (<root>/SSA/saves, or ARKEYAN_SAVE_DIR):
//
//   <saves>/<type>/<name>/GLOBAL.DAT   the game's saves, as the title writes them
//   <saves>-backup/<time>/GLOBAL.DAT   the previous version of every file the game overwrote, same relative paths
//   <saves>-backup/game.lock           the running game's process id (restoring is refused while it runs)
//   <saves>-backup/saves.lock          locked by the game, a restore or an import while it runs (SavesLock)
//   <saves>-backup/unsaved/<time>/...  a new version whose commit failed, never rotated (CommitFile)
//   <saves>-backup/restore.journal     a restore or an import under way (RecoverRestore)
//
// <time> is "YYYYMMDD-HHMMSS" in local time, with "-2", "-3"... when the same file changes twice in one second.
//
// Writing: the game writes a save file through CreateTemp(target), syncs it there and calls CommitFile(), which keeps
// the old file as a backup and renames the temporary over it. A write that is interrupted (crash, power loss, kill)
// leaves the old file exactly as it was; a half-written save can never be seen.
//
// Backups: the last 10, plus the newest one of each of the last 7 days (Rotate), and one log line per backup
// ("[saves] backup <time>") printed by the caller.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace savebackup
{
    // The game's saves folder: ARKEYAN_SAVE_DIR when set, else <root>/<Game>/saves. Empty when there is no data folder.
    std::filesystem::path Root(std::string_view game = "ssa");
    // "<saves>-backup" for a saves folder ("<root>/SSA/saves" -> "<root>/SSA/saves-backup"). Root() when `saveDir` is
    // empty.
    std::filesystem::path BackupRoot(const std::filesystem::path& saveDir = {});
    std::filesystem::path LockFile(const std::filesystem::path& saveDir = {});

    // A "<time>" for now, in local time.
    std::string Now();
    // True for the folder names Rotate and Restore accept: "YYYYMMDD-HHMMSS" and an optional "-<n>".
    bool IsStamp(std::string_view stamp);
    // True when backup `a` is newer than `b` (both IsStamp): the time, then the "-<n>" suffix as a number.
    bool NewerStamp(std::string_view a, std::string_view b);

    // --- Atomic files ------------------------------------------------------------------------------------------------
    //
    // A new, empty temporary sibling of `target`, "<name>.<pid>.<n>.savetmp" in the same folder (a rename never crosses
    // volumes), created by this call alone: another writer's temporary, a stale one or a link is never opened. Empty
    // when it cannot be created.
    std::filesystem::path CreateTemp(const std::filesystem::path& target);
    // Flushes `file` to the disk (fsync, F_FULLFSYNC on macOS; _commit on Windows).
    bool SyncFile(const std::filesystem::path& file);
    // The parent folder's entry for `file` goes to the disk too (POSIX; a no-op on Windows, where the rename is
    // MOVEFILE_WRITE_THROUGH).
    bool SyncFolder(const std::filesystem::path& folder);
    // Renames `temp` over `target`, replacing it (MoveFileExW with MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH
    // on Windows, tried again for 5 s while another program holds `target` open without delete sharing). True once the
    // rename is done, even when the folder sync after it fails (POSIX): `synced` then says false.
    bool ReplaceFile(const std::filesystem::path& temp, const std::filesystem::path& target, bool* synced = nullptr);
    // Writes `size` bytes to `target` atomically: a temporary sibling, synced, then renamed over it.
    bool WriteFileAtomic(const std::filesystem::path& target, const void* data, std::size_t size);
    // Copies `from` over `to` atomically (same temporary + rename).
    bool CopyFileAtomic(const std::filesystem::path& from, const std::filesystem::path& to);
    // The bytes of a file; empty when it can't be read (the caller checks with Exists).
    std::string ReadFile(const std::filesystem::path& file);
    bool SameContent(const std::filesystem::path& a, const std::filesystem::path& b);

    // --- Backups -----------------------------------------------------------------------------------------------------

    struct Backup
    {
        bool ok = false;     // false when the copy failed (a full disk): the caller must not overwrite the file
        bool copied = false; // false when the folder already held these bytes: nothing was written
        std::string stamp;   // the "<time>" folder, "" when it failed
        std::filesystem::path path;
        std::string error;
    };
    // Keeps the current `file` in <saves>-backup/<time>/<path relative to saveDir>, then rotates. `stamp` empty means
    // now; `rotate` false leaves rotation to the caller (Restore, which may still be reading an old backup).
    Backup BackupFile(const std::filesystem::path& saveDir, const std::filesystem::path& file,
        const std::string& stamp = {}, bool rotate = true);
    // Every file under `saveDir` into one backup folder (Restore's safety copy); false when a file or a folder could not
    // be copied, so the copy is incomplete.
    bool BackupAll(const std::filesystem::path& saveDir, const std::string& stamp = {}, bool rotate = true);
    // Keeps every file under `folder` (inside `saveDir`) that differs from its newest backup, in one new backup folder:
    // the game replaces a whole package on a save. `ok` false means a copy failed and the folder must not be deleted.
    Backup BackupFolder(const std::filesystem::path& saveDir, const std::filesystem::path& folder);
    // Deletes the backup folders that are neither one of the last 10 nor the newest of each of the last 7 days.
    // Returns how many folders went.
    int Rotate(const std::filesystem::path& backupRoot);

    struct Entry
    {
        std::string stamp; // "YYYYMMDD-HHMMSS"
        std::string date;  // "2026-10-25"
        std::string time;  // "14:03:22"
        std::uint64_t bytes = 0;
        int files = 0;
    };
    // The backups of a saves folder, newest first. Missing folder: none.
    std::vector<Entry> List(const std::filesystem::path& saveDir = {});

    struct Commit
    {
        bool ok = false;
        bool backedUp = false; // the previous version went to <saves>-backup/<backupStamp>
        std::string backupStamp;
        std::string error; // also set when `ok`: saved, but the folder sync after the rename failed
    };
    // Puts `temp` in place of `target`: syncs it, keeps the old target as a backup when its bytes differ, then renames.
    // An identical `temp` is dropped without a rename or a backup. On a failure `target` is left as it was and `temp`
    // goes to <saves>-backup/unsaved/<time>/<relative path>, which `error` names.
    Commit CommitFile(
        const std::filesystem::path& temp, const std::filesystem::path& target, const std::filesystem::path& saveDir);

    struct Restore
    {
        bool ok = false;
        std::string error;      // why it was refused (the game is running, no such backup, a copy failed)
        std::string safetyStamp; // the backup Restore made of the current saves before copying
        int files = 0;
    };
    // Backs up the current saves, then copies <saves>-backup/<stamp> back over them, all or nothing: on a failure the
    // saves are as they were. A save the backup does not hold stays. Refused while the game runs.
    // `progressFolder`: the player's progress files (ProgressFiles, progress.h's folder), kept in the safety backup under
    // <stamp>/.progress/ and put back there from it; empty leaves them, and a backup's .progress/, alone.
    Restore RestoreBackup(const std::filesystem::path& saveDir, const std::string& stamp,
        const std::filesystem::path& progressFolder = {});
    // Puts the saves back as they were before a restore or an import that was cut off (a crash, a power cut), from its
    // <saves>-backup/restore.journal. RestoreBackup, ImportSaves and SetGameRunning(true) call it first. False when a
    // file could not be put back: the journal stays for the next call.
    bool RecoverRestore(const std::filesystem::path& saveDir = {});

    // --- Import ------------------------------------------------------------------------------------------------------

    // The player's progress files (progress.cpp), beside the saves folder: what an export carries with the saves.
    inline constexpr const char* ProgressFiles[] = { "achievements.txt", "playtime.txt" };
    inline constexpr const char* ProgressBackup = ".progress"; // their folder in a backup

    // Makes the saves exactly `source`'s: <source>/saves/** (a save it does not hold goes), and its ProgressFiles in
    // `progressFolder` (one it does not hold goes), all or nothing as RestoreBackup. The current saves and progress files are kept first as one backup
    // (`safetyStamp`), which RestoreBackup(saveDir, stamp, progressFolder) puts back. Links are never followed. Refused
    // while the game runs, and when the safety copy fails (nothing changed then).
    Restore ImportSaves(const std::filesystem::path& saveDir, const std::filesystem::path& progressFolder,
        const std::filesystem::path& source);

    // --- The running game's marker -----------------------------------------------------------------------------------

    // The marker of a running game: <saves>-backup/game.lock with its process id. GameRunning() also drops a marker
    // whose process is gone (a crash), and a missing marker, or one unreadable for 10 s, is not running.
    // SetGameRunning(true) writes the current process and deletes the temporaries a crash left in the saves (unchanged
    // for a minute); false removes the marker only when it is this process's.
    bool GameRunning(const std::filesystem::path& saveDir = {});
    void SetGameRunning(bool running, const std::filesystem::path& saveDir = {});
    // Removes the marker if process `pid` wrote it: the launcher, once the game it started has ended (a crash leaves the
    // marker, and Windows reuses process ids).
    void ClearGameRunning(long pid, const std::filesystem::path& saveDir = {});

    // An exclusive lock of the system on <saves>-backup/saves.lock, a file never renamed: the system releases it when
    // the process ends, even in a crash. The game holds it for its whole life; RestoreBackup and ImportSaves (and the
    // launcher's export and online write-back) for the whole operation. Not inherited by a process started meanwhile.
    class SavesLock
    {
    public:
        SavesLock() = default;
        SavesLock(const SavesLock&) = delete;
        SavesLock& operator=(const SavesLock&) = delete;
        ~SavesLock() { Release(); }
        // Takes it at once or not at all. False only when another holder has it (another handle of this process
        // too); true without holding it when there is no saves folder, the file cannot be opened or its storage
        // cannot lock (Android's shared storage).
        bool Acquire(const std::filesystem::path& saveDir = {});
        void Release();

    private:
        std::intptr_t m_handle = -1; // a HANDLE on Windows, a file descriptor elsewhere
    };

    // Whether a failed lock (errno, GetLastError on Windows) means another holder, not a storage that cannot lock.
    bool LockRefused(int error);
}
