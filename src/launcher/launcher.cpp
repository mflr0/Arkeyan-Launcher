#include "launcher/android_package.h"
#include "launcher/launcher.h"
#include "launcher/atomic_file.h"
#include "launcher/edition_file.h"
#include "launcher/env.h"
#include "launcher/game_install.h"
#include "launcher/i18n.h"
#include "launcher/sha256.h"
#include "launcher/updater.h"
#include "launcher/ui/launcher_ui.h"
#include "shared/collection/datadir.h"
#include "shared/art/alchemy_archive.h"
#include "shared/collection/game_data.h"
#include "shared/disc/ctr.h"
#include "shared/disc/languages.h"
#include "shared/disc/wii_disc.h"
#include "shared/disc/wiiu_title.h"
#include "shared/disc/wua.h"
#include "shared/wiiu/loader/rpx.h"
#include "shared/vfs.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <image.h>
#include <iterator>
#include <optional>
#include <xdbf_wrapper.h>

#ifdef __APPLE__
#include <CoreGraphics/CoreGraphics.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace
{
    constexpr uint32_t XexMagic = 0x58455832; // "XEX2"
    constexpr uint32_t XexHeaderResourceInfo = 0x000002FF;
    constexpr uint32_t XexHeaderExecutionInfo = 0x00040006;
    constexpr uint32_t XexHeaderFileFormatInfo = 0x000003FF;
    constexpr uint32_t XexHeaderImportLibraries = 0x000103FF;

    // SPA (title XDBF) ids of the title's own name string and icon image.
    constexpr uint16_t TitleNameStringId = 0x8000;
    constexpr uint64_t TitleIconImageId = 0x8000;

#ifdef __APPLE__
    constexpr char SelectAgainHint[] = "hold Shift (or Option) while the app starts, or start it with --launcher";
    constexpr char PermissionHint[] =
        N_("\n\nAllow access in System Settings > Privacy & Security > Files and Folders.");
#else
    constexpr char SelectAgainHint[] = "hold Shift while the app starts, or start it with --launcher";
    constexpr char PermissionHint[] = "";
#endif

    uint32_t ReadBE32(const uint8_t* p)
    {
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }

    // Value of an XEX2 optional header: inline data, or the file offset of its data. Bounds-checked, as the
    // file comes from the player.
    std::optional<uint32_t> FindXexHeader(const std::vector<uint8_t>& xex, uint32_t key)
    {
        if (xex.size() < 0x18 || ReadBE32(xex.data()) != XexMagic)
            return {};
        uint32_t count = ReadBE32(&xex[0x14]);
        if (count > (xex.size() - 0x18) / 8)
            return {};
        for (uint32_t i = 0; i < count; i++)
        {
            if (ReadBE32(&xex[0x18 + i * 8]) == key)
                return ReadBE32(&xex[0x18 + i * 8 + 4]);
        }
        return {};
    }

    // Whether XenonUtils' image loader, which trusts the header, can read this file: the header, the security and file
    // format infos, the first compressed block and the import table are in bounds (the next blocks are checked by their
    // hash chain inside the loader). Called before decrypting an unverified default.xex: a damaged or invented file is
    // refused instead of crashing the loader.
    bool XexImageReadable(const std::vector<uint8_t>& xex)
    {
        if (xex.size() < 0x18 || ReadBE32(xex.data()) != XexMagic)
            return false;
        const uint64_t size = xex.size(), header = ReadBE32(&xex[0x08]), security = ReadBE32(&xex[0x10]);
        const uint64_t count = ReadBE32(&xex[0x14]);
        if (header > size || header < 0x18 + count * 8 || security + 0x180 > header)
            return false;
        const uint64_t imageSize = ReadBE32(&xex[security + 4]);
        if (imageSize < 0x1000 || imageSize > (512u << 20))
            return false;
        const auto format = FindXexHeader(xex, XexHeaderFileFormatInfo);
        if (!format || *format + 8 > header)
            return false;
        const uint64_t infoSize = ReadBE32(&xex[*format]);
        const unsigned encryption = unsigned(xex[*format + 4]) << 8 | xex[*format + 5];
        const unsigned compression = unsigned(xex[*format + 6]) << 8 | xex[*format + 7];
        if (infoSize < 8 || *format + infoSize > header || encryption > 1 || compression > 2)
            return false;
        if (auto imports = FindXexHeader(xex, XexHeaderImportLibraries))
        {
            if (*imports + 12 > header || *imports + ReadBE32(&xex[*imports]) > header ||
                uint64_t(ReadBE32(&xex[*imports + 4])) + 12 > ReadBE32(&xex[*imports]))
                return false;
        }
        const uint64_t data = size - header;
        if (compression == 0) // stored
            return imageSize <= data;
        if (compression == 1) // basic: data and zero runs
        {
            uint64_t stored = 0;
            for (uint64_t at = *format + 8; at + 8 <= *format + infoSize; at += 8)
                stored += ReadBE32(&xex[at]);
            return stored <= data;
        }
        // LZX: the window, then the first block's size and hash (each block holds the next one's).
        if (infoSize < 8 + 4 + 24)
            return false;
        const uint64_t window = ReadBE32(&xex[*format + 8]), firstBlock = ReadBE32(&xex[*format + 12]);
        return window >= 0x8000 && window <= 0x200000 && (window & (window - 1)) == 0 && firstBlock >= 24 &&
               firstBlock <= data;
    }

    struct ExecutionInfo
    {
        uint32_t mediaId;
        uint32_t version;
        uint32_t titleId;
    };

    std::optional<ExecutionInfo> ReadExecutionInfo(const std::vector<uint8_t>& xex)
    {
        auto offset = FindXexHeader(xex, XexHeaderExecutionInfo);
        if (!offset || *offset > xex.size() || xex.size() - *offset < 0x18)
            return {};
        const uint8_t* info = &xex[*offset];
        return ExecutionInfo{ ReadBE32(info), ReadBE32(info + 4), ReadBE32(info + 12) };
    }

    std::string FormatVersion(uint32_t version)
    {
        return fmt::format(
            "{}.{}.{}.{}", version >> 28, (version >> 24) & 0xF, (version >> 8) & 0xFFFF, version & 0xFF);
    }

    // The XEX2 security info's region mask (0x178 into it; its offset is at 0x10): the consoles the disc runs on.
    std::optional<uint32_t> ReadRegion(const std::vector<uint8_t>& xex)
    {
        if (xex.size() < 0x14)
            return {};
        uint32_t security = ReadBE32(&xex[0x10]);
        if (security == 0 || security > xex.size() || xex.size() - security < 0x17C)
            return {};
        return ReadBE32(&xex[security + 0x178]);
    }

    std::string RegionText(uint32_t region)
    {
        if (region == 0xFFFFFFFF)
            return fmt::format("{:08X} (region free)", region);
        std::string names;
        const std::pair<uint32_t, const char*> areas[] = { { 0x000000FF, "North America" },
            { 0x0000FF00, "Japan and Asia" }, { 0x00FF0000, "Europe and Australia" } };
        for (const auto& [mask, name] : areas)
            if (region & mask)
                names += (names.empty() ? "" : ", ") + std::string(name);
        return names.empty() ? fmt::format("{:08X}", region) : fmt::format("{:08X} ({})", region, names);
    }

    std::string_view Trim(std::string_view text)
    {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
            text.remove_prefix(1);
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
            text.remove_suffix(1);
        return text;
    }

    bool SelectionKeyHeld()
    {
#ifdef __APPLE__
        // Asked from the window server: SDL only learns modifier state from window events.
        CGEventFlags flags = CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState);
        return (flags & (kCGEventFlagMaskAlternate | kCGEventFlagMaskShift)) != 0;
#elif defined(_WIN32)
        return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
#else
        return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
#endif
    }

    void ShowError(const GameInfo& game, const std::string& message, bool interactive)
    {
        fprintf(stderr, "%s\n", message.c_str());
        if (interactive)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, game.name, message.c_str(), nullptr);
    }

}

std::string Sha256Hex(std::span<const uint8_t> data)
{
    Sha256 hash;
    hash.Update(data);
    return hash.FinishHex();
}

std::string ReadRvzDiscId(std::span<const uint8_t> header)
{
    // RVZ: the second header begins at 0x48, with the disc header copy at its offset 0x10.
    constexpr size_t DiscHeader = 0x58;
    if (header.size() < DiscHeader + 0x80 || memcmp(header.data(), "RVZ\x01", 4) != 0 ||
        ReadBE32(header.data() + 0x0C) < 0x90 || ReadBE32(header.data() + 0x48) != 2 ||
        ReadBE32(header.data() + DiscHeader + 0x18) != 0x5D1C9EA3)
        return {};
    std::string id(reinterpret_cast<const char*>(header.data() + DiscHeader), 6);
    for (char c : id)
        if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9'))
            return {};
    return id;
}

const GameInfo* WiiUGameOfFolder(const std::string& path, bool* update)
{
    disc::WiiUFolder folder;
    disc::WiiUProblem problem;
    const std::filesystem::path root = disc::WiiUTitleFolder(datadir::FromText(path));
    if (root.empty() || !disc::ReadWiiUFolder(root, folder, problem))
        return nullptr;
    const std::string id = fmt::format("{:016X}", disc::WiiUGameOf(folder.titleId));
    for (const GameInfo& game : g_games)
        if (game.platform == GamePlatform::WiiU &&
            (id == game.discId || (game.product != nullptr && folder.product.starts_with(game.product))))
        {
            if (update != nullptr)
                *update = folder.IsUpdate();
            return &game;
        }
    return nullptr;
}

namespace
{
    // What Arkeyan-Builder takes, too: a file under another name is not one.
    bool IsCtrFileName(const std::string& path)
    {
        std::string extension = datadir::Text(datadir::FromText(path).extension());
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return char(std::tolower(c)); });
        return extension == ".3ds" || extension == ".cci" || extension == ".cia" || extension == ".cxi";
    }

    // What the reader (shared/disc/ctr.cpp) says, for the player.
    std::string CtrProblem(std::string_view error)
    {
        if (error.starts_with("encrypted"))
            return Tr("This 3DS file is encrypted. Choose a decrypted copy.");
        if (error.starts_with("not a 3DS file"))
            return Tr("Choose the game's decrypted 3DS file (.3ds, .cci, .cia or .cxi).");
        return Tr("This file is incomplete. Copy or download it again.");
    }

    const GameInfo* CtrGameOf(const disc::CtrTitle& title)
    {
        const std::string& code = title.ProductCode(); // "CTR-P-ASPP": the media, the game, the region
        for (const GameInfo& game : g_games)
            if (game.platform == GamePlatform::N3DS && code.size() == 10 && code.compare(6, 3, game.product) == 0)
                return &game;
        return nullptr;
    }

    GameSourceCheck CheckCtr(
        const std::string& path, const GameInfo& game, const std::function<void(float, std::string_view)>& report)
    {
        using enum GameSourceStatus;
        report(0.03f, Tr("Checking the file"));
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(path.c_str(), &info))
            return { NotFound, Tr("The file isn't there. Choose it again.") };
        if (info.type != SDL_PATHTYPE_FILE || !IsCtrFileName(path))
            return { NotXboxDisc, CtrProblem("not a 3DS file") };
        disc::CtrTitle title;
        std::string error;
        if (!title.Open(path.c_str(), error))
            return { error.starts_with("damaged") ? Damaged : NotXboxDisc, CtrProblem(error) };
        const GameInfo* other = CtrGameOf(title);
        if (other == nullptr || std::string_view(other->id) != game.id)
            return { WrongGame,
                Tf("This file is {}, not {}.",
                    other != nullptr ? std::string(other->name)
                                     : Tf("another game (title ID {:08X})", uint32_t(title.ProgramId())),
                    game.name),
                {}, other != nullptr ? other->id : "" };
        std::vector<uint8_t> code;
        if (!title.Code(code, error))
            return { Damaged, CtrProblem(error) };
        report(0.80f, Tr("Comparing with the supported releases"));
        const std::string sha256 = Sha256Hex(code);
        GameSourceCheck check{ Ok, {}, "ctr-" + sha256 };
        // The console's own languages, which its file does not list: the game reads one it lacks as English.
        check.languages.text = check.languages.voice = { "en", "fr", "de", "es", "it", "nl", "pt" };
        check.version = disc::WiiURegion(title.ProductCode()); // the same last letters
        check.untested = sha256 != game.ctrCodeSha256;
        if (check.untested)
            check.discDetails = fmt::format("Arkeyan Launcher {}: a 3DS edition it doesn't know\nGame: {} ({})\n"
                                            "Product: {}{}\nTitle ID: {:016X}\n.code: {} bytes, SHA-256 {}\n",
                LauncherVersion(), game.name, game.id, title.ProductCode(),
                check.version.empty() ? "" : " (" + check.version + ")", title.ProgramId(), code.size(), sha256);
        report(1.0f, Tr("Verified"));
        return check;
    }
}

const GameInfo* CtrGameOfFile(const std::string& path, std::string* problem)
{
    disc::CtrTitle title;
    std::string error;
    if (title.Open(path.c_str(), error))
        return CtrGameOf(title);
    if (problem != nullptr && !error.starts_with("not a 3DS file"))
        *problem = CtrProblem(error);
    return nullptr;
}

std::string VersionText(const GameInfo& game, const GameSourceCheck& check)
{
    if (game.platform == GamePlatform::N3DS)
    {
        const std::string region = Tr(check.version == "Europe"          ? N_("Europe")
                                      : check.version == "North America" ? N_("North America")
                                      : check.version == "Japan"         ? N_("Japan")
                                                                         : N_("Another region"));
        return check.untested ? Tf("{}, never tested", region) : region;
    }
    const std::string base = game.wiiu.front().version;
    const std::string version = check.version.empty() || check.version == base
                                    ? Tf("Version {}", base)
                                    : Tf("Version {} with update {}", base, check.version);
    return check.untested ? Tf("{}, never tested", version) : version;
}

namespace
{
    GameSourceCheck CheckWiiU(const std::string& path, const std::string& update, const GameInfo& game,
        const std::function<void(float, std::string_view)>& report)
    {
        using enum GameSourceStatus;
        const std::filesystem::path base = datadir::FromText(path);
        std::error_code error;
        if (!update.empty() && !std::filesystem::exists(datadir::FromText(update), error))
            return { NotFound, Tr("The update isn't there. Choose it again, or remove the update.") };
        disc::WiiUTitle title;
        switch (title.Open(base, datadir::FromText(update)))
        {
        case disc::WiiUProblem::None: break;
        case disc::WiiUProblem::Damaged: return { Damaged, Tr("This file is incomplete. Copy or download it again.") };
        case disc::WiiUProblem::UpdateAlone:
            return { NotXboxDisc, Tr("This is only the update. Choose the game first.") };
        case disc::WiiUProblem::NotAnUpdate:
        case disc::WiiUProblem::OtherUpdate:
            return { WrongVersion, Tr("This update is for another game or another region.") };
        case disc::WiiUProblem::NotAFolder:
        case disc::WiiUProblem::NotAGame:
            return { NotXboxDisc,
                Tr("Choose the game's .wua or its decrypted folder, with code, content and meta inside.") };
        }
        const GameInfo* other = WiiUGameOfFolder(path);
        if (other == nullptr || std::string_view(other->id) != game.id)
        {
            return { WrongGame,
                Tf("This file is {}, not {}.",
                    other != nullptr ? std::string(other->name)
                                     : Tf("another game (title ID {:08X})", uint32_t(title.TitleId())),
                    game.name),
                {}, other != nullptr ? other->id : "" };
        }
        report(0.30f, Tr("Checking the file"));
        const char* rpx = game.wiiu.front().rpx;
        std::string executable;
        if (!title.Read(rpx, executable) || executable.empty())
            return { Damaged, Tr("This file is incomplete. Copy or download it again.") };
        const std::vector<uint8_t> bytes(executable.begin(), executable.end());
        report(0.80f, Tr("Comparing with the supported releases"));
        const std::string sha256 = Sha256Hex(bytes);
        const auto release = std::find_if(
            game.wiiu.begin(), game.wiiu.end(), [&](const WiiURelease& known) { return sha256 == known.rpxSha256; });
        GameSourceCheck check{ Ok, {}, "wiiu-" + sha256 };
        if (release != game.wiiu.end())
            check.version = release->version;
        else
        {
            wiiu::loader::Rpx read;
            std::string why;
            if (!wiiu::loader::ReadRpx(bytes.data(), bytes.size(), read, why))
                return { Damaged, Tr("This file is incomplete. Copy or download it again.") };
            check.untested = true;
            check.version = title.HasUpdate() ? fmt::format("{}", title.Version()) : game.wiiu.front().version;
            const std::string region = disc::WiiURegion(title.Product());
            check.discDetails = fmt::format("Arkeyan Launcher {}: a Wii U edition it doesn't know\nGame: {} ({})\n"
                                            "Product: {}{}\nTitle ID: {:016X}\nVersion: {}{}\n",
                LauncherVersion(), game.name, game.id, title.Product().empty() ? "not known" : title.Product(),
                region.empty() ? "" : " (" + region + ")", title.TitleId(), title.Version(),
                title.HasUpdate() ? " (update)" : "");
        }
        DiscFileSystem files;
        if (files.Open(path.c_str()))
        {
            std::vector<std::string> names;
            for (const auto& entry : files.Files())
                names.push_back(entry.first);
            check.languages = WithAddedLanguages(game, art::LanguagesOnDisc(game.id, names, {}));
        }
        if (!title.HasUpdate())
            check.updateBeside =
                datadir::Text(disc::FindWiiUFolderBeside(title.Base(), disc::WiiUUpdateOf(title.TitleId())));
        report(1.0f, Tr("Verified"));
        return check;
    }
}

GameSourceCheck CheckGameSource(
    const std::string& path, const GameInfo& game, const GameSourceProgress& progress, const std::string& update)
{
    using enum GameSourceStatus;
    auto report = [&](float fraction, std::string_view step) {
        if (progress)
            progress(fraction, step);
    };

    if (game.platform == GamePlatform::N3DS || IsCtrFileName(path))
        return CheckCtr(path, game, report);
    const bool phone = game.platform == GamePlatform::Android, wiiu = game.platform == GamePlatform::WiiU;
    report(0.03f, phone || wiiu ? Tr("Checking the file") : Tr("Looking for the disc image"));
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info))
        return { NotFound, SourceText(game, N_("The disc image isn't there. Choose it again."),
                               N_("The file isn't there. Choose it again.")) };
    if (wiiu && (info.type == SDL_PATHTYPE_DIRECTORY || !disc::WiiUTitleFolder(datadir::FromText(path)).empty()))
        return CheckWiiU(path, update, game, report);
    // A folder is only the copy of the game data (shared/collection/game_data.h); the disc reader reads it like an image.
    const bool copy = info.type == SDL_PATHTYPE_DIRECTORY;
    if (const GameInfo* other =
            copy || disc::WuaArchive::IsWua(datadir::FromText(path)) ? WiiUGameOfFolder(path) : nullptr)
        return { WrongGame, Tf("This file is {}, not {}.", other->name, game.name), {}, other->id };
    if (copy && (game.platform != GamePlatform::Xbox360 ||
                    !std::filesystem::exists(datadir::FromText(path) / gamedata::ManifestName)))
        return { Folder, phone                                ? Tr("Choose the game's .xapk or .apk.")
                         : game.platform == GamePlatform::Wii ? Tr("Choose a Wii disc image (.rvz).")
                                                              : Tr("That's a folder: choose the disc image (.iso).") };
    if (!copy && androidpackage::IsPackageName(path))
        return androidpackage::Check(path, game, progress);

    if (!phone)
        report(0.10f, Tr("Opening the disc image"));
    if (!copy)
    {
        SDL_IOStream* file = SDL_IOFromFile(path.c_str(), "rb");
        if (file == nullptr)
            return { Unreadable, Tf("Can't read the disc image ({}).{}", SDL_GetError(), Tr(PermissionHint)) };
        uint8_t header[0xD8]{};
        const size_t read = SDL_ReadIO(file, header, sizeof header);
        SDL_CloseIO(file);
        if (read >= 4 && memcmp(header, "RVZ\x01", 4) == 0)
        {
            const std::string id = ReadRvzDiscId({ header, read });
            if (id.empty())
                return { Damaged, Tr("The disc image is incomplete. Copy the disc again.") };
            const GameInfo* racing = FindGame("racing");
            const bool isRacing = id.starts_with("SKN") && id.ends_with("52");
            if (game.platform != GamePlatform::Wii || !isRacing)
                return { WrongGame,
                    Tf("This disc image is {}, not {}.", isRacing ? racing->name : Tr("another game"), game.name), {},
                    isRacing ? "racing" : "" };
            if (game.discId == nullptr || id != game.discId)
            {
                GameSourceCheck check{ WrongVersion,
                    Tr("This disc edition isn't supported yet. Choose another edition.") };
                // For a "New disc edition" issue: the ids of the disc header the RVZ keeps uncompressed.
                check.discDetails = fmt::format(
                    "Arkeyan Launcher {}: a disc edition it doesn't know\nGame: {}\nDisc ID: {}\nRevision: {}\n",
                    LauncherVersion(), game.name, id, header[0x58 + 7]);
                return check;
            }
            report(1.0f, Tr("Verified"));
            return { Ok, {}, "rvz-" + id };
        }
    }

    if (!phone)
        report(0.25f, Tr("Reading the Xbox 360 disc layout"));
    DiscFileSystem disc;
    if (!disc.Open(path.c_str()))
        return { NotXboxDisc,
            wiiu    ? Tr("Choose the game's .wua or its decrypted folder, with code, content and meta inside.")
            : phone ? Tr("Choose the game's .xapk or .apk.")
            : game.platform == GamePlatform::Wii ? Tr("Choose a Wii disc image (.rvz).")
                                                 : Tr("Not an Xbox 360 disc image, or the file is incomplete.") };

    report(0.42f, Tr("Finding default.xex"));
    const DiscFileSystem::Entry* entry = disc.Find("default.xex");
    if (entry == nullptr || entry->directory)
        return { NotXbox360Game, Tr("Not an Xbox 360 game, or the image is incomplete.") };

    report(0.55f, Tr("Reading default.xex"));
    std::vector<uint8_t> xex = disc.ReadAll("default.xex");
    if (xex.size() != entry->size)
        return { Damaged, Tr("The disc image is incomplete. Copy the disc again.") };

    report(0.70f, Tr("Checking the Xbox 360 executable"));
    auto execution = ReadExecutionInfo(xex);
    if (!execution)
        return { Damaged, Tr("The disc image is damaged. Copy the disc again.") };

    const GameInfo* owner = nullptr;
    for (const GameInfo& candidate : g_games)
    {
        for (const GameRelease& release : candidate.releases)
        {
            if (release.titleId == execution->titleId)
                owner = &candidate;
        }
    }
    if (owner != &game)
    {
        std::string found = owner != nullptr ? owner->name : Tf("another game (title ID {:08X})", execution->titleId);
        return { WrongGame, Tf("This disc image is {}, not {}.", found, game.name), {},
            owner != nullptr ? owner->id : "" };
    }

    // The disc's languages, from its files' names. Trap Team's are entries inside two or three of its archives: their
    // names, read from the headers.
    auto languages = [&] {
        std::vector<std::string> names;
        for (const auto& file : disc.Files())
            names.push_back(file.first);
        auto archiveNames = [&disc](const std::string& path) {
            std::vector<std::string> entries;
            const DiscFileSystem::Entry* file = disc.Find(path);
            if (file == nullptr || file->directory)
                return entries;
            auto archive = art::alchemy::IgaArchive::Open(
                [&](uint64_t offset, size_t size, uint8_t* out) {
                    return disc.Read(*file, offset, out, uint32_t(size)) == size;
                },
                file->size);
            for (size_t i = 0; archive && i < archive->Count(); i++)
                entries.push_back(archive->Name(i));
            return entries;
        };
        return art::LanguagesOnDisc(game.id, names, archiveNames);
    };

    report(0.84f, Tr("Fingerprinting default.xex (SHA-256)"));
    std::string sha256 = Sha256Hex(xex);
    report(0.97f, Tr("Comparing with the supported releases"));
    for (const GameRelease& release : game.releases)
    {
        if (sha256 == release.defaultXexSha256)
        {
            report(1.0f, Tr("Verified"));
            return { Ok, {}, sha256, {}, languages() };
        }
    }
    // Another edition of the same game code (only the XEX header differs: region, media ID, version): it runs as that release.
    report(0.98f, Tr("Comparing the game code with the supported releases"));
    std::string imageSha256;
    size_t imageSize = 0;
    if (XexImageReadable(xex))
        if (Image image = Image::ParseImage(xex.data(), xex.size()); image.data != nullptr)
        {
            imageSize = image.size;
            imageSha256 = Sha256Hex({ image.data.get(), imageSize });
        }
    for (const GameRelease& release : game.releases)
    {
        if (!imageSha256.empty() && imageSha256 == release.imageSha256)
        {
            report(1.0f, Tr("Verified"));
            return { Ok, {}, sha256, {}, languages() };
        }
    }
    for (const GameRelease& release : game.releases)
    {
        if (release.mediaId == execution->mediaId && release.version == execution->version)
        {
            return { Damaged,
                Tf("This looks like the {} disc of {}, but it's damaged or modified. Copy the disc again.",
                    release.label, game.name) };
        }
    }

    GameSourceCheck check{ WrongVersion, Tf("This {} disc doesn't work in the launcher yet.", game.name) };
    // For a "New disc edition" issue: ids, sizes and the executable's hash. No path, no name, no game bytes.
    const std::optional<uint32_t> region = ReadRegion(xex);
    const art::DiscLanguages& found = check.languages = languages();
    auto join = [](const std::vector<std::string>& codes) {
        std::string text;
        for (const std::string& code : codes)
            text += (text.empty() ? "" : ", ") + code;
        return text;
    };
    std::error_code sizeError;
    const uintmax_t discSize = copy ? 0 : std::filesystem::file_size(datadir::FromText(path), sizeError);
    check.discDetails = fmt::format("Arkeyan Launcher {}: a disc edition it doesn't know\n", LauncherVersion());
    check.discDetails += fmt::format("Game: {} ({})\nTitle ID: {:08X}\nMedia ID: {:08X}\nVersion: {}\n", game.name,
        game.id, execution->titleId, execution->mediaId, FormatVersion(execution->version));
    check.discDetails += fmt::format("Region: {}\n", region ? RegionText(*region) : "not known");
    check.discDetails += fmt::format(
        "Languages: {}\n", found.text.empty() && found.voice.empty()
                               ? std::string("not known")
                               : fmt::format("text {}; voices {}", found.text.empty() ? "not known" : join(found.text),
                                     found.voice.empty() ? "not known" : join(found.voice)));
    check.discDetails += fmt::format("default.xex: {} bytes, SHA-256 {}\n", xex.size(), sha256);
    check.discDetails +=
        imageSha256.empty()
            ? std::string("Loaded image: not readable\n")
            : fmt::format("Loaded image: {} bytes, SHA-256 {} (another game code than the supported releases')\n",
                  imageSize, imageSha256);
    check.discDetails += copy        ? std::string("Disc image: a copy of the game data (a folder)\n")
                         : sizeError ? std::string("Disc image: size not known\n")
                                     : fmt::format("Disc image: {} bytes\n", discSize);
    return check;
}

Image ReadDiscImage(const std::string& path)
{
    DiscFileSystem disc;
    if (!disc.Open(path.c_str()))
        return {};
    const std::vector<uint8_t> xex = disc.ReadAll("default.xex");
    return XexImageReadable(xex) ? Image::ParseImage(xex.data(), xex.size()) : Image{};
}

std::vector<FoundDisc> FindDiscs(const std::string& folder)
{
    std::vector<std::filesystem::path> images;
    std::vector<FoundDisc> found;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(datadir::FromText(folder), error))
    {
        if (!entry.is_symlink(error) && (entry.is_directory(error) || disc::WuaArchive::IsWua(entry.path())))
        {
            bool update = false;
            const std::string path = datadir::Text(entry.path());
            const GameInfo* game = WiiUGameOfFolder(path, &update);
            if (game != nullptr && !update &&
                std::none_of(found.begin(), found.end(), [&](const FoundDisc& disc) { return disc.game == game->id; }))
                found.push_back({ game->id, datadir::Text(disc::WiiUTitleFolder(entry.path())) });
            continue;
        }
        std::string extension = datadir::Text(entry.path().extension());
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return char(std::tolower(c)); });
        if ((extension == ".iso" || extension == ".rvz" || IsCtrFileName(datadir::Text(entry.path())) ||
                androidpackage::IsPackageName(extension)) &&
            !entry.is_symlink(error) && entry.is_regular_file(error))
            images.push_back(entry.path());
    }
    std::sort(images.begin(), images.end());
    // Checked as the Wii game: another game's file then always names it (WrongGame), whatever its edition or state.
    const auto wii = std::find_if(
        g_games.begin(), g_games.end(), [](const GameInfo& game) { return game.platform == GamePlatform::Wii; });
    if (wii == g_games.end())
        return found;
    for (const auto& image : images)
    {
        const std::string path = datadir::Text(image);
        const GameSourceCheck check = CheckGameSource(path, *wii);
        const std::string game =
            check.status == GameSourceStatus::WrongGame ? check.otherGame
            : check.status == GameSourceStatus::Ok || check.status == GameSourceStatus::WrongVersion
                ? std::string(wii->id)
                : std::string();
        if (!game.empty() &&
            std::none_of(found.begin(), found.end(), [&](const FoundDisc& disc) { return disc.game == game; }))
            found.push_back({ game, path });
    }
    return found;
}

TitleMetadata ReadTitleMetadata(const std::vector<uint8_t>& xex)
{
    TitleMetadata metadata;
    auto execution = ReadExecutionInfo(xex);
    auto table = FindXexHeader(xex, XexHeaderResourceInfo);
    if (!execution || !table || *table > xex.size() - 4)
        return metadata;
    metadata.titleId = execution->titleId;

    // Resource table: its size, then { name[8], address, size } entries. The title's XDBF is named after its title ID.
    uint32_t tableSize = std::min<uint64_t>(ReadBE32(&xex[*table]), xex.size() - *table);
    std::string name = fmt::format("{:08X}", execution->titleId);
    for (uint32_t position = 4; position + 16 <= tableSize; position += 16)
    {
        const uint8_t* resource = &xex[*table + position];
        if (memcmp(resource, name.data(), 8) != 0)
            continue;

        uint32_t address = ReadBE32(resource + 8);
        uint32_t size = ReadBE32(resource + 12);
        Image image = Image::ParseImage(xex.data(), xex.size());
        if (image.data == nullptr || address < image.base || address - image.base > image.size ||
            size > image.size - (address - image.base))
            break;

        XDBFWrapper xdbf(image.data.get() + (address - image.base), size);
        if (xdbf.pBuffer == nullptr)
            break;
        metadata.name = xdbf.GetString(XDBF_LANGUAGE_ENGLISH, TitleNameStringId);
        if (XDBFBlock icon = xdbf.GetResource(XDBF_SPA_NAMESPACE_IMAGE, TitleIconImageId))
            metadata.iconPng.assign(icon.pBuffer, icon.pBuffer + icon.BufferSize);
        break;
    }
    return metadata;
}

// "<option><game>=<path>", as --disc-ssa=game.iso.
static bool TakeGameFile(
    std::string_view argument, std::string_view option, std::vector<std::pair<std::string, std::string>>& files)
{
    const size_t equals = argument.find('=');
    if (!argument.starts_with(option) || equals == std::string_view::npos)
        return false;
    files.emplace_back(argument.substr(option.size(), equals - option.size()), argument.substr(equals + 1));
    return true;
}

LauncherArguments ParseLauncherArguments(int argc, const char* const* argv)
{
    LauncherArguments arguments;
    for (int i = 1; i < argc; i++)
    {
        std::string_view argument = argv[i];
        if (argument == "--play")
            arguments.play = true;
        else if (argument == "--help" || argument == "-h")
            arguments.help = true;
        else if (argument == "--after-update")
            arguments.afterUpdate = true;
        else if (argument == "--game" && i + 1 < argc)
            arguments.game = argv[++i];
        else if (argument.rfind("--game=", 0) == 0)
            arguments.game = std::string(argument.substr(7));
        else if (argument == "--toybox" && i + 1 < argc)
            arguments.toybox = argv[++i];
        else if (argument == "--disc-digest" && i + 1 < argc)
            arguments.discDigest = argv[++i];
        else if (argument == "--edition-file" && i + 1 < argc)
            arguments.editionFile = argv[++i];
        else if (argument == "--prepare")
            arguments.prepare = true;
        else if (argument == "--download-compiler")
            arguments.downloadCompiler = true;
        else if (argument == "--no-play")
            arguments.noPlay = true;
        else if (argument == "--fullscreen" || argument == "--windowed" || argument.starts_with("--scale=") ||
                 argument.starts_with("--fps-limit=") || argument.starts_with("--vsync="))
            arguments.run.options.emplace_back(argument);
        else if (argument.starts_with("--language="))
            arguments.run.language = argument.substr(11);
        else if (!TakeGameFile(argument, "--disc-", arguments.discs) &&
                 !TakeGameFile(argument, "--update-", arguments.updates) &&
                 !TakeGameFile(argument, "--languages-", arguments.languages))
            arguments.unknown.emplace_back(argument);
    }
    arguments.play = arguments.play && !arguments.noPlay;
    return arguments;
}

std::vector<std::string> SystemLanguages()
{
    std::vector<std::string> codes;
    int count = 0;
    if (SDL_Locale** locales = SDL_GetPreferredLocales(&count))
    {
        for (int i = 0; i < count; i++)
        {
            std::string code = locales[i]->language != nullptr ? locales[i]->language : "";
            codes.push_back(code == "nb" || code == "nn" ? "no" : code);
        }
        SDL_free(locales);
    }
    return codes;
}

bool ManagedByRecompLauncher()
{
    const char* value = SDL_getenv("RECOMPLAUNCHER");
    return value != nullptr && std::string_view(value) == "1";
}

void UseRecompLauncherData()
{
#if defined(_WIN32)
    const wchar_t* folder = _wgetenv(L"RECOMPLAUNCHER_DATA");
    const bool given = folder != nullptr && *folder != L'\0';
#else
    const char* folder = arkeyanenv::Get("RECOMPLAUNCHER_DATA");
    const bool given = folder != nullptr && *folder != '\0';
#endif
    std::error_code error;
    const char* own = arkeyanenv::Get("ARKEYAN_DATA");
    if (!given || (own != nullptr && *own != '\0') || std::filesystem::exists(datadir::Root(), error))
        return;
    // Neither read nor written through SDL, whose copy of the environment, made at its first use, the games inherit.
#if defined(_WIN32)
    _wputenv_s(L"ARKEYAN_DATA", folder);
#else
    setenv("ARKEYAN_DATA", folder, 1); // NOLINT(concurrency-mt-unsafe)
#endif
}

const char* LauncherUsage()
{
    return "Arkeyan Launcher [--game <id>] [--play]\n\n"
           "  --game <id>  open on that game's page: ssa (Spyro's Adventure), ssa_wiiu (its Wii U edition), giants "
           "(Giants),\n"
           "               swapforce (Swap Force), swapforce_wiiu (its Wii U edition), trapteam (Trap Team),\n"
           "               trapteam_wiiu (its Wii U edition),\n"
           "               superchargers (SuperChargers), superchargers_wiiu (its Wii U edition), racing "
           "(SuperChargers "
           "Racing),\n"
           "               imaginators (Imaginators), imaginators_wiiu (its Wii U edition), battlegrounds "
           "(Battlegrounds)\n"
           "               or lostislands (Lost Islands); ssa_3ds, giants_3ds, swapforce_3ds, trapteam_3ds and\n"
           "               racing_3ds are 3DS editions\n"
           "  --play       start the game as soon as its disc is checked (what a desktop shortcut runs)\n"
           "  --no-play    with --play, open the game's page and don't start it\n"
           "  --fullscreen, --windowed, --scale=<auto|1-10>, --fps-limit=<30|60>, --vsync=<0|1>\n"
           "               the games started now, whatever their setting (not Racing on Wii, nor the phone games)\n"
           "  --language=<code>  the language of the games started now (en, fr, de...)\n"
           "  --toybox <id> the Toy Box window of that game while it runs (the launcher opens it)\n"
           "  --prepare --disc-<id>=<disc>  build those games from their discs with no window, then exit "
           "(RecompLauncher's "
           "setup step)\n"
           "  --update-<id>=<update>  with --prepare, a Wii U game's update\n"
           "  --languages-ssa_wiiu=<disc>  with --prepare, the Wii disc (.rvz) whose languages it gets\n"
           "  --download-compiler  let that build download its compiler (once; not on Android)\n"
           "  --help       show this";
}

std::string LauncherConfigPath()
{
    // Tests point the launcher and the game at the same scratch file (the runtime reads this name too).
    if (const char* file = LauncherEnv("ARKEYAN_LAUNCHER_INI"))
        return file;
    return datadir::Text(datadir::LauncherIni());
}

LauncherConfig LoadLauncherConfig(const std::string& path)
{
    LauncherConfig config;
    size_t size = 0;
    char* data = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
    if (data == nullptr)
        return config;

    std::string_view text(data, size);
    if (text.substr(0, 3) == "\xEF\xBB\xBF") // a UTF-8 byte order mark (Notepad): it would hide the first [section]
        text.remove_prefix(3);
    std::string section;
    while (!text.empty())
    {
        size_t end = text.find('\n');
        std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);

        if (line.empty() || line.front() == '#' || line.front() == ';')
            continue;
        if (line.front() == '[' && line.back() == ']')
        {
            section = Trim(line.substr(1, line.size() - 2));
            continue;
        }
        size_t equals = line.find('=');
        if (equals != std::string_view::npos)
            config[section][std::string(Trim(line.substr(0, equals)))] = Trim(line.substr(equals + 1));
    }
    SDL_free(data);
    // Older versions had "[launcher] language=game" (follow the shown game's language): it is the system's language now, and the
    // key goes at the next save.
    if (auto launcher = config.find("launcher"); launcher != config.end())
        if (auto language = launcher->second.find("language");
            language != launcher->second.end() && language->second == "game")
            launcher->second.erase(language);
    return config;
}

namespace
{
    bool g_configFrozen = false;
}

void FreezeLauncherConfig() { g_configFrozen = true; }

namespace
{
    constexpr const char* ConfigHeader = "# Launcher settings: one [section] per game.";

    // The comment lines of a settings file, by what they stand above: the file's start (""), a "[section]" or a "section\nkey"; those
    // left at the very end are under "\n". A comment is the player's: saving the settings keeps it.
    std::map<std::string, std::vector<std::string>> CommentsOf(const std::string& path)
    {
        std::map<std::string, std::vector<std::string>> comments;
        size_t size = 0;
        char* data = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
        if (data == nullptr)
            return comments;
        std::string_view text(data, size);
        if (text.substr(0, 3) == "\xEF\xBB\xBF")
            text.remove_prefix(3);
        std::string section, pending;
        std::vector<std::string> lines;
        bool started = false;
        while (!text.empty())
        {
            size_t end = text.find('\n');
            std::string_view line = Trim(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            if (line.empty())
                continue;
            if (line.front() == '#' || line.front() == ';')
            {
                if (line != ConfigHeader)
                    lines.emplace_back(line);
                continue;
            }
            std::string target;
            if (line.front() == '[' && line.back() == ']')
            {
                section = Trim(line.substr(1, line.size() - 2));
                target = "[" + section + "]";
            }
            else if (size_t equals = line.find('='); equals != std::string_view::npos)
                target = section + "\n" + std::string(Trim(line.substr(0, equals)));
            if (!target.empty() && !lines.empty())
            {
                // The file's first comments stand above whatever comes first; keep them at the start.
                std::vector<std::string>& kept = comments[started ? target : std::string()];
                kept.insert(kept.end(), lines.begin(), lines.end());
            }
            lines.clear();
            started = true;
        }
        SDL_free(data);
        if (!lines.empty())
            comments["\n"] = lines;
        return comments;
    }
}

void MergeGameChanges(LauncherConfig& config, const LauncherConfig& before, const LauncherConfig& after)
{
    auto value = [](const LauncherConfig& from, const std::string& section,
                     const std::string& key) -> const std::string* {
        const auto keys = from.find(section);
        if (keys == from.end())
            return nullptr;
        const auto entry = keys->second.find(key);
        return entry != keys->second.end() ? &entry->second : nullptr;
    };
    for (const auto& [section, keys] : after)
        for (const auto& [key, now] : keys)
            if (const std::string* was = value(before, section, key); was == nullptr || *was != now)
                config[section][key] = now;
    for (const auto& [section, keys] : before)
        for (const auto& [key, was] : keys)
            if (value(after, section, key) == nullptr)
                if (const auto mine = config.find(section); mine != config.end())
                    mine->second.erase(key);
}

bool SaveLauncherConfig(const std::string& path, const LauncherConfig& config)
{
    if (g_configFrozen)
        return true; // the settings were uninstalled: nothing writes them back
    const auto comments = CommentsOf(path);
    auto note = [&](const std::string& key) {
        std::string lines;
        if (auto found = comments.find(key); found != comments.end())
            for (const std::string& line : found->second)
                lines += line + "\n";
        return lines;
    };
    std::string text = std::string(ConfigHeader) + "\n" + note("");
    for (const auto& [section, values] : config)
    {
        if (values.empty())
            continue;
        if (!section.empty())
            text += "\n" + note("[" + section + "]") + "[" + section + "]\n";
        for (const auto& [key, value] : values)
            text += note(section + "\n" + key) + key + "=" + value + "\n";
    }
    text += note("\n");
    // Beside, then renamed over: launcher.ini also holds the install records, a half-written file would lose them. The
    // paths are UTF-8 (a user name with accents on Windows): FromText, never a narrow std::string, for std::filesystem.
    return launcher_files::WriteAtomic(datadir::FromText(path), text);
}

namespace
{
    // Every spelling of a variable of ours, the current one (ARKEYAN_X) first; any other name alone (shared/env.h).
    // SSA_LAUNCHER_X, SKYLAUNCHER_X and SSA_X, the oldest spellings, are known by their SKY_ name.
    std::vector<std::string> AllNamesOf(const std::string& name)
    {
        std::string sky = name;
        for (const auto& [older, newer] : { std::pair<const char*, const char*>{ "SSA_LAUNCHER_", "SKY_LAUNCHER_" },
                 { "SKYLAUNCHER_", "SKY_LAUNCHER_" }, { "SSA_", "SKY_" } })
            if (name.rfind(older, 0) == 0 && name.size() > strlen(older))
            {
                sky = newer + name.substr(strlen(older));
                break;
            }
        std::vector<std::string> names;
        for (const std::string& each : arkeyanenv::AllNames(sky))
            if (!each.empty())
                names.push_back(each);
        return names;
    }
}

std::string GameLibraryPath(const char* libraryPath, const char* systemLibraryPath)
{
    if (systemLibraryPath != nullptr)
        return systemLibraryPath;
    std::string kept;
    for (std::string_view rest = libraryPath != nullptr ? libraryPath : ""; !rest.empty();)
    {
        const size_t colon = rest.find(':');
        const std::string_view entry = rest.substr(0, colon);
        rest = colon == std::string_view::npos ? std::string_view() : rest.substr(colon + 1);
        const bool steam = entry.find("/steam-runtime") != std::string_view::npos ||
                           entry.find("/ubuntu12_32") != std::string_view::npos ||
                           entry.find("/ubuntu12_64") != std::string_view::npos;
        if (!entry.empty() && !steam)
            kept += (kept.empty() ? "" : ":") + std::string(entry);
    }
    return kept;
}

SDL_Environment* CreateGameEnvironment(const std::vector<std::pair<std::string, std::string>>& set)
{
    SDL_Environment* environment = SDL_CreateEnvironment(false);
    if (environment == nullptr)
        return nullptr;
    char** variables = SDL_GetEnvironmentVariables(SDL_GetEnvironment());
    for (int i = 0; variables != nullptr && variables[i] != nullptr; i++)
    {
        std::string entry = variables[i];
        size_t equals = entry.find('=');
        if (equals != std::string::npos && equals > 0)
            SDL_SetEnvironmentVariable(environment, entry.substr(0, equals).c_str(), entry.c_str() + equals + 1, true);
    }
    // The aliases, after every variable is in: one that is set under its own name is never replaced by another's value.
    for (int i = 0; variables != nullptr && variables[i] != nullptr; i++)
    {
        std::string entry = variables[i];
        size_t equals = entry.find('=');
        if (equals == std::string::npos || equals == 0)
            continue;
        const std::vector<std::string> names = AllNamesOf(entry.substr(0, equals));
        if (names.size() > 1)
            for (const std::string& name : names)
                SDL_SetEnvironmentVariable(environment, name.c_str(), entry.c_str() + equals + 1, false);
    }
    SDL_free(variables);
    // A game from a kit before 0.10.0 would use <home>/Skylanders, renamed Arkeyan since: every game gets the folder.
    if (SDL_GetEnvironmentVariable(environment, "ARKEYAN_DATA") == nullptr)
        if (const std::filesystem::path root = datadir::Root(); !root.empty())
            for (const std::string& name : AllNamesOf("ARKEYAN_DATA"))
                SDL_SetEnvironmentVariable(environment, name.c_str(), datadir::Text(root).c_str(), true);
#if defined(__linux__)
    if (const std::string path = GameLibraryPath(SDL_getenv("LD_LIBRARY_PATH"), SDL_getenv("SYSTEM_LD_LIBRARY_PATH"));
        path.empty())
        SDL_UnsetEnvironmentVariable(environment, "LD_LIBRARY_PATH");
    else
        SDL_SetEnvironmentVariable(environment, "LD_LIBRARY_PATH", path.c_str(), true);
#endif
    for (const auto& [name, value] : set)
        for (const std::string& each : AllNamesOf(name))
            SDL_SetEnvironmentVariable(environment, each.c_str(), value.c_str(), true);
    return environment;
}

void SetGameVariable(const char* currentName, const char* value)
{
    for (const std::string& name : AllNamesOf(currentName))
        SDL_setenv_unsafe(name.c_str(), value, 1);
}

void UnsetGameVariable(const char* currentName)
{
    for (const std::string& name : AllNamesOf(currentName))
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name.c_str()), SDL_unsetenv_unsafe(name.c_str());
}

LanguagesDisc CheckLanguagesDisc(const std::string& path)
{
    DiscFileSystem disc;
    if (!disc.Open(path.c_str()))
        return LanguagesDisc::Unreadable;
    return disc.Wii() != nullptr && disc.Wii()->GameId().starts_with("SSP") ? LanguagesDisc::Right
                                                                            : LanguagesDisc::Other;
}

art::DiscLanguages WithAddedLanguages(const GameInfo& game, art::DiscLanguages own)
{
    if (!JapaneseOnly(game))
        return own;
    disc::AddedLanguages added = disc::FindLanguages(GameFileOf(game.id, "languages"));
    for (auto [list, more] : { std::pair(&own.text, &added.text), std::pair(&own.voice, &added.voice) })
    {
        std::stable_partition(more->begin(), more->end(), [](const std::string& code) { return code == "en"; });
        list->insert(list->begin(), more->begin(), more->end());
    }
    return own;
}

void StoreDiscLanguages(LauncherConfig& config, std::string_view game, const art::DiscLanguages& languages)
{
    auto& section = config[std::string(game)];
    auto store = [&](const char* key, const std::vector<std::string>& codes) {
        if (codes.empty())
            section.erase(key);
        else
            section[key] = art::JoinLanguages(codes);
    };
    store("disc_text_languages", languages.text);
    store("disc_voice_languages", languages.voice);
}

art::DiscLanguages StoredDiscLanguages(const LauncherConfig& config, std::string_view game)
{
    art::DiscLanguages languages;
    if (game == "racing") // the languages of its disc a Wii console has: the game starts in the console's
        languages.text = { "en", "fr", "de", "es", "it", "nl" };
    if (game == "battlegrounds" || game == "lostislands" || game == "cloudpatrol") // the languages their data holds
        languages.text = { "en", "fr", "de", "es", "it" };
    auto section = config.find(std::string(game));
    if (section == config.end())
        return languages;
    if (auto it = section->second.find("disc_text_languages"); it != section->second.end())
        languages.text = art::SplitLanguages(it->second);
    if (auto it = section->second.find("disc_voice_languages"); it != section->second.end())
        languages.voice = art::SplitLanguages(it->second);
    return languages;
}

bool OffersLanguage(const std::vector<std::string>& onDisc, std::string_view code)
{
    return onDisc.empty() || code.empty() || std::find(onDisc.begin(), onDisc.end(), code) != onDisc.end();
}

std::string ResolveGameSource(int argc, char** argv, const GameInfo& game, bool interactive)
{
    std::string path;
    bool selectAgain = false;
    bool launcherRequested = false;
    for (int i = 1; i < argc; i++)
    {
        std::string_view argument = argv[i];
        if (argument == "--select-iso")
            selectAgain = true;
        else if (argument == "--launcher")
            launcherRequested = true;
        else if (path.empty())
            path = argument;
    }

    if (!interactive)
    {
        if (path.empty())
        {
            fprintf(stderr, "usage: %s [--launcher] [--select-iso] [<disc image .iso>]\n", game.runtime);
            return {};
        }
        GameSourceCheck check = CheckGameSource(path, game);
        if (check.status != GameSourceStatus::Ok)
        {
            ShowError(game, check.message, false);
            return {};
        }
        return path;
    }

    SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (!path.empty())
    {
        GameSourceCheck check = CheckGameSource(path, game);
        if (check.status == GameSourceStatus::Ok)
            return path;
        ShowError(game, check.message, true);
        return {};
    }

    std::string configPath = LauncherConfigPath();
    LauncherConfig config = LoadLauncherConfig(configPath);
    std::string saved = config[game.id]["iso"];
    if (!launcherRequested && !selectAgain && !SelectionKeyHeld() && !saved.empty())
    {
        GameSourceCheck check = CheckGameSource(saved, game, {}, config[game.id]["update"]);
        if (check.status == GameSourceStatus::Ok)
            return saved;
        // The remembered image moved or changed: open the launcher so the player can see why and pick another.
    }

    std::string chosen = RunLauncherWindow(game, configPath, config, saved);
    if (!chosen.empty())
    {
        config[game.id]["iso"] = chosen;
        if (!SaveLauncherConfig(configPath, config))
            fprintf(stderr, "launcher: couldn't save %s (%s); the choice will be asked again next time\n",
                configPath.c_str(), SDL_GetError());
    }
    return chosen;
}
