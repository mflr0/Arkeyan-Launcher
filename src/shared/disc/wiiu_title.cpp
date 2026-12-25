#include "disc/wiiu_title.h"

#include <charconv>
#include <fstream>
#include <iterator>
#include <system_error>

namespace disc
{
    namespace
    {
        namespace fs = std::filesystem;

        bool SameName(const std::string& a, std::string_view b)
        {
            auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); i++)
                if (lower(a[i]) != lower(b[i]))
                    return false;
            return true;
        }

        std::string NameOf(const fs::path& path)
        {
            const std::u8string text = path.filename().u8string();
            return { text.begin(), text.end() };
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
                    if (SameName(NameOf(it->path()), part))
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
    }

    const char* WiiUProblemText(WiiUProblem problem)
    {
        switch (problem)
        {
        case WiiUProblem::None: break;
        case WiiUProblem::NotAFolder:
            return "not a decrypted Wii U game: a folder that holds code, content and meta is needed";
        case WiiUProblem::Damaged: return "the Wii U folder is incomplete: its code or content folder cannot be read";
        case WiiUProblem::UpdateAlone: return "this is the update alone: the base game's folder is needed too";
        case WiiUProblem::NotAGame: return "this Wii U folder is not a game";
        case WiiUProblem::NotAnUpdate: return "the folder given as the update is not a Wii U update";
        case WiiUProblem::OtherUpdate: return "this update is for another game or another region of it";
        }
        return "";
    }

    bool ReadWiiUFolder(const fs::path& folder, WiiUFolder& out, WiiUProblem& problem)
    {
        out = {};
        problem = WiiUProblem::NotAFolder;
        std::error_code error;
        const fs::path app = folder.empty() ? fs::path() : FindUnder(folder, "code/app.xml");
        if (app.empty() || !fs::is_regular_file(app, error))
            return false;
        problem = WiiUProblem::Damaged;
        if (fs::file_size(app, error) > (1u << 20) || error)
            return false;
        std::ifstream file(app, std::ios::binary);
        const std::string xml{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        uint64_t version = 0;
        if (!HexElement(xml, "title_id", out.titleId) || !HexElement(xml, "title_version", version))
            return false;
        out.version = uint32_t(version);
        const fs::path content = FindUnder(folder, "content");
        if (content.empty() || !fs::is_directory(content, error))
            return false;
        problem = WiiUProblem::None;
        return true;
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
            if (!it->is_directory(ignored) || !ReadWiiUFolder(it->path(), read, problem) || read.titleId != titleId)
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
        const fs::path base = title(pickedBase), update = title(pickedUpdate);
        WiiUProblem problem;
        WiiUFolder game, patch;
        if (!ReadWiiUFolder(base, game, problem))
            return problem;
        if (game.IsUpdate())
            return WiiUProblem::UpdateAlone;
        if (!game.IsGame())
            return WiiUProblem::NotAGame;
        if (!update.empty())
        {
            if (!ReadWiiUFolder(update, patch, problem))
                return problem == WiiUProblem::NotAFolder ? WiiUProblem::NotAnUpdate : problem;
            if (!patch.IsUpdate())
                return WiiUProblem::NotAnUpdate;
            if (WiiUGameOf(patch.titleId) != game.titleId)
                return WiiUProblem::OtherUpdate;
        }
        m_game = game;
        m_update = patch;
        m_baseFolder = base;
        m_updateFolder = update;
        return WiiUProblem::None;
    }

    fs::path WiiUTitle::Resolve(std::string_view path) const
    {
        if (HasUpdate())
            if (fs::path found = FindUnder(m_updateFolder, path); !found.empty())
                return found;
        return m_baseFolder.empty() ? fs::path() : FindUnder(m_baseFolder, path);
    }

    std::vector<fs::path> WiiUTitle::ContentFolders() const
    {
        std::vector<fs::path> folders;
        for (const fs::path& folder : { m_baseFolder, m_updateFolder })
            if (!folder.empty())
                folders.push_back(FindUnder(folder, "content"));
        return folders;
    }
}
