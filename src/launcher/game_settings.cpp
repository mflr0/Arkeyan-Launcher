#include "launcher/game_settings.h"
#include "launcher/i18n.h"
#include "launcher/launcher.h"
#include "launcher/game_install.h"
#include "shared/cheats.h"
#include "shared/dir_list.h"
#include "shared/collection/datadir.h"
#include "shared/collection/progress.h"
#include "shared/collection/save_backup.h"
#include <algorithm>
#include <array>
#include <cctype>
#if defined(_WIN32)
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace
{
    // Not window_last: the game writes it in its own section, the launcher leaves it there.
    constexpr std::array<const char*, 17> VideoKeys = { "fullscreen", "window_size", "resolution_scale", "fps_limit",
        "skip_intro_movies", "vsync", "anisotropy", "aspect", "texture_packs", "texture_dump", "original_resolution",
        "show_fps", "edge_smoothing", "upscaler", "fsr_quality", "fsr_frame_generation", "gpu_backend" };

    // Top-level names in the game's folder (docs/install.md has the table).
    // The achievements and the play time (collection/progress.h) go with the saves: kept when the game is removed, deleted with them.
    constexpr std::array<const char*, 5> SaveNames = { "saves", "saves-backup", "portal.txt", "achievements.txt",
        "playtime.txt" };
    constexpr std::array<const char*, 3> CacheNames = { "pipelines.bin", "launcher-cache", "portraits" };
    // Never removed by uninstalling: the player's data, and what comes from the disc and is cheap to keep.
    // "gamedata" is the copied game data (game_copy.h): like the disc image it came from, it is only removed from the Disc tab.
    constexpr std::array<const char*, 3> KeptNames = { "textures", "figures", "gamedata" };

    bool Named(const std::string& name, const auto& names)
    {
        return std::find(names.begin(), names.end(), name) != names.end();
    }

    bool PlayerDataName(const std::string& name, const auto& names)
    {
        return std::any_of(names.begin(), names.end(),
            [&](const char* kept) { return name == kept || name.starts_with(std::string(kept) + ".old-"); });
    }

    bool Holds(const fs::path& parent, const fs::path& child)
    {
        if (child.empty())
            return false;
        std::error_code error;
        fs::path base = fs::weakly_canonical(parent, error);
        if (error)
            return true; // an unresolvable path cannot safely be removed
        fs::path target = fs::weakly_canonical(child, error);
        if (error)
            return true;
        fs::path relative = target.lexically_relative(base);
        return !relative.empty() && *relative.begin() != "..";
    }

    bool IsGameLog(const fs::path& entry)
    {
        std::string name = datadir::Text(entry.filename());
        return entry.extension() == ".log" && name.rfind("install", 0) != 0;
    }

    uint64_t BytesOf(const fs::path& path)
    {
        std::error_code error;
        if (fs::is_regular_file(path, error))
            return fs::file_size(path, error);
        uint64_t total = 0;
        if (!fs::is_directory(path, error))
            return 0;
        for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, error), end;
            !error && it != end; it.increment(error))
        {
            std::error_code fileError;
            if (it->is_regular_file(fileError))
                total += it->file_size(fileError);
        }
        return total;
    }

    // A path that may be deleted: not empty, not a drive's root.
    bool Deletable(const fs::path& path) { return !path.empty() && path.has_filename() && path != path.root_path(); }

    void Remove(const fs::path& path, DataResult& result)
    {
        std::error_code error;
        if (!Deletable(path) || !fs::exists(fs::symlink_status(path, error)))
            return;
        uint64_t bytes = BytesOf(path);
        datadir::RemoveTree(path, error);
        if (error)
        {
            if (result.ok)
                result.error = Tf("Couldn't delete: {}", error.message());
            result.ok = false;
        }
        else
            result.freed += bytes;
    }

    // A disc image, or a folder holding one: kept whole, as the full uninstaller keeps the folders around them.
    bool HoldsDisc(const fs::path& path, const std::vector<fs::path>& discs)
    {
        if (IsDiscImage(path, discs))
            return true;
        std::error_code error;
        if (!fs::is_directory(fs::symlink_status(path, error)))
            return false;
        for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, error), end;
            !error && it != end; it.increment(error))
            if (IsDiscImage(it->path(), discs))
                return true;
        return bool(error); // a folder that can't be read through may hide one
    }

    // The save-side paths: the saves, their backups, the seats of the next session.
    std::vector<fs::path> SavePaths(const GameFolders& folders)
    {
        std::vector<fs::path> paths;
        if (!folders.saves.empty())
        {
            paths.push_back(folders.saves);
            paths.push_back(savebackup::BackupRoot(folders.saves));
        }
        const fs::path& player = folders.player.empty() ? folders.game : folders.player;
        paths.push_back(player / "portal.txt");
        paths.push_back(player / "achievements.txt");
        paths.push_back(player / "playtime.txt");
        return paths;
    }

    std::vector<fs::path> CachePaths(const GameFolders& folders)
    {
        std::vector<fs::path> paths;
        std::error_code error;
        if (!fs::is_directory(folders.game, error))
            return paths;
        for (const fs::directory_entry& entry : ListDirectory(folders.game, error))
        {
            std::string name = datadir::Text(entry.path().filename());
            if ((Named(name, CacheNames) || (entry.is_regular_file(error) && IsGameLog(entry.path()))) &&
                !Holds(entry.path(), folders.saves) &&
                (folders.saves.empty() || !Holds(entry.path(), savebackup::BackupRoot(folders.saves))))
                paths.push_back(entry.path());
        }
        return paths;
    }

    // The folders a game's build is in: its own, and its folder in the games folder when that one is set and safe (not a
    // link, not a drive's root, not holding the game's own folder or its saves).
    fs::path FilesRoot(const GameFolders& folders)
    {
        std::error_code error;
        if (folders.files.empty() || folders.files == folders.game || !Deletable(folders.files) ||
            fs::is_symlink(fs::symlink_status(folders.files, error)) || !fs::is_directory(folders.files, error) ||
            Holds(folders.files, folders.game) || Holds(folders.files, folders.saves))
            return {};
        return folders.files;
    }

    std::vector<fs::path> GameRoots(const GameFolders& folders)
    {
        std::vector<fs::path> roots;
        std::error_code error;
        if (fs::is_directory(folders.game, error))
            roots.push_back(folders.game);
        if (fs::path files = FilesRoot(folders); !files.empty())
            roots.push_back(files);
        return roots;
    }

    DataResult Refused(const GameFolders& folders)
    {
        DataResult result;
        std::error_code error;
        bool linked = fs::is_symlink(fs::symlink_status(folders.game, error));
#if defined(_WIN32)
        DWORD attributes = GetFileAttributesW(folders.game.c_str());
        linked = linked || (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
#endif
        if (!Deletable(folders.game))
        {
            result.ok = false;
            result.error = Tr("This game has no folder.");
        }
        else if (linked)
        {
            result.ok = false;
            result.error = Tr("The data folder isn't safe to remove.");
        }
        else if (GameIsRunning(folders))
        {
            result.ok = false;
            result.error = Tr("The game is running: quit it first.");
        }
        return result;
    }
}

std::span<const char* const> GameVideoKeys() { return VideoKeys; }

std::string GameVideoSection(std::string_view gameId) { return std::string(gameId) + ".video"; }

void SeedGameVideo(LauncherConfig& config, std::string_view gameId)
{
    std::string section = GameVideoSection(gameId);
    if (auto own = config.find(section); own != config.end() && !own->second.empty())
        return; // an empty section is one something only looked at (operator[]): it has nothing to keep
    auto shared = config.find("video");
    if (shared != config.end())
        for (const char* key : VideoKeys)
            if (auto value = shared->second.find(key); value != shared->second.end())
                config[section][key] = value->second;
    const std::string_view first = MadeForSixty(gameId) ? gameId : FirstEdition(gameId);
    if (first == "trapteam" || first == "superchargers" || first == "imaginators")
        config[section]["fps_limit"] = "30";
}

namespace
{
    // `to` gets exactly the keys `from` has among the game's; the ones it lacks are dropped so the runtime's defaults apply.
    void CopyVideo(LauncherConfig& config, const std::string& from, const std::string& to)
    {
        std::map<std::string, std::string> source;
        if (auto section = config.find(from); section != config.end())
            source = section->second;
        for (const char* key : VideoKeys)
        {
            if (auto value = source.find(key); value != source.end())
                config[to][key] = value->second;
            else if (auto target = config.find(to); target != config.end())
                target->second.erase(key);
        }
    }
}

const char* DefaultFrameRate(std::string_view gameId)
{
    // Giants and Swap Force hold 60. SSA stays at 30 until its 60 at scale 2 is merged (the perfparity work); it moves to "60" here then.
    return gameId == "giants" || FirstEdition(gameId) == "swapforce" || MadeForSixty(gameId) ? "60" : "30";
}

bool MadeForSixty(std::string_view gameId) { return gameId == "ssa_wiiu" || IsCtrGame(gameId); }

bool NightmareFromStartOffered(std::string_view gameId)
{
    return FirstEdition(gameId) == "imaginators" || gameId == "swapforce" || gameId == "swapforce_wiiu" ||
           gameId == "trapteam" || gameId == "trapteam_wiiu";
}

bool FrameRateOffered(std::string_view gameId)
{
    return !IsCtrGame(gameId) && gameId != "racing" && gameId != "battlegrounds";
}

bool SharePickupsOffered(std::string_view gameId) { return gameId == "ssa"; }

bool FourPlayersOffered(std::string_view gameId) { return gameId == "ssa" || gameId == "trapteam"; }

bool HudEdgeOffered(std::string_view gameId) { return gameId == "ssa"; }

uint32_t CheatsOffered(std::string_view gameId)
{
    if (gameId == "ssa")
        return cheats::All;
    if (gameId == "swapforce" || gameId == "swapforce_wiiu")
        return cheats::Gold | cheats::Invincible | cheats::Revive | cheats::Multiplier;
    if (gameId == "ssa_wiiu" || gameId == "superchargers" || gameId == "superchargers_wiiu" ||
        FirstEdition(gameId) == "imaginators")
        return cheats::Gold | cheats::Invincible | cheats::Gates | cheats::Revive | cheats::Multiplier;
    if (gameId == "trapteam_wiiu")
        return cheats::Gold | cheats::Invincible | cheats::Multiplier;
    if (gameId == "giants" || gameId == "trapteam")
        return cheats::Multiplier; // their gold, health and gates live in the disc's scripts, not hooked yet
    return 0;
}

uint32_t CheatFactor(const LauncherConfig& config, const std::string& gameId, const std::string& key)
{
    if (const auto game = config.find(gameId); game != config.end())
        for (const std::string& name : { key, std::string("cheat_multiplier") })
            if (const auto value = game->second.find(name); value != game->second.end())
                if (const std::optional<uint32_t> factor = cheats::ParseMultiplier(value->second))
                    return *factor;
    return 1;
}

bool FrameGenerationOffered(std::string_view gameId)
{
    (void)gameId;
#if defined(_WIN32)
    return false;
#else
    return true;
#endif
}

bool WindowSizeOf(std::string_view value, int& width, int& height)
{
    const size_t x = value.find('x');
    auto number = [](std::string_view part, int& out) {
        if (part.empty() || part.size() > 5 ||
            !std::all_of(part.begin(), part.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return false;
        out = std::stoi(std::string(part));
        return out > 0;
    };
    int w = 0, h = 0;
    if (x == std::string_view::npos || !number(value.substr(0, x), w) || !number(value.substr(x + 1), h))
        return false;
    width = std::max(w, MinWindowWidth);
    height = std::max(h, MinWindowHeight);
    return true;
}

int ResolutionScaleOf(std::string_view value)
{
    if (value.empty() || value.size() > 2 ||
        !std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return 0;
    const int scale = std::stoi(std::string(value));
    return scale >= 1 && scale <= 10 ? scale : 0;
}

void ApplyGameVideo(LauncherConfig& config, std::string_view gameId)
{
    CopyVideo(config, GameVideoSection(gameId), "video");
    if (auto scale = config["video"].find("resolution_scale");
        scale != config["video"].end() && scale->second != "auto" && ResolutionScaleOf(scale->second) == 0)
        config["video"].erase(scale);
    // A game with no saved frame rate gets the one its page shows, never a saved one changed.
    config["video"].emplace("fps_limit", DefaultFrameRate(gameId));
    // Custom texture packs and the dump are greyed on the page until they come (0.9.4): off, whatever an older version saved.
    // The game reads its own section over [video], so the keys leave it.
    for (const char* key : { "texture_packs", "texture_dump" })
    {
        if (auto own = config.find(GameVideoSection(gameId)); own != config.end())
            own->second.erase(key);
        config["video"][key] = "0";
    }
}

void StoreGameVideo(LauncherConfig& config, std::string_view gameId)
{
    CopyVideo(config, "video", GameVideoSection(gameId));
}

unsigned MaxFrameRate(std::string_view gameId)
{
    (void)gameId;
    return 60;
}

void MigrateFrameRates(LauncherConfig& config)
{
    // Giants' cap, once ([launcher] giants_cap=1): its own copy only, a value chosen above 60 before the cap becomes 60.
    if (std::string& capped = config["launcher"]["giants_cap"]; capped != "1")
    {
        capped = "1";
        if (auto giants = config.find(GameVideoSection("giants")); giants != config.end())
            if (auto limit = giants->second.find("fps_limit");
                limit != giants->second.end() &&
                (limit->second == "0" || limit->second == "120" || limit->second == "144" || limit->second == "240"))
                limit->second = "60";
    }
    // Every video section's limit above 60 (and "display", up to 60) becomes 60: once for the first versions' values
    // ([launcher] frame_rates=1), once more when the page stopped offering more than 60 (0.9.4, frame_rates_cap=1).
    auto toSixty = [&](const char* marker, bool display) {
        std::string& done = config["launcher"][marker];
        if (done == "1")
            return;
        done = "1";
        for (auto& [name, section] : config)
        {
            bool video = name == "video" || (name.size() > 6 && name.compare(name.size() - 6, 6, ".video") == 0);
            if (auto limit = section.find("fps_limit");
                video && limit != section.end() &&
                (limit->second == "0" || limit->second == "120" || limit->second == "144" || limit->second == "240" ||
                    (display && limit->second == "display")))
                limit->second = "60";
        }
    };
    toSixty("frame_rates", false);
    toSixty("frame_rates_cap", true);
}

GameFolders FoldersOf(std::string_view gameId)
{
    GameFolders folders;
    folders.game = GameDataFolder(gameId);
    folders.saves = savebackup::Root(gameId);
    folders.player = progress::Folder(gameId);
    if (const fs::path files = GameFilesFolder(gameId); files != folders.game)
        folders.files = files;
    return folders;
}

bool GameIsRunning(const GameFolders& folders)
{
    return !folders.saves.empty() && savebackup::GameRunning(folders.saves);
}

GameDataSizes MeasureGameData(const GameFolders& folders)
{
    GameDataSizes sizes;
    for (const fs::path& path : SavePaths(folders))
        sizes.saves += BytesOf(path);
    for (const fs::path& path : CachePaths(folders))
        sizes.caches += BytesOf(path);
    std::error_code error;
    for (const fs::path& folder : GameRoots(folders))
        for (const fs::directory_entry& entry : ListDirectory(folder, error))
        {
            std::string name = datadir::Text(entry.path().filename());
            if (!Named(name, SaveNames) && !Named(name, CacheNames) && !Named(name, KeptNames) &&
                !IsGameLog(entry.path()))
                sizes.installed += BytesOf(entry.path());
        }
    return sizes;
}

DataResult ClearGameCaches(const GameFolders& folders)
{
    DataResult result = Refused(folders);
    if (!result.ok)
        return result;
    for (const fs::path& path : CachePaths(folders))
        Remove(path, result);
    return result;
}

DataResult DeleteGameData(const GameFolders& folders)
{
    DataResult result = Refused(folders);
    if (!result.ok)
        return result;
    // An override may name the game folder or one of its parents. Deleting saves must never remove the game too.
    if (!folders.saves.empty() && (!Deletable(folders.saves) || Holds(folders.saves, folders.game)))
    {
        result.ok = false;
        result.error = Tr("The data folder isn't safe to remove.");
        return result;
    }
    for (const fs::path& path : SavePaths(folders))
        Remove(path, result);
    for (const fs::path& path : CachePaths(folders))
        Remove(path, result);
    return result;
}

bool IsDiscImage(const fs::path& path, const std::vector<fs::path>& images)
{
    std::string extension = datadir::Text(path.extension());
    for (char& c : extension)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    if (extension == ".iso" || extension == ".xiso" || extension == ".rvz" || extension == ".wua" ||
        extension == ".xapk")
        return true;
    std::error_code error;
    if (fs::is_regular_file(path / "code" / "app.xml", error)) // a Wii U game's or update's folder, chosen or not
        return true;
    for (const fs::path& image : images)
        if (!image.empty() &&
            (path.lexically_normal() == image.lexically_normal() || fs::equivalent(path, image, error)))
            return true;
    return false;
}

DataResult UninstallGame(const GameFolders& folders, LauncherConfig& config)
{
    DataResult result = Refused(folders);
    if (!result.ok)
        return result;
    // Saves overridden to the game folder (or a parent): its entries are the saves, none of them is the game's to remove.
    if (!folders.saves.empty() && Holds(folders.saves, folders.game))
    {
        result.ok = false;
        result.error = Tr("The data folder isn't safe to remove.");
        return result;
    }
    std::vector<fs::path> discs;
    for (const auto& [section, values] : config)
        for (const char* key : { "iso", "update", "languages_disc" })
            if (auto iso = values.find(key); iso != values.end() && !iso->second.empty())
                discs.push_back(datadir::FromText(iso->second));
    std::error_code error;
    for (const fs::path& folder : GameRoots(folders))
        for (const fs::directory_entry& entry : ListDirectory(folder, error))
        {
            std::string name = datadir::Text(entry.path().filename());
            if (PlayerDataName(name, SaveNames) || PlayerDataName(name, KeptNames) || name == "portraits" ||
                name == "launcher-cache" || Holds(entry.path(), folders.saves) ||
                (!folders.saves.empty() && Holds(entry.path(), savebackup::BackupRoot(folders.saves))) ||
                HoldsDisc(entry.path(), discs))
                continue;
            Remove(entry.path(), result);
        }
    // The game's folder in the games folder goes once nothing is left in it; the games folder itself stays.
    if (const fs::path files = FilesRoot(folders); !files.empty() && fs::is_empty(files, error))
        fs::remove(files, error);
    // What the settings file knows of a build in these folders: the game is no longer installed.
    for (auto section = config.begin(); section != config.end();)
    {
        auto runtime = section->second.find("runtime");
        bool build = section->first.rfind("install.", 0) == 0 && runtime != section->second.end();
        if (build)
        {
            build = false;
            for (const fs::path& folder : { folders.game, folders.files })
            {
                if (folder.empty())
                    continue;
                fs::path relative = datadir::FromText(runtime->second).lexically_relative(folder);
                build = build || (!relative.empty() && *relative.begin() != "..");
            }
        }
        section = build ? config.erase(section) : std::next(section);
    }
    return result;
}
