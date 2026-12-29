#include "shared/disc/wiiu_title.h"

#include "shared/disc/wua.h"
#include <charconv>
#include <fstream>
#include <iterator>
#include <system_error>

namespace disc
{
    namespace
    {
        namespace fs = std::filesystem;

        // `b` is ASCII. In the system's own characters: a neighbour's name may be no valid text, and never converts.
        bool SameName(const fs::path::string_type& a, std::string_view b)
        {
            auto lower = [](auto c) { return c >= 'A' && c <= 'Z' ? c + 32 : c + 0; };
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); i++)
                if (lower(a[i]) != lower(b[i]))
                    return false;
            return true;
        }

        // `path` under `folder`, any case: a title copied to a case-sensitive disk keeps the names of its dump.
        fs::path FindUnder(const fs::path& folder, std::string_view path)
        {
            fs::path found = folder;
            while (!path.empty())
            {
                const size_t slash = path.find('/');
                const std::string_view part = path.substr(0, slash);
                path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
                if (part.empty() || part == ".")
                    continue;
                if (part == ".." || part.find_first_of("\\:") != std::string_view::npos)
                    return {};
                std::error_code error;
                const fs::path exact = found / fs::path(std::u8string(part.begin(), part.end()));
                if (fs::exists(exact, error))
                {
                    found = exact;
                    continue;
                }
                fs::path match;
                for (fs::directory_iterator it(found, error), end; !error && it != end; it.increment(error))
                    if (SameName(it->path().filename().native(), part))
                    {
                        match = it->path();
                        break;
                    }
                if (match.empty())
                    return {};
                found = match;
            }
            return found;
        }

        // The hexadecimal text of <name ...>text</name>.
        bool HexElement(const std::string& xml, const std::string& name, uint64_t& value)
        {
            const size_t open = xml.find("<" + name + " ");
            const size_t begin = open == std::string::npos ? open : xml.find('>', open);
            const size_t end = begin == std::string::npos ? begin : xml.find("</" + name + ">", begin);
            if (end == std::string::npos)
                return false;
            const char *first = xml.data() + begin + 1, *last = xml.data() + end;
            const auto parsed = std::from_chars(first, last, value, 16);
            return first != last && parsed.ec == std::errc{} && parsed.ptr == last;
        }

        constexpr uint64_t MaxAppSize = 1u << 20; // code/app.xml, meta/meta.xml

        // The product of meta.xml's <product_code ...>WUP-P-ABCE</product_code>.
        std::string ReadProduct(const std::string& xml)
        {
            const size_t open = xml.find("<product_code ");
            const size_t begin = open == std::string::npos ? open : xml.find('>', open);
            const size_t end = begin == std::string::npos ? begin : xml.find('<', begin);
            if (end == std::string::npos || end - begin < 6 || xml[end - 5] != '-')
                return {};
            const std::string product = xml.substr(end - 4, 4);
            for (const char c : product)
                if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9'))
                    return {};
            return product;
        }

        bool ReadApp(const std::string& xml, WiiUFolder& out)
        {
            uint64_t version = 0;
            if (!HexElement(xml, "title_id", out.titleId) || !HexElement(xml, "title_version", version))
                return false;
            out.version = uint32_t(version);
            return true;
        }

        bool ReadHostFile(const fs::path& path, std::string& bytes)
        {
            std::ifstream file(path, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(file), {});
            return file.is_open() && !file.bad();
        }
    }

    const char* WiiURegion(std::string_view product)
    {
        switch (product.empty() ? 0 : product.back())
        {
        case 'E': return "North America";
        case 'P': return "Europe";
        case 'J': return "Japan";
        default: return "";
        }
    }

    const char* WiiUProblemText(WiiUProblem problem)
    {
        switch (problem)
        {
        case WiiUProblem::None: break;
        case WiiUProblem::NotAFolder:
            return "not a decrypted Wii U game: a folder that holds code, content and meta is needed";
        case WiiUProblem::Damaged:
            return "the Wii U game is incomplete: its code or content folder, or its .wua, cannot be read";
        case WiiUProblem::UpdateAlone: return "this is the update alone: the base game's folder is needed too";
        case WiiUProblem::NotAGame: return "this Wii U folder is not a game";
        case WiiUProblem::NotAnUpdate: return "the folder given as the update is not a Wii U update";
        case WiiUProblem::OtherUpdate: return "this update is for another game or another region of it";
        }
        return "";
    }

    namespace
    {
        bool ReadFolder(const fs::path& folder, WiiUFolder& out, WiiUProblem& problem)
        {
            problem = WiiUProblem::NotAFolder;
            std::error_code error;
            const fs::path app = folder.empty() ? fs::path() : FindUnder(folder, "code/app.xml");
            if (app.empty() || !fs::is_regular_file(app, error))
                return false;
            problem = WiiUProblem::Damaged;
            if (fs::file_size(app, error) > MaxAppSize || error)
                return false;
            std::string xml;
            if (!ReadHostFile(app, xml) || !ReadApp(xml, out))
                return false;
            const fs::path content = FindUnder(folder, "content");
            if (content.empty() || !fs::is_directory(content, error))
                return false;
            const fs::path meta = FindUnder(folder, "meta/meta.xml");
            if (!meta.empty() && fs::file_size(meta, error) <= MaxAppSize && !error && ReadHostFile(meta, xml))
                out.product = ReadProduct(xml);
            problem = WiiUProblem::None;
            return true;
        }

        // A folder's title, or an archive's: of its titles, the update or the game as `update` says, else the other.
        bool ReadSource(const fs::path& path, bool update, WiiUSource& source, WiiUFolder& out, WiiUProblem& problem)
        {
            source = { path, nullptr, {} };
            out = {};
            std::error_code error;
            if (!WuaArchive::IsWua(path) || !fs::is_regular_file(path, error))
                return ReadFolder(path, out, problem);
            problem = WiiUProblem::Damaged;
            auto archive = std::make_shared<WuaArchive>();
            if (!archive->Open(path))
                return false;
            for (const auto& [name, folder] : archive->Files())
            {
                WiiUFolder title;
                std::string xml;
                const WuaArchive::File* app = folder.directory && name.find('/') == std::string::npos
                                                  ? archive->Find(name + "/code/app.xml")
                                                  : nullptr;
                if (app == nullptr || app->directory || app->size > MaxAppSize)
                    continue;
                xml.resize(app->size);
                const WuaArchive::File* content = archive->Find(name + "/content");
                if (!archive->Read(app->offset, xml.data(), xml.size()) || !ReadApp(xml, title) || content == nullptr ||
                    !content->directory)
                    continue;
                const WuaArchive::File* meta = archive->Find(name + "/meta/meta.xml");
                if (meta != nullptr && !meta->directory && meta->size <= MaxAppSize)
                {
                    xml.resize(meta->size);
                    if (archive->Read(meta->offset, xml.data(), xml.size()))
                        title.product = ReadProduct(xml);
                }
                const auto wanted = [update](
                                        const WiiUFolder& read) { return update ? read.IsUpdate() : read.IsGame(); };
                const auto rank = [&](const WiiUFolder& read) {
                    return wanted(read) ? 2 : read.IsGame() || read.IsUpdate() ? 1 : 0;
                };
                if (source.archive == nullptr || rank(title) > rank(out))
                {
                    source.archive = archive;
                    source.inside = name + "/";
                    out = title;
                }
            }
            if (source.archive == nullptr)
                return false;
            problem = WiiUProblem::None;
            return true;
        }
    }

    bool ReadWiiUFolder(const fs::path& folder, WiiUFolder& out, WiiUProblem& problem)
    {
        WiiUSource source;
        return ReadSource(folder, false, source, out, problem);
    }

    fs::path WiiUTitleFolder(const fs::path& picked)
    {
        fs::path folder = picked;
        // A path that ends with a separator has an empty last part.
        if (!folder.has_filename())
            folder = folder.parent_path();
        WiiUFolder read;
        WiiUProblem problem;
        for (int up = 0; up < 3 && !folder.empty(); up++) // a file, then code/, content/ or meta/, then the title
        {
            if (ReadWiiUFolder(folder, read, problem) || problem == WiiUProblem::Damaged)
                return folder;
            const fs::path parent = folder.parent_path();
            if (parent == folder)
                break;
            folder = parent;
        }
        return {};
    }

    fs::path FindWiiUFolderBeside(const fs::path& folder, uint64_t titleId)
    {
        std::error_code error;
        fs::path best;
        uint32_t version = 0;
        for (fs::directory_iterator it(folder.parent_path(), error), end; !error && it != end; it.increment(error))
        {
            std::error_code ignored;
            WiiUFolder read;
            WiiUProblem problem;
            if ((!it->is_directory(ignored) && !WuaArchive::IsWua(it->path())) ||
                !ReadWiiUFolder(it->path(), read, problem) || read.titleId != titleId)
                continue;
            if (best.empty() || read.version > version)
            {
                best = it->path();
                version = read.version;
            }
        }
        return best;
    }

    WiiUProblem WiiUTitle::Open(const fs::path& pickedBase, const fs::path& pickedUpdate)
    {
        *this = {};
        const auto title = [](const fs::path& picked) {
            const fs::path folder = WiiUTitleFolder(picked);
            return folder.empty() ? picked : folder;
        };
        const fs::path base = title(pickedBase), given = title(pickedUpdate);
        WiiUProblem problem;
        WiiUFolder game, patch;
        WiiUSource source, update;
        if (!ReadSource(base, false, source, game, problem))
            return problem;
        if (game.IsUpdate())
            return WiiUProblem::UpdateAlone;
        if (!game.IsGame())
            return WiiUProblem::NotAGame;
        if (!given.empty())
        {
            if (!ReadSource(given, true, update, patch, problem))
                return problem == WiiUProblem::NotAFolder ? WiiUProblem::NotAnUpdate : problem;
            if (!patch.IsUpdate())
                return WiiUProblem::NotAnUpdate;
            if (WiiUGameOf(patch.titleId) != game.titleId)
                return WiiUProblem::OtherUpdate;
        }
        else if (source.archive != nullptr && (!ReadSource(base, true, update, patch, problem) || !patch.IsUpdate() ||
                                                  WiiUGameOf(patch.titleId) != game.titleId))
        {
            update = {};
            patch = {};
        }
        m_game = game;
        m_patch = patch;
        m_base = std::move(source);
        m_update = std::move(update);
        return WiiUProblem::None;
    }

    fs::path WiiUTitle::Resolve(std::string_view path) const
    {
        for (const WiiUSource* source : { &m_update, &m_base })
        {
            if (source->archive != nullptr && source->archive->Find(source->inside + std::string(path)) != nullptr)
                return {};
            if (source->archive != nullptr || source->path.empty())
                continue;
            if (fs::path found = FindUnder(source->path, path); !found.empty())
                return found;
        }
        return {};
    }

    bool WiiUTitle::Read(std::string_view path, std::string& bytes) const
    {
        bytes.clear();
        if (const fs::path host = Resolve(path); !host.empty())
            return ReadHostFile(host, bytes);
        for (const WiiUSource* source : { &m_update, &m_base })
        {
            const WuaArchive::File* file =
                source->archive != nullptr ? source->archive->Find(source->inside + std::string(path)) : nullptr;
            if (file == nullptr)
                continue;
            if (file->directory)
                return false;
            bytes.resize(file->size);
            return source->archive->Read(file->offset, bytes.data(), bytes.size());
        }
        return false;
    }

    std::vector<WiiUSource> WiiUTitle::ContentFolders() const
    {
        std::vector<WiiUSource> folders;
        for (const WiiUSource* source : { &m_base, &m_update })
            if (source->archive != nullptr)
                folders.push_back({ source->path, source->archive, source->inside + "content/" });
            else if (!source->path.empty())
                folders.push_back({ FindUnder(source->path, "content"), nullptr, {} });
        return folders;
    }
}
