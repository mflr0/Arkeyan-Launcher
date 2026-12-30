#include "launcher/console_file.h"
#include "launcher/game_names.h"
#include "launcher/i18n.h"
#include "shared/collection/datadir.h"
#include "shared/disc/wiiu_title.h"
#include "shared/disc/wua.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <memory>
#include <vector>

namespace
{
    // A part of a file. What is past its end reads as 0: the player's file may be cut short, or anything at all.
    struct Bytes
    {
        std::vector<uint8_t> data;

        uint8_t At(size_t at) const { return at < data.size() ? data[at] : 0; }
        uint32_t Le16(size_t at) const { return At(at) | uint32_t(At(at + 1)) << 8; }
        uint32_t Le32(size_t at) const { return Le16(at) | Le16(at + 2) << 16; }
        uint32_t Be32(size_t at) const { return SDL_Swap32(Le32(at)); }
        bool Has(size_t at, std::string_view magic) const
        {
            return at <= data.size() && magic.size() <= data.size() - at &&
                   std::equal(magic.begin(), magic.end(), data.begin() + ptrdiff_t(at),
                       [](char wanted, uint8_t read) { return uint8_t(wanted) == read; });
        }
        std::string Text(size_t at, size_t size) const
        {
            std::string text;
            for (size_t i = at; i < data.size() && i - at < size && data[i] != 0; i++)
                text += char(data[i]);
            return text;
        }
    };

    class File
    {
    public:
        explicit File(const std::string& path) : m_io(SDL_IOFromFile(path.c_str(), "rb"), SDL_CloseIO) {}
        Bytes Read(uint64_t offset, size_t size) const
        {
            Bytes bytes;
            if (m_io == nullptr || offset > INT64_MAX || SDL_SeekIO(m_io.get(), Sint64(offset), SDL_IO_SEEK_SET) < 0)
                return bytes;
            bytes.data.resize(std::min<size_t>(size, 1 << 20)); // no table read here is larger
            bytes.data.resize(SDL_ReadIO(m_io.get(), bytes.data.data(), bytes.data.size()));
            return bytes;
        }

    private:
        std::unique_ptr<SDL_IOStream, bool (*)(SDL_IOStream*)> m_io;
    };

    // The game a title names ("Skylanders® SWAP Force"), whatever its case and punctuation.
    const GameInfo* GameOfTitle(std::string_view title, GamePlatform platform)
    {
        std::string plain;
        for (const char c : title)
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                plain += c;
            else if (c >= 'A' && c <= 'Z')
                plain += char(c + ('a' - 'A'));
        // Only the first game was released in Japan, with its title in Japanese.
        if (title.find("スカイランダーズ") != std::string_view::npos)
            return FindGame("ssa");
        if (plain.find("skylanders") == std::string::npos)
            return nullptr;
        for (const auto& [word, id] : { std::pair{ "giants", "giants" }, { "swapforce", "swapforce" },
                 { "trapteam", "trapteam" }, { "imaginators", "imaginators" }, { "spyro", "ssa" } })
            if (plain.find(word) != std::string::npos)
                return FindGame(id);
        // On the Wii and the 3DS, SuperChargers is the Racing game.
        if (plain.find("superchargers") != std::string::npos)
            return FindGame(
                platform == GamePlatform::Wii || platform == GamePlatform::N3DS ? "racing" : "superchargers");
        return nullptr;
    }

    // The TITLE of a PlayStation game's PARAM.SFO.
    std::string SfoTitle(const Bytes& sfo)
    {
        if (!sfo.Has(0, std::string_view("\0PSF", 4)))
            return {};
        const uint32_t keys = sfo.Le32(0x08), values = sfo.Le32(0x0C), count = std::min(sfo.Le32(0x10), 256u);
        for (uint32_t i = 0; i < count; i++)
        {
            const size_t entry = 0x14 + size_t(i) * 0x10;
            if (sfo.Text(size_t(keys) + sfo.Le16(entry), 16) == "TITLE")
                return sfo.Text(size_t(values) + sfo.Le32(entry + 0x0C), sfo.Le32(entry + 0x04));
        }
        return {};
    }

    // A file or folder of an ISO 9660 folder, in 2048-byte sectors: where it is and its size; size 0: not there.
    struct Extent
    {
        uint32_t sector = 0, size = 0;
    };
    Extent FindInFolder(const File& file, Extent folder, std::string_view name)
    {
        const Bytes list = file.Read(uint64_t(folder.sector) * 2048, folder.size);
        for (size_t at = 0; at < list.data.size();)
        {
            const uint8_t length = list.At(at);
            if (length == 0) // no record crosses a sector: the rest of this one is empty
            {
                at = (at / 2048 + 1) * 2048;
                continue;
            }
            const std::string entry = list.Text(at + 33, list.At(at + 32)); // "PARAM.SFO;1"
            if (entry.substr(0, entry.find(';')) == name)
                return { list.Le32(at + 2), list.Le32(at + 10) };
            at += length;
        }
        return {};
    }

    std::string Ps3DiscTitle(const File& file)
    {
        const Bytes volume = file.Read(16 * 2048, 2048);
        if (!volume.Has(0, "\1CD001"))
            return {};
        const Extent game = FindInFolder(file, { volume.Le32(156 + 2), volume.Le32(156 + 10) }, "PS3_GAME");
        const Extent sfo = game.size != 0 ? FindInFolder(file, game, "PARAM.SFO") : Extent{};
        return sfo.size != 0 ? SfoTitle(file.Read(uint64_t(sfo.sector) * 2048, sfo.size)) : std::string();
    }

    // A PS4 package lists its files unencrypted; 0x1000 is param.sfo.
    std::string Ps4PackageTitle(const File& file, const Bytes& header)
    {
        const uint32_t count = std::min(header.Be32(0x10), 4096u);
        const Bytes table = file.Read(header.Be32(0x18), size_t(count) * 0x20);
        for (uint32_t i = 0; i < count; i++)
            if (table.Be32(size_t(i) * 0x20) == 0x1000)
                return SfoTitle(file.Read(table.Be32(size_t(i) * 0x20 + 0x10), table.Be32(size_t(i) * 0x20 + 0x14)));
        return {};
    }

    // The titles of a decrypted 3DS program (NCCH), from its icon: every language's, one after the other.
    std::string N3dsTitle(const File& file, uint64_t program)
    {
        const Bytes header = file.Read(program, 0x200);
        if (!header.Has(0x100, "NCCH"))
            return {};
        const uint64_t files = program + uint64_t(header.Le32(0x1A0)) * 0x200;
        const Bytes list = file.Read(files, 0x200);
        for (size_t entry = 0; entry < 0xA0; entry += 0x10)
        {
            if (list.Text(entry, 8) != "icon")
                continue;
            const Bytes icon = file.Read(files + 0x200 + list.Le32(entry + 8), 0x2008);
            if (!icon.Has(0, "SMDH") || icon.data.size() < 0x2008)
                return {};
            std::string titles;
            // The short title (64 UTF-16 characters), then the long one (128): a short "Skylanders" names no game.
            for (size_t at = 8; at < 0x2008; at += 0x200)
                for (const auto [offset, size] : { std::pair{ 0, 0x80 }, { 0x80, 0x100 } })
                    if (char* text = SDL_iconv_string(
                            "UTF-8", "UTF-16LE", reinterpret_cast<const char*>(&icon.data[at + offset]), size))
                    {
                        titles += text;
                        titles += '\n';
                        SDL_free(text);
                    }
            return titles;
        }
        return {};
    }

    // Where the first program of an installable 3DS title (.cia) starts: after four parts, each padded to 64 bytes.
    uint64_t CiaProgram(const Bytes& header)
    {
        uint64_t at = 0;
        for (const size_t part : { 0x00, 0x08, 0x0C, 0x10 }) // the header, the certificates, the ticket, the metadata
            at += (uint64_t(header.Le32(part)) + 63) & ~63ull;
        return at;
    }

    std::string WiiUTitleText(const std::filesystem::path& title)
    {
        if (!disc::WuaArchive::IsWua(title))
            return File(datadir::Text(title / "meta" / "meta.xml")).Read(0, 1 << 16).Text(0, 1 << 16);
        disc::WuaArchive archive;
        if (!archive.Open(title))
            return {};
        for (const auto& [path, file] : archive.Files())
            if (path.ends_with("/meta/meta.xml"))
            {
                std::string text(size_t(std::min<uint64_t>(file.size, 1 << 16)), '\0');
                return archive.Read(file.offset, text.data(), text.size()) ? text : std::string();
            }
        return {};
    }
}

std::optional<ConsoleFile> ReadConsoleFile(const std::string& path)
{
    using enum GamePlatform;
    const auto found = [](GamePlatform platform, const std::string& title) {
        return ConsoleFile{ platform, GameOfTitle(title, platform) };
    };
    const std::filesystem::path given = datadir::FromText(path);
    if (const std::filesystem::path title = disc::WiiUTitleFolder(given); !title.empty())
    {
        disc::WiiUFolder read;
        disc::WiiUProblem problem;
        if (!disc::ReadWiiUFolder(title, read, problem)) // damaged: the disc check says so
            return {};
        return found(WiiU, WiiUTitleText(title));
    }
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info))
        return {};
    if (info.type == SDL_PATHTYPE_DIRECTORY)
    {
        for (const auto& [platform, sfo] :
            { std::pair{ PS3, "PS3_GAME/PARAM.SFO" }, { PS3, "PARAM.SFO" }, { PS4, "sce_sys/param.sfo" } })
            if (const std::string title = SfoTitle(File(datadir::Text(given / sfo)).Read(0, 1 << 16)); !title.empty())
                return found(platform, title);
        return {};
    }

    const File file(path);
    const Bytes header = file.Read(0, 0x400);
    if (header.Has(0, "\x7FPKG"))
        return found(PS3, {}); // its title is encrypted
    if (header.Has(0, "\x7F"
                      "CNT"))
        return found(PS4, Ps4PackageTitle(file, header));
    if (header.Has(0x100, "NCSD"))
        return found(N3DS, N3dsTitle(file, uint64_t(header.Le32(0x120)) * 0x200));
    if (header.Has(0x100, "NCCH"))
        return found(N3DS, N3dsTitle(file, 0));
    if (header.Le32(0) == 0x2020 && header.Le32(0x0C) != 0) // .cia: only its header's size marks it
        if (const uint64_t program = CiaProgram(header); file.Read(program, 0x200).Has(0x100, "NCCH"))
            return found(N3DS, N3dsTitle(file, program));
    // A Wii disc's header, whole at the start of an .iso, after a .wbfs's first sector, or copied in an .rvz.
    const size_t disc = header.Has(0, "RVZ\1") ? 0x58 : header.Has(0, "WBFS") ? size_t(1) << (header.At(8) & 31) : 0;
    if (const Bytes wii = file.Read(disc, 0x60); wii.Be32(0x18) == 0x5D1C9EA3)
        return ConsoleFile{ Wii, GameOfTitle(wii.Text(0x20, 0x40), Wii), !header.Has(0, "RVZ\1") };
    if (header.Has(0, "WUX0") || header.Has(0, "WUP-")) // a whole disc, encrypted
        return ConsoleFile{ WiiU, nullptr, true };
    if (const std::string title = Ps3DiscTitle(file); !title.empty())
        return found(PS3, title);
    return {};
}

std::string NotPlayableText(const std::string& path)
{
    const std::optional<ConsoleFile> file = ReadConsoleFile(path);
    if (!file) // a cut .wua: whichever game's page got it
        return disc::WuaArchive::IsWua(datadir::FromText(path)) ? Tr("This file is damaged.") : "";
    if (file->platform == GamePlatform::WiiU && WiiUGameOfFolder(path) != nullptr)
        return {}; // by its identifier: a dump may have no meta.xml
    if (file->platform == GamePlatform::WiiU && file->otherFormat)
        return Tr("Choose the game's .wua or its decrypted folder, with code, content and meta inside.");
    std::string problem;
    if (file->platform == GamePlatform::N3DS && FindEnabledGame("ssa_3ds", {}) != nullptr &&
        (CtrGameOfFile(path, &problem) != nullptr || !problem.empty()))
        return problem;
    if (file->game == nullptr)
        return Tf("The launcher can't play this {} game", ConsoleName(file->platform));
    for (const GameInfo& each : g_games)
        if (each.platform == file->platform && FindEnabledGame(each.id, {}) != nullptr &&
            (&each == file->game || (each.editionOf != nullptr && FindGame(each.editionOf) == file->game)))
        {
            if (file->otherFormat)
                return Tr("Choose a Wii disc image (.rvz).");
            if (file->platform == GamePlatform::WiiU)
                return Tr("This disc edition isn't supported yet. Choose another edition.");
            return {};
        }
    return Tf(
        "{} on {} isn't playable yet", GameName(file->game->id, GameNameForm::Short), ConsoleName(file->platform));
}

SourceFileTypes FileTypesOf(GamePlatform platform)
{
    switch (platform)
    {
    case GamePlatform::Wii: return { N_("Wii disc"), "rvz;wbfs;iso" };
    case GamePlatform::WiiU: return { N_("Wii U archive (.wua)"), "wua;wux;wud" };
    case GamePlatform::N3DS: return { N_("Decrypted 3DS file (.3ds, .cci, .cia, .cxi)"), "3ds;cci;cia;cxi" };
    case GamePlatform::Android: return { N_("Games"), "xapk;apk" };
    default: return { N_("Xbox 360 disc image (.iso)"), "iso" };
    }
}
