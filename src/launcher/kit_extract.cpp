#include "launcher/kit_extract.h"
#include "shared/collection/datadir.h"
#include <SDL3/SDL.h>
#include <fstream>

namespace kitextract
{
    namespace
    {
        bool Remembered(const std::filesystem::path& stamp, const std::string& key)
        {
            std::ifstream in(stamp);
            std::string remembered;
            return in && std::getline(in, remembered) && remembered == key;
        }

        std::filesystem::path WithExtension(std::filesystem::path file, const char* extension)
        {
            return file.replace_extension(extension);
        }
    }

    bool Extract(const std::filesystem::path& file, const char* option, const std::string& image,
        const std::filesystem::path& builder, const std::string& key, bool (*valid)(const std::filesystem::path&))
    {
        std::error_code error;
        if (file.empty())
            return false;
        const bool cached = std::filesystem::is_regular_file(file, error) && valid(file);
        const std::filesystem::path stamp = WithExtension(file, ".kit"), none = WithExtension(file, ".none");
        if (cached && Remembered(stamp, key))
            return true;
        if (Remembered(none, key))
            return cached;
        if (builder.empty() || !std::filesystem::is_regular_file(builder, error))
            return cached; // keep a cached file offline; a missing kit is retried at the next disc check
        std::filesystem::create_directories(file.parent_path(), error);

        std::filesystem::path refresh = WithExtension(file, "");
        refresh += ".new";
        refresh += file.extension();
        std::filesystem::remove(refresh, error);
        const std::string program = datadir::Text(builder), disc = image, out = datadir::Text(refresh);
        const char* arguments[] = { program.c_str(), "--iso", disc.c_str(), option, out.c_str(), nullptr };
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
#if defined(_WIN32)
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#endif
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        int code = -1;
        if (process != nullptr)
        {
            SDL_WaitProcess(process, true, &code);
            SDL_DestroyProcess(process);
        }
        if (code == 0 && valid(refresh) && SDL_RenamePath(out.c_str(), datadir::Text(file).c_str()))
        {
            std::ofstream(stamp, std::ios::trunc) << key << "\n";
            std::filesystem::remove(none, error);
            return true;
        }
        std::filesystem::remove(refresh, error);
        std::ofstream(none, std::ios::trunc) << key << "\n";
        return cached;
    }
}
