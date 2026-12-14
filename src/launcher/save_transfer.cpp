#include "launcher/save_transfer.h"
#include "launcher/game_names.h"
#include "launcher/game_settings.h"
#include "launcher/i18n.h"
#include "launcher/launcher.h"
#include "shared/collection/datadir.h"
#include "shared/collection/save_backup.h"
#include <algorithm>
#include <fstream>
#include <miniz.h>
#include <sstream>

namespace fs = std::filesystem;

namespace savetransfer
{
    namespace
    {
        constexpr const char* ManifestName = "arkeyan-saves.ini";
        constexpr int Format = 1;

        std::string ZipName(const fs::path& relative)
        {
            const std::u8string text = relative.generic_u8string();
            return std::string(text.begin(), text.end());
        }

        bool PlainFile(const fs::path& path)
        {
            std::error_code error;
            return fs::symlink_status(path, error).type() == fs::file_type::regular;
        }

        // The plain files under `folder`, relative: no link is listed or entered, no write in flight (.savetmp).
        // False when the folder could not be read whole.
        bool FilesUnder(const fs::path& folder, std::vector<fs::path>& files)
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
                if (PlainFile(it->path()) && it->path().extension() != ".savetmp")
                    files.push_back(it->path().lexically_relative(folder));
            }
            return !error;
        }

        bool ReadAll(const fs::path& file, std::string& bytes)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                return false;
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            return !in.bad();
        }

        const char* ShortName(std::string_view id)
        {
            const char* name = GameName(id, GameNameForm::Short);
            return name != nullptr ? name : "?";
        }

        bool Listed(const std::vector<std::string>& games, std::string_view id)
        {
            return std::find(games.begin(), games.end(), id) != games.end();
        }

        // A zip entry of a game in the file: <id>/saves/<path> or <id>/<progress file>, relative and with no "..".
        bool WantedEntry(const std::string& name, const std::vector<std::string>& games)
        {
            if (name.empty() || name.front() == '/' || name.find_first_of(":\\") != std::string::npos ||
                name.find('\0') != std::string::npos)
                return false;
            std::vector<std::string> parts;
            std::istringstream split(name);
            for (std::string part; std::getline(split, part, '/');)
            {
                if (part.empty() || part == "." || part == "..")
                    return false;
                parts.push_back(part);
            }
            if (parts.size() < 2 || !Listed(games, parts[0]))
                return false;
            if (parts.size() == 2)
                return std::any_of(std::begin(savebackup::ProgressFiles), std::end(savebackup::ProgressFiles),
                    [&](const char* file) { return parts[1] == file; });
            return parts[1] == "saves";
        }
    }

    GameSaves Of(std::string_view id)
    {
        const GameFolders folders = FoldersOf(id);
        return { std::string(id), folders.saves, folders.player.empty() ? folders.game : folders.player };
    }

    std::vector<GameSaves> All()
    {
        std::vector<GameSaves> games;
        for (const GameInfo& game : g_games)
            games.push_back(Of(game.id));
        return games;
    }

    bool HasSaves(const GameSaves& game)
    {
        std::vector<fs::path> files;
        FilesUnder(game.saves, files);
        return !files.empty() || std::any_of(std::begin(savebackup::ProgressFiles), std::end(savebackup::ProgressFiles),
                                     [&](const char* name) { return PlainFile(game.progress / name); });
    }

    std::string Export(const std::vector<GameSaves>& games, const fs::path& zip, const std::string& xuid)
    {
        // Held until the file is written: no game starts and changes the saves while they are read.
        std::vector<savebackup::SavesLock> locks(games.size());
        for (std::size_t i = 0; i < games.size(); i++)
            if (!games[i].saves.empty() &&
                (!locks[i].Acquire(games[i].saves) || savebackup::GameRunning(games[i].saves)))
                return Tr("Quit the game first");

        mz_zip_archive archive{};
        if (!mz_zip_writer_init_heap(&archive, 0, 1 << 20))
            return Tr("Couldn't export the saves");
        bool ok = true;
        auto add = [&](const std::string& name, const std::string& bytes) {
            ok =
                ok && mz_zip_writer_add_mem(&archive, name.c_str(), bytes.data(), bytes.size(), MZ_DEFAULT_COMPRESSION);
        };
        auto addFile = [&](const std::string& name, const fs::path& file) {
            std::string bytes;
            ok = ok && ReadAll(file, bytes);
            add(name, bytes);
        };
        std::string listed;
        for (const GameSaves& game : games)
        {
            if (game.saves.empty() || !HasSaves(game))
                continue;
            std::vector<fs::path> files;
            ok = ok && FilesUnder(game.saves, files);
            for (const fs::path& file : files)
                addFile(game.id + "/saves/" + ZipName(file), game.saves / file);
            for (const char* name : savebackup::ProgressFiles)
                if (PlainFile(game.progress / name))
                    addFile(game.id + "/" + name, game.progress / name);
            listed += (listed.empty() ? "" : ",") + game.id;
        }
        if (listed.empty())
        {
            mz_zip_writer_end(&archive);
            return Tr("No saves to export yet");
        }
        add(ManifestName, "format=" + std::to_string(Format) + "\nxuid=" + xuid + "\ngames=" + listed + "\n");

        void* buffer = nullptr;
        size_t size = 0;
        ok = ok && mz_zip_writer_finalize_heap_archive(&archive, &buffer, &size);
        mz_zip_writer_end(&archive);
        ok = ok && savebackup::WriteFileAtomic(zip, buffer, size);
        mz_free(buffer);
        return ok ? std::string() : std::string(Tr("Couldn't export the saves"));
    }

    Opened Open(const fs::path& zip, const fs::path& scratch)
    {
        Opened opened;
        std::error_code error;
        const std::uintmax_t size = fs::file_size(zip, error);
        if (!error && size > MaxBytes)
        {
            opened.error = Tr("This saves file is too big");
            return opened;
        }
        std::string bytes;
        if (error || !ReadAll(zip, bytes))
        {
            opened.error = Tr("Couldn't read the file");
            return opened;
        }
        mz_zip_archive archive{};
        if (!mz_zip_reader_init_mem(&archive, bytes.data(), bytes.size(), 0))
        {
            opened.error = Tr("This isn't a saves file");
            return opened;
        }

        // The manifest first: what the file is, and which games it holds.
        int format = 0;
        const int manifest = mz_zip_reader_locate_file(&archive, ManifestName, nullptr, 0);
        mz_zip_archive_file_stat stat;
        if (manifest >= 0 && mz_zip_reader_file_stat(&archive, mz_uint(manifest), &stat) && stat.m_uncomp_size < 65536)
        {
            std::string text(size_t(stat.m_uncomp_size), '\0');
            if (mz_zip_reader_extract_to_mem(&archive, mz_uint(manifest), text.data(), text.size(), 0))
            {
                std::istringstream lines(text);
                for (std::string line; std::getline(lines, line);)
                {
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    const size_t equals = line.find('=');
                    const std::string key = line.substr(0, equals),
                                      value = equals == std::string::npos ? "" : line.substr(equals + 1);
                    if (key == "format")
                        format = std::atoi(value.c_str());
                    else if (key == "xuid")
                        opened.xuid = value;
                    else if (key == "games")
                    {
                        std::istringstream ids(value);
                        for (std::string id; std::getline(ids, id, ',');)
                            if (FindGame(id) != nullptr && !Listed(opened.games, id))
                                opened.games.push_back(id);
                    }
                }
            }
        }
        if (format > Format)
            opened.error = Tr("This file comes from a newer launcher: update Arkeyan Launcher first");
        else if (format < 1 || opened.games.empty())
            opened.error = Tr("This isn't a saves file");

        // Unpacked whole before anything is imported; what a saves file never holds is left in it.
        std::uint64_t total = 0;
        const mz_uint count = mz_zip_reader_get_num_files(&archive);
        for (mz_uint i = 0; opened.error.empty() && i < count; i++)
            if (!mz_zip_reader_file_stat(&archive, i, &stat))
                opened.error = Tr("This isn't a saves file");
            else if ((total += stat.m_uncomp_size) > MaxBytes)
                opened.error = Tr("This saves file is too big");
        if (opened.error.empty())
        {
            datadir::RemoveTree(scratch, error);
            fs::create_directories(scratch, error);
            if (error)
                opened.error = Tr("Couldn't unpack the saves");
        }
        for (mz_uint i = 0; opened.error.empty() && i < count; i++)
        {
            if (!mz_zip_reader_file_stat(&archive, i, &stat) || mz_zip_reader_is_file_a_directory(&archive, i))
                continue;
            const bool link = (stat.m_version_made_by >> 8) == 3 && (stat.m_external_attr >> 16 & 0170000) == 0120000;
            const std::string name = stat.m_filename;
            if (link || !WantedEntry(name, opened.games))
                continue;
            std::string content(size_t(stat.m_uncomp_size), '\0');
            const fs::path out = scratch / datadir::FromText(name);
            fs::create_directories(out.parent_path(), error);
            if (error || !mz_zip_reader_extract_to_mem(&archive, i, content.data(), content.size(), 0) ||
                !savebackup::WriteFileAtomic(out, content.data(), content.size()))
                opened.error = Tr("Couldn't unpack the saves");
        }
        mz_zip_reader_end(&archive);
        if (opened.error.empty())
            opened.folder = scratch;
        return opened;
    }

    std::string Import(const Opened& opened, const std::vector<GameSaves>& games, std::vector<std::string>& done)
    {
        std::vector<const GameSaves*> chosen;
        for (const GameSaves& game : games)
            if (Listed(opened.games, game.id))
                chosen.push_back(&game);
        if (chosen.empty())
            return games.empty() ? std::string(Tr("This isn't a saves file"))
                                 : Tf("This file has no saves of {}", ShortName(games.front().id));
        for (const GameSaves* game : chosen)
            if (savebackup::GameRunning(game->saves))
                return Tf("Quit {} before importing saves", ShortName(game->id));
        for (const GameSaves* game : chosen)
        {
            const savebackup::Restore result =
                savebackup::ImportSaves(game->saves, game->progress, opened.folder / game->id);
            if (!result.ok)
                return Tf("Couldn't import the saves of {}: {}", ShortName(game->id), result.error);
            done.push_back(game->id);
        }
        return {};
    }
}
