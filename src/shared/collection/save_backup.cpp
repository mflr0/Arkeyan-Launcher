#include "save_backup.h"
#include "datadir.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <system_error>
#include "../env.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#include <windows.h>
#undef ReplaceFile // windows.h would rename savebackup::ReplaceFile: callers without it could not link
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace savebackup
{
    namespace
    {
        constexpr std::size_t StampLength = 15; // YYYYMMDD-HHMMSS
        constexpr std::size_t KeepCount = 10;   // the last 10 backups...
        constexpr int KeepDays = 7;             // ...plus the newest one of each of the last 7 days

        fs::path Resolve(const fs::path& saveDir) { return saveDir.empty() ? Root() : saveDir; }

        std::string LocalStamp(std::time_t now)
        {
            std::tm parts{};
#if defined(_WIN32)
            localtime_s(&parts, &now);
#else
            localtime_r(&now, &parts);
#endif
            char text[32] = {};
            std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", &parts);
            return text;
        }

        // "20261025-140322" -> "2026-10-25" and "14:03:22".
        void SplitStamp(const std::string& stamp, std::string& date, std::string& time)
        {
            if (stamp.size() >= StampLength)
            {
                date = stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2);
                time = stamp.substr(9, 2) + ":" + stamp.substr(11, 2) + ":" + stamp.substr(13, 2);
            }
            else
            {
                date = stamp;
                time.clear();
            }
        }

        // A file name under the saves folder, or nothing when it is outside it (".", "..").
        bool RelativeUnder(const fs::path& file, const fs::path& folder, fs::path& relative)
        {
            std::error_code error;
            relative = fs::relative(file, folder, error);
            if (error || relative.empty() || relative.is_absolute())
                return false;
            for (const fs::path& part : relative)
                if (part == "..")
                    return false;
            return true;
        }

        bool WriteStream(const fs::path& target, const fs::path& temp)
        {
            std::error_code error;
            fs::create_directories(target.parent_path(), error);
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            std::ifstream in(target, std::ios::binary);
            if (!in)
                return false;
            if (in.peek() != std::ifstream::traits_type::eof()) // copying nothing sets the fail bit
                out << in.rdbuf();
            out.close();
            return !out.fail();
        }
    }

    fs::path Root(std::string_view game)
    {
        if (const char* directory = arkeyanenv::Get("ARKEYAN_SAVE_DIR"); directory != nullptr && *directory != '\0')
            return datadir::FromText(directory);

        fs::path path = datadir::PlayerGame(game);
        return path.empty() ? path : path / "saves";
    }

    fs::path BackupRoot(const fs::path& saveDir)
    {
        fs::path saves = Resolve(saveDir);
        if (saves.empty())
            return {};
        fs::path root = saves;
        root += "-backup";
        return root;
    }

    fs::path LockFile(const fs::path& saveDir)
    {
        fs::path root = BackupRoot(saveDir);
        return root.empty() ? root : root / "game.lock";
    }

    std::string Now() { return LocalStamp(std::time(nullptr)); }

    bool IsStamp(std::string_view stamp)
    {
        if (stamp.size() < StampLength)
            return false;
        for (std::size_t i = 0; i < StampLength; i++)
            if (i == 8 ? stamp[i] != '-' : stamp[i] < '0' || stamp[i] > '9')
                return false;
        if (stamp.size() == StampLength)
            return true;
        // "-<n>": the same second, again.
        if (stamp[StampLength] != '-')
            return false;
        if (stamp.size() == StampLength + 1)
            return false;
        if (stamp[StampLength + 1] < '1' || stamp[StampLength + 1] > '9')
            return false;
        return std::all_of(
            stamp.begin() + std::ptrdiff_t(StampLength + 2), stamp.end(), [](char c) { return c >= '0' && c <= '9'; });
    }

    bool NewerStamp(std::string_view a, std::string_view b)
    {
        if (const int time = a.substr(0, StampLength).compare(b.substr(0, StampLength)); time != 0)
            return time > 0;
        // No suffix is the first; IsStamp allows no leading zero, so a longer suffix is the larger number.
        const std::string_view sa = a.substr(std::min(a.size(), StampLength)),
                               sb = b.substr(std::min(b.size(), StampLength));
        return sa.size() != sb.size() ? sa.size() > sb.size() : sa > sb;
    }

    // --- Atomic files ------------------------------------------------------------------------------------------------

    fs::path CreateTemp(const fs::path& target)
    {
        // Each writer its own name: two writes of one file at once never delete or fill each other's temporary.
        static std::atomic<unsigned> serial{ 0 };
        for (int attempt = 0; attempt < 100; attempt++)
        {
            fs::path name = target.filename();
#if defined(_WIN32)
            name += "." + std::to_string(_getpid()) + "." + std::to_string(serial++) + ".savetmp";
            fs::path temp = target.parent_path() / name;
            const int fd = _wopen(temp.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
            if (fd >= 0 && _close(fd) == 0)
                return temp;
#else
            name += "." + std::to_string(getpid()) + "." + std::to_string(serial++) + ".savetmp";
            fs::path temp = target.parent_path() / name;
            const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
            if (fd >= 0 && ::close(fd) == 0)
                return temp;
#endif
            if (fd >= 0 || errno != EEXIST)
                return {};
        }
        return {};
    }

#if !defined(_WIN32)
    namespace
    {
        // On macOS fsync leaves the bytes in the drive's own cache, where a power cut loses them: F_FULLFSYNC flushes
        // it, and fsync stays for a file system that refuses it.
        bool FullSync(int fd)
        {
#if defined(__APPLE__)
            if (::fcntl(fd, F_FULLFSYNC) == 0)
                return true;
#endif
            return ::fsync(fd) == 0;
        }
    }
#endif

    bool SyncFile(const fs::path& file)
    {
#if defined(_WIN32)
        int fd = _wopen(file.c_str(), _O_RDWR | _O_BINARY);
        if (fd < 0)
            fd = _wopen(file.c_str(), _O_RDONLY | _O_BINARY);
        if (fd < 0)
            return false;
        const bool ok = _commit(fd) == 0;
        _close(fd);
        return ok;
#else
        int fd = ::open(file.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0)
            fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            return false;
        const bool ok = FullSync(fd);
        ::close(fd);
        return ok;
#endif
    }

    bool SyncFolder(const fs::path& folder)
    {
#if defined(_WIN32)
        (void)folder; // MOVEFILE_WRITE_THROUGH covers it
        return true;
#else
        int fd = ::open(folder.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            return false;
        const bool ok = FullSync(fd);
        ::close(fd);
        return ok;
#endif
    }

    bool ReplaceFile(const fs::path& temp, const fs::path& target, bool* synced)
    {
        if (synced)
            *synced = true;
#if defined(_WIN32)
        // An antivirus or a backup tool can hold the old file open without delete sharing for a moment: wait for it.
        for (int attempt = 0;; attempt++)
        {
            if (MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                return true;
            const DWORD error = GetLastError();
            // A read-only file refuses the same way, and stays so: no waiting on every save.
            const DWORD attributes = GetFileAttributesW(target.c_str());
            if (error == ERROR_ACCESS_DENIED && attributes != INVALID_FILE_ATTRIBUTES &&
                (attributes & FILE_ATTRIBUTE_READONLY) != 0)
                return false;
            if (attempt == 20 ||
                (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION))
                return false;
            Sleep(250);
        }
#else
        if (::rename(temp.c_str(), target.c_str()) != 0)
            return false;
        // The new bytes are in place whatever the folder sync says: only their survival of a power cut is in doubt.
        const bool folderSynced = SyncFolder(target.parent_path());
        if (synced)
            *synced = folderSynced;
        return true;
#endif
    }

    bool WriteFileAtomic(const fs::path& target, const void* data, std::size_t size)
    {
        std::error_code error;
        fs::create_directories(target.parent_path(), error);
        const fs::path temp = CreateTemp(target);
        if (temp.empty())
            return false;
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            if (!out)
            {
                fs::remove(temp, error);
                return false;
            }
            out.write(static_cast<const char*>(data), std::streamsize(size));
            out.close();
            if (out.fail())
            {
                fs::remove(temp, error);
                return false;
            }
        }
        if (!SyncFile(temp) || !ReplaceFile(temp, target))
        {
            fs::remove(temp, error);
            return false;
        }
        return true;
    }

    std::string ReadFile(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        if (!in)
            return {};
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    bool SameContent(const fs::path& a, const fs::path& b)
    {
        std::error_code error;
        if (!fs::exists(a, error) || !fs::exists(b, error) || fs::file_size(a, error) != fs::file_size(b, error) ||
            error)
            return false;
        return ReadFile(a) == ReadFile(b);
    }

    bool CopyFileAtomic(const fs::path& from, const fs::path& to)
    {
        std::error_code error;
        fs::create_directories(to.parent_path(), error);
        const fs::path temp = CreateTemp(to);
        if (temp.empty() || !WriteStream(from, temp))
        {
            fs::remove(temp, error);
            return false;
        }
        if (!SyncFile(temp) || !ReplaceFile(temp, to))
        {
            fs::remove(temp, error);
            return false;
        }
        return true;
    }

    // --- Backups -----------------------------------------------------------------------------------------------------

    int Rotate(const fs::path& backupRoot)
    {
        std::vector<std::pair<std::string, fs::path>> folders;
        std::error_code error;
        if (!fs::is_directory(backupRoot, error))
            return 0;
        for (fs::directory_iterator it(backupRoot, error), end; !error && it != end; it.increment(error))
        {
            std::error_code statusError;
            const std::string name = it->path().filename().string();
            if (it->is_directory(statusError) && IsStamp(name))
                folders.emplace_back(name, it->path());
        }
        if (folders.empty())
            return 0;

        // Newest first.
        std::sort(
            folders.begin(), folders.end(), [](const auto& a, const auto& b) { return NewerStamp(a.first, b.first); });

        std::set<std::string> keep;
        for (std::size_t i = 0; i < folders.size() && i < KeepCount; i++)
            keep.insert(folders[i].first);
        std::set<std::string> days;
        for (const auto& [stamp, path] : folders)
        {
            const std::string day = stamp.substr(0, 8);
            if (days.size() < std::size_t(KeepDays) && !days.contains(day))
            {
                days.insert(day);
                keep.insert(stamp);
            }
        }

        int removed = 0;
        for (const auto& [stamp, path] : folders)
        {
            if (keep.contains(stamp))
                continue;
            fs::remove_all(path, error);
            if (!error)
                removed++;
        }
        return removed;
    }

    Backup BackupFile(const fs::path& saveDir, const fs::path& file, const std::string& stamp, bool rotate)
    {
        Backup backup;
        const fs::path saves = Resolve(saveDir);
        if (saves.empty())
        {
            backup.error = "no saves folder";
            return backup;
        }

        fs::path relative;
        if (!RelativeUnder(file, saves, relative))
        {
            backup.error = "the file is outside the saves folder";
            return backup;
        }

        const std::string time = stamp.empty() ? Now() : stamp;
        const fs::path root = BackupRoot(saves);

        // The same file twice in one second goes to "-2", "-3"... so no earlier version is overwritten.
        fs::path destination;
        for (int attempt = 0; attempt < 99; attempt++)
        {
            const std::string name = attempt == 0 ? time : time + "-" + std::to_string(attempt + 1);
            destination = root / name / relative;
            // Refused or broken (a network folder, a denied one) is no reason to throw in a game's thread: the copy fails.
            if (std::error_code error; !fs::exists(destination, error))
            {
                backup.stamp = name;
                break;
            }
            if (SameContent(file, destination))
            {
                backup.ok = true;
                backup.copied = false;
                backup.stamp = name;
                backup.path = destination;
                if (rotate)
                    Rotate(root);
                return backup;
            }
        }
        if (backup.stamp.empty())
        {
            backup.error = "no free backup name";
            return backup;
        }

        if (!CopyFileAtomic(file, destination))
        {
            backup.stamp.clear();
            backup.error = "could not write " + destination.string();
            return backup;
        }
        backup.ok = true;
        backup.copied = true;
        backup.path = destination;
        if (rotate)
            Rotate(root);
        return backup;
    }

    bool BackupAll(const fs::path& saveDir, const std::string& stamp, bool rotate)
    {
        const fs::path saves = Resolve(saveDir);
        const std::string time = stamp.empty() ? Now() : stamp;
        std::error_code error;
        bool ok = true;
        if (!fs::is_directory(saves, error))
            return !error;
        for (fs::recursive_directory_iterator it(saves, error), end; !error && it != end; it.increment(error))
        {
            std::error_code statusError;
            if (!it->is_regular_file(statusError))
                continue;
            if (it->path().extension() == ".savetmp") // a write that was in flight
                continue;
            if (!BackupFile(saves, it->path(), time, false).ok)
                ok = false;
        }
        if (rotate)
            Rotate(BackupRoot(saves));
        return ok && !error;
    }

    Backup BackupFolder(const fs::path& saveDir, const fs::path& folder)
    {
        Backup result;
        result.ok = true;
        const fs::path saves = Resolve(saveDir);
        std::error_code error;
        if (saves.empty() || !fs::is_directory(folder, error))
            return result;

        const std::string time = Now();
        const std::vector<Entry> entries = List(saves);
        for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        {
            std::error_code statusError;
            if (!it->is_regular_file(statusError) || it->path().extension() == ".savetmp")
                continue;
            fs::path relative;
            if (!RelativeUnder(it->path(), saves, relative))
                continue;

            // The game rewrites a whole package on every save: a file that is the newest backup's bytes again is not a
            // new version.
            bool same = false;
            for (const Entry& entry : entries)
            {
                const fs::path previous = BackupRoot(saves) / entry.stamp / relative;
                if (fs::exists(previous, statusError))
                {
                    same = SameContent(previous, it->path());
                    break;
                }
            }
            if (same)
                continue;

            Backup backup = BackupFile(saves, it->path(), time, false);
            if (!backup.ok)
            {
                result.ok = false;
                result.error = backup.error;
                return result;
            }
            if (backup.copied && result.stamp.empty())
                result.stamp = backup.stamp;
            result.copied = result.copied || backup.copied;
        }
        if (result.copied)
            Rotate(BackupRoot(saves));
        return result;
    }

    std::vector<Entry> List(const fs::path& saveDir)
    {
        std::vector<Entry> entries;
        const fs::path root = BackupRoot(saveDir);
        std::error_code error;
        if (root.empty() || !fs::is_directory(root, error))
            return entries;
        for (fs::directory_iterator it(root, error), end; !error && it != end; it.increment(error))
        {
            std::error_code statusError;
            const std::string name = it->path().filename().string();
            if (!it->is_directory(statusError) || !IsStamp(name))
                continue;
            Entry entry;
            entry.stamp = name;
            SplitStamp(name, entry.date, entry.time);
            std::error_code walkError;
            for (fs::recursive_directory_iterator file(it->path(), walkError), fileEnd; !walkError && file != fileEnd;
                file.increment(walkError))
            {
                std::error_code sizeError;
                if (!file->is_regular_file(sizeError))
                    continue;
                entry.bytes += fs::file_size(file->path(), sizeError);
                entry.files++;
            }
            entries.push_back(std::move(entry));
        }
        std::sort(entries.begin(), entries.end(),
            [](const Entry& a, const Entry& b) { return NewerStamp(a.stamp, b.stamp); });
        return entries;
    }

    Commit CommitFile(const fs::path& temp, const fs::path& target, const fs::path& saveDir)
    {
        Commit commit;
        std::error_code error;
        if (!fs::is_regular_file(temp, error))
        {
            commit.error = "the temporary file is missing";
            return commit;
        }
        const fs::path saves = Resolve(saveDir);
        // The new version is never deleted: kept where neither the next start (SetGameRunning) nor Rotate removes it.
        auto keep = [&](const std::string& why) {
            fs::path relative;
            if (!saves.empty() && RelativeUnder(target, saves, relative))
            {
                const std::string time = Now();
                for (int attempt = 0; attempt < 99; attempt++)
                {
                    const std::string name = attempt == 0 ? time : time + "-" + std::to_string(attempt + 1);
                    const fs::path kept = BackupRoot(saves) / "unsaved" / name / relative;
                    if (fs::exists(kept, error))
                        continue;
                    fs::create_directories(kept.parent_path(), error);
                    if (ReplaceFile(temp, kept))
                    {
                        commit.error = why + "; the new version is kept in " + kept.string();
                        return commit;
                    }
                    break;
                }
            }
            commit.error = why + "; the new version is left in " + temp.string() + " until the game starts again";
            return commit;
        };
        if (!SyncFile(temp))
            return keep("could not sync the temporary file");

        if (fs::is_regular_file(target, error))
        {
            if (SameContent(temp, target))
            {
                fs::remove(temp, error); // nothing changed: no rename, no backup
                commit.ok = true;
                return commit;
            }
            // The old version is kept before it is replaced; without a backup the save is not overwritten.
            if (saves.empty())
                return keep("no saves folder to back up to");
            Backup backup = BackupFile(saves, target);
            if (!backup.ok)
                return keep(backup.error);
            if (backup.copied)
            {
                commit.backedUp = true;
                commit.backupStamp = backup.stamp;
            }
        }

        bool synced = true;
        if (!ReplaceFile(temp, target, &synced))
            return keep("could not replace " + target.string());
        commit.ok = true;
        if (!synced)
            commit.error = "saved, but its folder could not be synced: a power cut now may still lose it";
        return commit;
    }

    // --- The running game's marker -----------------------------------------------------------------------------------

    bool GameRunning(const fs::path& saveDir)
    {
        const fs::path lock = LockFile(saveDir);
        if (lock.empty())
            return false;
        std::error_code error;
        if (!fs::exists(lock, error))
            return false;

        const std::string text = ReadFile(lock);
        const unsigned long pid = std::strtoul(text.c_str(), nullptr, 10);
        if (pid == 0)
        {
            // Unreadable: a marker being written is only a moment old, one left broken would stop the game for ever.
            const auto written = fs::last_write_time(lock, error);
            if (!error && fs::file_time_type::clock::now() - written < std::chrono::seconds(10))
                return true;
            fs::remove(lock, error);
            return false;
        }

        bool alive = false;
#if defined(_WIN32)
        HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
        if (process != nullptr)
        {
            DWORD code = 0;
            alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
            CloseHandle(process);
        }
        else if (GetLastError() == ERROR_ACCESS_DENIED)
        {
            alive = true; // another user's process
        }
#else
        alive = ::kill(pid_t(pid), 0) == 0 || errno == EPERM;
#endif
        if (!alive)
        {
            fs::remove(lock, error); // a game that crashed
            return false;
        }
        return true;
    }

    void SetGameRunning(bool running, const fs::path& saveDir)
    {
        if (running)
            RecoverRestore(saveDir); // before the game reads a save
        const fs::path lock = LockFile(saveDir);
        if (lock.empty())
            return;
        std::error_code error;
        char text[32];
        std::snprintf(text, sizeof(text), "%ld\n",
            long(
#if defined(_WIN32)
                GetCurrentProcessId()
#else
                getpid()
#endif
                    ));
        if (!running)
            return ClearGameRunning(std::strtol(text, nullptr, 10), saveDir);
        fs::create_directories(lock.parent_path(), error);
        WriteFileAtomic(lock, text, std::strlen(text));
        // Each temporary has a name of its own, so no later write replaces one a crash left; one written in the last
        // minute may be another program's write in flight.
        const auto old = fs::file_time_type::clock::now() - std::chrono::minutes(1);
        for (fs::recursive_directory_iterator it(Resolve(saveDir), error), end; !error && it != end;
            it.increment(error))
        {
            std::error_code fileError;
            if (it->path().extension() == ".savetmp" && it->is_regular_file(fileError) &&
                it->last_write_time(fileError) < old && !fileError)
                fs::remove(it->path(), fileError);
        }
    }

    void ClearGameRunning(long pid, const fs::path& saveDir)
    {
        const fs::path lock = LockFile(saveDir);
        if (lock.empty())
            return;
        char text[32];
        std::snprintf(text, sizeof(text), "%ld\n", pid);
        // Only that process's marker: another copy of the game on these saves keeps its own.
        std::error_code error;
        if (ReadFile(lock) == text)
            fs::remove(lock, error);
    }

    namespace
    {
        // Without the lock, the game's marker (game.lock) still keeps a second copy off the saves.
        void NoLock(const std::string& why)
        {
            static std::atomic<bool> said{ false };
            if (!said.exchange(true))
                std::fprintf(stderr, "[saves] no lock on this storage: %s\n", why.c_str());
        }
    }

    bool LockRefused(int error)
    {
#if defined(_WIN32)
        return error == ERROR_LOCK_VIOLATION;
#else
        return error == EWOULDBLOCK || error == EAGAIN;
#endif
    }

    bool SavesLock::Acquire(const fs::path& saveDir)
    {
        Release();
        const fs::path root = BackupRoot(saveDir);
        if (root.empty())
            return true;
        std::error_code error;
        fs::create_directories(root, error);
        const fs::path file = root / "saves.lock";
#if defined(_WIN32)
        HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return true;
        OVERLAPPED at{};
        if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at))
        {
            const int failure = int(GetLastError());
            CloseHandle(handle);
            if (LockRefused(failure))
                return false;
            NoLock(std::system_category().message(failure));
            return true;
        }
        m_handle = reinterpret_cast<std::intptr_t>(handle);
#else
        const int fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd < 0)
            return true;
        if (flock(fd, LOCK_EX | LOCK_NB) != 0)
        {
            const int failure = errno;
            ::close(fd);
            if (LockRefused(failure))
                return false;
            NoLock(std::strerror(failure)); // NOLINT(concurrency-mt-unsafe)
            return true;
        }
        m_handle = fd;
#endif
        return true;
    }

    void SavesLock::Release()
    {
        if (m_handle == -1)
            return;
#if defined(_WIN32)
        CloseHandle(reinterpret_cast<HANDLE>(m_handle));
#else
        ::close(int(m_handle));
#endif
        m_handle = -1;
    }

    // --- Restore and import ------------------------------------------------------------------------------------------

    namespace
    {
        // The plain files under `folder`, with their relative paths: a link (a junction on Windows) is neither listed
        // nor entered, and a write in flight (.savetmp) is not a save. A missing folder holds nothing.
        template <typename Visit>
        bool ForEachFile(const fs::path& folder, Visit visit)
        {
            std::error_code error;
            if (!fs::exists(folder, error))
                return !error;
            if (datadir::IsLink(folder))
                return false;
            for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
            {
                if (datadir::IsLink(it->path()))
                {
                    it.disable_recursion_pending();
                    continue;
                }
                std::error_code statusError;
                fs::path relative;
                if (it->symlink_status(statusError).type() == fs::file_type::regular &&
                    it->path().extension() != ".savetmp" && RelativeUnder(it->path(), folder, relative) &&
                    !visit(it->path(), relative))
                    return false;
            }
            return !error;
        }

        bool PlainFile(const fs::path& path)
        {
            std::error_code error;
            return fs::symlink_status(path, error).type() == fs::file_type::regular;
        }

        // The progress files are saves like the others when the saves folder is their folder too (ARKEYAN_SAVE_DIR).
        bool SeparateProgress(const fs::path& saves, const fs::path& progressFolder)
        {
            if (progressFolder.empty())
                return false;
            std::error_code a, b;
            const fs::path one = fs::weakly_canonical(saves, a), two = fs::weakly_canonical(progressFolder, b);
            return a || b || one != two;
        }

        // Keeps the current saves, and the progress files under ProgressBackup, in a new backup folder that is not
        // `avoid`. Its stamp, or "" when a file could not be kept.
        std::string KeepCurrent(const fs::path& saves, const fs::path& progressFolder, const std::string& avoid)
        {
            const fs::path root = BackupRoot(saves);
            std::error_code error;
            std::string safety = Now();
            for (int attempt = 0; attempt < 99 && (safety == avoid || fs::exists(root / safety, error)); attempt++)
                safety = Now() + "-" + std::to_string(attempt + 2);
            if (fs::exists(saves, error) ? !BackupAll(saves, safety, false) : bool(error))
                return {};
            if (SeparateProgress(saves, progressFolder))
                for (const char* name : ProgressFiles)
                    if (PlainFile(progressFolder / name) &&
                        !CopyFileAtomic(progressFolder / name, root / safety / ProgressBackup / name))
                        return {};
            return safety;
        }

        // A restore or an import is all or nothing. Every new file is written beside its target first; then
        // <saves>-backup/restore.journal names the safety copy and every target, and only then are the targets replaced
        // or removed. A failure, or a crash that left the journal, puts every target back from the safety copy.
        constexpr const char* Journal = "restore.journal";

        struct Change
        {
            fs::path from; // empty: `target` is removed
            fs::path target;
        };

        fs::path Staged(const fs::path& target)
        {
            fs::path name = target.filename();
            name += ".restore.savetmp"; // a .savetmp is never read as a save
            return target.parent_path() / name;
        }

        // Removes `file`, then the folders under `saves` it leaves empty.
        void RemoveFile(const fs::path& file, const fs::path& saves)
        {
            std::error_code error;
            fs::remove(file, error);
            fs::path relative;
            // NOLINTNEXTLINE(readability-suspicious-call-argument)
            for (fs::path folder = file.parent_path(); RelativeUnder(folder, saves, relative) && relative != "." &&
                                                       !datadir::IsLink(folder) && fs::remove(folder, error);
                folder = folder.parent_path())
            {}
        }

        // Puts each target of `journal` back as the safety copy holds it, and removes the ones that did not exist. True
        // when every one is back; doing it twice does no harm.
        bool RollBack(const fs::path& saves, const std::string& journal)
        {
            const std::size_t end = journal.find('\n');
            const std::string safety = journal.substr(0, end);
            if (end == std::string::npos || !IsStamp(safety))
                return true; // nothing was changed under it
            const fs::path kept = BackupRoot(saves) / safety;
            bool ok = true;
            for (std::size_t at = end + 1; at < journal.size();)
            {
                std::size_t next = journal.find('\n', at);
                if (next == std::string::npos)
                    next = journal.size();
                const char kind = journal[at];
                const fs::path target = datadir::FromText(std::string_view(journal).substr(at + 1, next - at - 1));
                at = next + 1;
                std::error_code error;
                fs::remove(Staged(target), error);
                if (kind == '+')
                {
                    if (!fs::is_directory(fs::symlink_status(target, error)))
                        RemoveFile(target, saves); // with the folders staging made for it
                    continue;
                }
                fs::path relative;
                const fs::path from = RelativeUnder(target, saves, relative)
                                          ? kept / relative
                                          : kept / ProgressBackup / target.filename();
                if (PlainFile(from) && !SameContent(from, target) && !CopyFileAtomic(from, target))
                    ok = false;
            }
            return ok;
        }

        // Applies every change or none. "" when done, else why it failed.
        std::string ApplyAll(const fs::path& saves, const std::string& safety, const std::vector<Change>& changes)
        {
            // One change per target, the last: the progress files can be saves too (ARKEYAN_SAVE_DIR).
            std::vector<Change> unique;
            for (auto it = changes.rbegin(); it != changes.rend(); ++it)
                if (std::none_of(unique.begin(), unique.end(), [&](const Change& c) { return c.target == it->target; }))
                    unique.push_back(*it);
            std::sort(
                unique.begin(), unique.end(), [](const Change& a, const Change& b) { return a.target < b.target; });

            std::error_code error;
            std::string journal = safety + "\n";
            for (const Change& change : unique)
                journal += (fs::exists(fs::symlink_status(change.target, error)) ? "=" : "+") +
                           datadir::Text(fs::absolute(change.target, error)) + "\n";

            for (const Change& change : unique)
            {
                if (change.from.empty())
                    continue;
                const fs::path staged = Staged(change.target);
                fs::create_directories(change.target.parent_path(), error);
                fs::remove(staged, error); // a link left in its place: the copy must not follow it
                if (!WriteStream(change.from, staged) || !SyncFile(staged))
                {
                    RollBack(saves, journal);
                    return "could not copy " + change.from.filename().string();
                }
            }
            const fs::path journalFile = BackupRoot(saves) / Journal;
            if (!WriteFileAtomic(journalFile, journal.data(), journal.size()))
            {
                RollBack(saves, journal);
                return "could not write " + journalFile.string();
            }

            for (const Change& change : unique)
            {
                bool done = true;
                if (change.from.empty())
                {
                    RemoveFile(change.target, saves);
                    done = !fs::exists(fs::symlink_status(change.target, error));
                }
                else
                    done = ReplaceFile(Staged(change.target), change.target);
                if (!done)
                {
                    const std::string why = "could not replace " + change.target.filename().string();
                    if (!RollBack(saves, journal))
                        return why + "; putting the saves back failed, it is tried again at the next start";
                    fs::remove(journalFile, error);
                    return why + "; the saves were put back";
                }
            }
            fs::remove(journalFile, error);
            SyncFolder(journalFile.parent_path());
            return {};
        }
    }

    bool RecoverRestore(const fs::path& saveDir)
    {
        const fs::path saves = Resolve(saveDir);
        std::error_code error;
        if (saves.empty() || !fs::exists(BackupRoot(saves) / Journal, error))
            return !error;
        if (!RollBack(saves, ReadFile(BackupRoot(saves) / Journal)))
            return false;
        fs::remove(BackupRoot(saves) / Journal, error);
        return !error;
    }

    Restore RestoreBackup(const fs::path& saveDir, const std::string& stamp, const fs::path& progressFolder)
    {
        Restore restore;
        const fs::path saves = Resolve(saveDir);
        if (saves.empty())
        {
            restore.error = "no saves folder";
            return restore;
        }
        if (!IsStamp(stamp))
        {
            restore.error = "there is no backup " + stamp;
            return restore;
        }
        SavesLock lock; // held to the end: the game cannot start meanwhile
        if (!lock.Acquire(saves) || GameRunning(saves))
        {
            restore.error = "the game is running";
            return restore;
        }
        if (!RecoverRestore(saves))
        {
            restore.error = "could not put back the saves of an interrupted restore";
            return restore;
        }

        const fs::path root = BackupRoot(saves);
        const fs::path source = root / stamp;
        std::error_code error;
        if (!fs::is_directory(source, error))
        {
            restore.error = "there is no backup " + stamp;
            return restore;
        }

        // The current saves are kept first, in a folder of their own (never the one being restored).
        restore.safetyStamp = KeepCurrent(saves, progressFolder, stamp);
        if (restore.safetyStamp.empty())
        {
            restore.error = "could not keep the current saves first";
            Rotate(root);
            return restore;
        }

        // A save the backup does not hold stays: most backups hold only the files that changed.
        std::vector<Change> changes;
        if (!ForEachFile(source, [&](const fs::path& file, const fs::path& relative) {
                // The progress files go back to their own folder, and nowhere when none is given.
                fs::path target = saves / relative;
                if (*relative.begin() == ProgressBackup)
                {
                    if (progressFolder.empty())
                        return true;
                    target = progressFolder / relative.lexically_relative(ProgressBackup);
                }
                changes.push_back({ file, target });
                return true;
            }))
        {
            restore.error = "could not read the backup";
            Rotate(root);
            return restore;
        }
        restore.error = ApplyAll(saves, restore.safetyStamp, changes);
        if (!restore.error.empty())
        {
            Rotate(root);
            return restore;
        }
        restore.files = int(changes.size());

        // Rotation only now: it may drop the folder that was just restored from.
        Rotate(root);
        restore.ok = true;
        return restore;
    }

    Restore ImportSaves(const fs::path& saveDir, const fs::path& progressFolder, const fs::path& source)
    {
        Restore import;
        const fs::path saves = Resolve(saveDir);
        std::error_code error;
        if (saves.empty())
        {
            import.error = "no saves folder";
            return import;
        }
        if (!fs::is_directory(source, error) || datadir::IsLink(source))
        {
            import.error = "nothing to import";
            return import;
        }
        SavesLock lock; // held to the end: the game cannot start meanwhile
        if (!lock.Acquire(saves) || GameRunning(saves))
        {
            import.error = "the game is running";
            return import;
        }
        if (!RecoverRestore(saves))
        {
            import.error = "could not put back the saves of an interrupted restore";
            return import;
        }

        const fs::path root = BackupRoot(saves);
        import.safetyStamp = KeepCurrent(saves, progressFolder, {});
        auto fail = [&](const std::string& why) {
            import.error = why;
            Rotate(root);
            return import;
        };
        if (import.safetyStamp.empty())
            return fail("could not keep the current saves first");

        // Every save of the source, the ones it does not hold removed, then the progress files.
        const fs::path from = source / "saves";
        std::vector<Change> changes;
        if (!ForEachFile(from, [&](const fs::path& file, const fs::path& relative) {
                changes.push_back({ file, saves / relative });
                import.files++;
                return true;
            }))
            return fail("could not read the saves to import");
        if (!ForEachFile(saves, [&](const fs::path& file, const fs::path& relative) {
                if (!PlainFile(from / relative)) // asked of the file system: Windows and macOS ignore case
                    changes.push_back({ {}, file });
                return true;
            }))
            return fail("could not read the saves");
        if (!progressFolder.empty())
            for (const char* name : ProgressFiles)
            {
                if (PlainFile(source / name))
                {
                    changes.push_back({ source / name, progressFolder / name });
                    import.files++;
                }
                else if (fs::exists(fs::symlink_status(progressFolder / name, error)))
                    changes.push_back({ {}, progressFolder / name });
            }
        if (const std::string why = ApplyAll(saves, import.safetyStamp, changes); !why.empty())
            return fail(why);

        Rotate(root);
        import.ok = true;
        return import;
    }
}
