#pragma once

// A 3DS game's files as the picture readers read a disc (game_art.h): its RomFS by path from the RomFS's root
// ("level/Title.bld", any case), and its ExeFS icon (the SMDH: the names, the 48x48 picture) as "exefs/icon". The title
// must outlive the Disc. Shared with Arkeyan Launcher (tools/sync_launcher.sh).
#include "disc/ctr.h"
#include "game_art.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <memory>

namespace art
{
    inline Disc ReadFrom(const disc::CtrTitle& title)
    {
        auto lower = [](std::string text) {
            std::transform(
                text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return text;
        };
        auto files = std::make_shared<std::map<std::string, disc::CtrTitle::File>>();
        for (const disc::CtrTitle::File& file : title.Files())
            if (!file.directory && file.path.starts_with("romfs/"))
                (*files)[lower(file.path.substr(6))] = file;
        if (std::vector<uint8_t> icon; title.ExeFsFile("icon", icon))
            (*files)["exefs/icon"] = { "exefs/icon", 0, icon.size(), false };
        auto find = [files, lower](const std::string& path) -> const disc::CtrTitle::File* {
            auto found = files->find(lower(path));
            return found != files->end() ? &found->second : nullptr;
        };
        return {
            [find](const std::string& path) -> uint64_t {
                const disc::CtrTitle::File* file = find(path);
                return file != nullptr ? file->size : 0;
            },
            [&title, find](const std::string& path, uint64_t offset, size_t size, uint8_t* out) {
                const disc::CtrTitle::File* file = find(path);
                if (file == nullptr || offset + size > file->size)
                    return false;
                if (file->path != "exefs/icon")
                    return title.Read(file->offset + offset, out, size);
                std::vector<uint8_t> icon;
                if (!title.ExeFsFile("icon", icon) || offset + size > icon.size())
                    return false;
                std::copy_n(icon.begin() + ptrdiff_t(offset), size, out);
                return true;
            },
            [&title]() {
                std::vector<std::string> names;
                for (const disc::CtrTitle::File& file : title.Files())
                    if (!file.directory && file.path.starts_with("romfs/"))
                        names.push_back(file.path.substr(6));
                names.push_back("exefs/icon");
                return names;
            },
        };
    }
}
