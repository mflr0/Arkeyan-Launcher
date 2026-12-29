#include "shared/disc/languages.h"
#include "shared/disc/layer.h"
#include "shared/collection/datadir.h"
#include "shared/vfs.h"
#include <algorithm>
#include <cstdio>

namespace disc
{
    namespace
    {
        constexpr std::string_view Extension = ".layer";
    }

    std::filesystem::path LanguagesFolder(std::string_view game) { return datadir::GameFiles(game) / "languages"; }

    AddedLanguages FindLanguages(const std::filesystem::path& folder)
    {
        AddedLanguages found;
        if (LayerVersion(folder / "base.layer") != LanguagesVersion)
            return found;
        std::error_code error;
        for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        {
            const std::string name = datadir::Text(it->path().filename());
            for (auto [prefix, list] : { std::pair("text-", &found.text), std::pair("voice-", &found.voice) })
                if (name.starts_with(prefix) && name.ends_with(Extension) &&
                    LayerVersion(it->path()) == LanguagesVersion)
                    list->push_back(name.substr(std::string_view(prefix).size(),
                        name.size() - std::string_view(prefix).size() - Extension.size()));
        }
        std::sort(found.text.begin(), found.text.end());
        std::sort(found.voice.begin(), found.voice.end());
        return found;
    }

    bool LayLanguages(
        DiscFileSystem& files, const std::filesystem::path& folder, const std::string& text, const std::string& voice)
    {
        const AddedLanguages added = FindLanguages(folder);
        const auto has = [](const std::vector<std::string>& list, const std::string& code) {
            return std::find(list.begin(), list.end(), code) != list.end();
        };
        const bool textAdded = has(added.text, text), voiceAdded = has(added.voice, voice);
        if (!textAdded && !voiceAdded)
            return false;
        const auto lay = [&](const std::string& name) {
            std::string error;
            if (files.AddLayer(folder / (name + std::string(Extension)), LanguagesVersion, error))
                return true;
            fprintf(stderr, "[language] %s is not used: %s\n", name.c_str(), error.c_str());
            return false;
        };
        if (!lay("base"))
            return false;
        const bool textLaid = textAdded && lay("text-" + text), voiceLaid = voiceAdded && lay("voice-" + voice);
        fprintf(stderr, "[language] added: text %s, voices %s\n", textLaid ? text.c_str() : "the game's",
            voiceLaid ? voice.c_str() : "the game's");
        return textLaid;
    }
}
