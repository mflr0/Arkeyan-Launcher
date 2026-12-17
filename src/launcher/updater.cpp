#include "launcher/updater.h"
#include "launcher/android_app.h"
#include "launcher/env.h"
#include "launcher/i18n.h"
#include "launcher/game_install.h"
#include "launcher/launcher.h"
#include "shared/collection/collection.h"
#include "shared/collection/datadir.h"
#include "shared/collection/progress.h"
#include "shared/collection/save_backup.h"
#include "launcher/profiles.h"
#include "launcher/ui/launcher_ui.h"
#include "shared/dir_list.h"
#include "shared/collection/file_list.h"
#include "shared/collection/json.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>
#include <fmt/format.h>
#include <fstream>
#include <initializer_list>
#include <miniz.h>
#include <optional>
#if defined(_WIN32)
#include <sys/utime.h>
#else
#include <utime.h>
#endif

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <stdio.h> // renamex_np
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#ifndef LAUNCHER_VERSION_STRING
#define LAUNCHER_VERSION_STRING "0.0.0"
#endif

namespace fs = std::filesystem;

namespace
{
    fs::path FromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

    std::string ToUtf8(const fs::path& path)
    {
        std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    std::string ReadText(const fs::path& file)
    {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    }

    bool Writable(const fs::path& folder)
    {
        std::error_code error;
        fs::path probe = folder / ".arkeyan-write-test";
        std::ofstream(probe) << 1;
        bool ok = fs::exists(probe, error);
        fs::remove(probe, error);
        return ok;
    }

#if !defined(__ANDROID__)
    std::string CurlProgram()
    {
#if defined(_WIN32)
        if (const char* root = SDL_getenv("SystemRoot"))
        {
            fs::path system = FromUtf8(root) / "System32" / "curl.exe";
            std::error_code error;
            if (fs::exists(system, error))
                return ToUtf8(system);
        }
        return "curl.exe";
#else
        return "curl";
#endif
    }

    // `arguments` run to completion, polling `tick` (which may ask to stop); curl's messages in `output`.
    bool RunCurl(const std::vector<std::string>& arguments, std::string& output, const std::function<bool()>& tick)
    {
        std::vector<const char*> argv;
        for (const std::string& argument : arguments)
            argv.push_back(argument.c_str());
        argv.push_back(nullptr);
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
#if defined(_WIN32)
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#endif
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (process == nullptr)
        {
            output = Tf("curl couldn't start ({})", SDL_GetError());
            return false;
        }
        SDL_IOStream* stream = static_cast<SDL_IOStream*>(
            SDL_GetPointerProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_STDOUT_POINTER, nullptr));
        int code = -1;
        bool exited = false;
        char buffer[2048];
        for (;;)
        {
            size_t read = stream != nullptr ? SDL_ReadIO(stream, buffer, sizeof(buffer)) : 0;
            if (read > 0)
            {
                if (output.size() < 4096)
                    output.append(buffer, read);
                continue;
            }
            if (!exited && SDL_WaitProcess(process, false, &code))
                exited = true;
            if (exited)
            {
                // Drain what is left, then stop.
                while (stream != nullptr && (read = SDL_ReadIO(stream, buffer, sizeof(buffer))) > 0)
                    if (output.size() < 4096)
                        output.append(buffer, read);
                break;
            }
            if (!tick())
            {
                SDL_KillProcess(process, true);
                SDL_WaitProcess(process, true, &code);
                SDL_DestroyProcess(process);
                output = "cancelled";
                return false;
            }
            SDL_Delay(40);
        }
#if defined(_WIN32)
        // SDL reports 0 for a background process: read curl's own code (SDL's open handle keeps the PID ours).
        if (HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                DWORD(SDL_GetNumberProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PID_NUMBER, 0))))
        {
            DWORD exitCode = 0;
            if (GetExitCodeProcess(handle, &exitCode))
                code = int(exitCode);
            CloseHandle(handle);
        }
#endif
        SDL_DestroyProcess(process);
        return code == 0;
    }
#endif

    std::string Trimmed(std::string text)
    {
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
            text.pop_back();
        size_t first = 0;
        while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first])))
            first++;
        return text.substr(first);
    }

    // A zip entry's name safe to put under a folder: relative, no "..".
    bool SafeEntry(const std::string& name)
    {
        if (name.empty() || name[0] == '/' || name[0] == '\\' || name.find(':') != std::string::npos ||
            name.find('\0') != std::string::npos)
            return false;
        size_t begin = 0;
        while (begin <= name.size())
        {
            size_t end = name.find_first_of("/\\", begin);
            if (end == std::string::npos)
                end = name.size();
            if (name.substr(begin, end - begin) == "..")
                return false;
            begin = end + 1;
        }
        return true;
    }

    // What one zip may unpack, far above every kit (at most ~5000 entries, 300 MB): a zip deflates up to ~1000:1, so an
    // unchecked one could fill the disk. miniz stops an entry that inflates past the size it declares.
    constexpr mz_uint MaxZipEntries = 20000;
    constexpr uint64_t MaxZipEntryBytes = 1ull << 30;
    constexpr uint64_t MaxZipBytes = 4ull << 30;

    bool ZipLink(const fs::path& path)
    {
        std::error_code error;
#if defined(_WIN32)
        DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            return true; // includes junctions
#endif
        return fs::is_symlink(fs::symlink_status(path, error));
    }

    bool ZipDestination(const fs::path& path, const fs::path& root)
    {
        // Never write through a link, including one made by an earlier entry of this archive.
        fs::path relative = path.lexically_normal().lexically_relative(root.lexically_normal());
        if (relative.empty() || *relative.begin() == ".." || ZipLink(root))
            return false;
        fs::path current = root;
        for (const fs::path& part : relative)
        {
            current /= part;
            if (ZipLink(current))
                return false;
        }
        return true;
    }

    // The kit's builder at the root of `folder`: Arkeyan-Builder, SkyBuild (kits up to 0.7.2), or SSABuild (0.4.x launchers).
    // A kit's file list counts too: an antivirus may take the builder as soon as it is extracted, and the file check then
    // names it (integrity.h) rather than "not a game kit".
    bool HoldsBuilder(const fs::path& folder)
    {
        std::error_code error;
        if (fs::is_regular_file(folder / filelist::ListName, error))
            return true;
#if defined(_WIN32)
        return fs::exists(folder / "Arkeyan-Builder.exe", error) || fs::exists(folder / "SkyBuild.exe", error) ||
               fs::exists(folder / "SSABuild.exe", error);
#else
        return fs::exists(folder / "Arkeyan-Builder", error) || fs::exists(folder / "SkyBuild", error) ||
               fs::exists(folder / "SSABuild", error);
#endif
    }
}

// ---- Versions -----------------------------------------------------------------------------------------------------

SemVer ParseSemVer(std::string_view text)
{
    SemVer version;
    size_t i = 0;
    while (i < text.size() && !std::isdigit(static_cast<unsigned char>(text[i])))
        i++;
    if (i >= text.size())
        return version;
    int parts[3] = { 0, 0, 0 };
    for (int p = 0; p < 3; p++)
    {
        if (i >= text.size() || !std::isdigit(static_cast<unsigned char>(text[i])))
            break;
        long value = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])))
            value = std::min(value * 10 + (text[i++] - '0'), 1000000000L);
        parts[p] = int(value);
        if (i < text.size() && text[i] == '.' && p < 2)
            i++;
        else
            break;
    }
    version.major = parts[0];
    version.minor = parts[1];
    version.patch = parts[2];
    version.valid = true;
    if (i < text.size() && text[i] == '-')
    {
        size_t end = text.find('+', i);
        version.pre = std::string(text.substr(i + 1, end == std::string_view::npos ? end : end - i - 1));
    }
    else if (i < text.size() && std::isalpha(static_cast<unsigned char>(text[i])) &&
             std::isdigit(static_cast<unsigned char>(text[i - 1])))
    {
        // A test build's "0.9.8b1": letters then digits right after the numbers, up to the end or a "+".
        size_t end = i;
        while (end < text.size() && std::isalpha(static_cast<unsigned char>(text[end])))
            end++;
        while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])))
            end++;
        if (end == text.size() || text[end] == '+')
            version.pre = std::string(text.substr(i, end - i));
    }
    return version;
}

namespace
{
    // Runs of digits compare as numbers, the rest as text: "b2" < "b10", "beta.2" < "beta.10", "beta" < "rc".
    int ComparePre(std::string_view a, std::string_view b)
    {
        auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
        size_t i = 0, j = 0;
        while (i < a.size() && j < b.size())
        {
            if (digit(a[i]) && digit(b[j]))
            {
                size_t ei = i, ej = j;
                while (ei < a.size() && digit(a[ei]))
                    ei++;
                while (ej < b.size() && digit(b[ej]))
                    ej++;
                std::string_view na = a.substr(i, ei - i), nb = b.substr(j, ej - j);
                while (na.size() > 1 && na.front() == '0')
                    na.remove_prefix(1);
                while (nb.size() > 1 && nb.front() == '0')
                    nb.remove_prefix(1);
                if (na.size() != nb.size())
                    return na.size() < nb.size() ? -1 : 1;
                if (int c = na.compare(nb); c != 0)
                    return c < 0 ? -1 : 1;
                i = ei;
                j = ej;
                continue;
            }
            if (a[i] != b[j])
                return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]) ? -1 : 1;
            i++;
            j++;
        }
        if (i < a.size() || j < b.size())
            return i < a.size() ? 1 : -1;
        return 0;
    }
}

int CompareSemVer(const SemVer& a, const SemVer& b)
{
    if (a.major != b.major)
        return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor)
        return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch)
        return a.patch < b.patch ? -1 : 1;
    if (a.pre == b.pre)
        return 0;
    if (a.pre.empty())
        return 1;  // 1.0.0 is after 1.0.0-beta
    if (b.pre.empty())
        return -1;
    return ComparePre(a.pre, b.pre);
}

std::string LauncherVersion() { return LAUNCHER_VERSION_STRING; }

bool IsBetaVersion(std::string_view version)
{
    SemVer parsed = ParseSemVer(version);
    return parsed.valid && !parsed.pre.empty();
}

// ---- Releases -----------------------------------------------------------------------------------------------------

namespace
{
    void ReadRelease(const collection::Json& root, ReleaseInfo& release)
    {
        release = {};
        release.tag = root["tag_name"].AsString();
        release.name = root["name"].AsString();
        release.notes = root["body"].AsString();
        release.pageUrl = root["html_url"].AsString();
        release.prerelease = root["prerelease"].AsBool();
        for (const collection::Json& asset : root["assets"].Items())
            release.assets.push_back({ asset["name"].AsString(), asset["browser_download_url"].AsString(),
                uint64_t(asset["size"].AsNumber()) });
    }
}

bool ParseRelease(const std::string& json, ReleaseInfo& release, std::string* error)
{
    collection::Json root;
    std::string parseError;
    if (!collection::Json::Parse(json, root, parseError))
    {
        if (error != nullptr)
            *error = Tf("The answer isn't valid JSON ({})", parseError);
        return false;
    }
    if (root["tag_name"].AsString().empty())
    {
        if (error != nullptr)
            *error = root["message"].IsString() ? Tf("GitHub says: {}", root["message"].AsString())
                                                : std::string(Tr("The answer has no release in it"));
        return false;
    }
    ReadRelease(root, release);
    return true;
}

bool ParseReleaseList(const std::string& json, std::vector<ReleaseInfo>& releases, std::string* error)
{
    releases.clear();
    collection::Json root;
    std::string parseError;
    if (!collection::Json::Parse(json, root, parseError))
    {
        if (error != nullptr)
            *error = Tf("The answer isn't valid JSON ({})", parseError);
        return false;
    }
    if (!root.IsArray())
    {
        if (error != nullptr)
            *error = root["message"].IsString() ? Tf("GitHub says: {}", root["message"].AsString())
                                                : std::string(Tr("The answer has no release in it"));
        return false;
    }
    for (const collection::Json& item : root.Items())
    {
        if (item["tag_name"].AsString().empty() || item["draft"].AsBool())
            continue;
        ReleaseInfo release;
        ReadRelease(item, release);
        releases.push_back(std::move(release));
    }
    return true;
}

const ReleaseInfo* NewestRelease(const std::vector<ReleaseInfo>& releases, bool betas)
{
    const ReleaseInfo* best = nullptr;
    SemVer bestVersion;
    for (const ReleaseInfo& release : releases)
    {
        SemVer version = ParseSemVer(release.tag);
        if (!version.valid || (!betas && (release.prerelease || !version.pre.empty())))
            continue;
        if (best == nullptr || CompareSemVer(version, bestVersion) > 0)
        {
            best = &release;
            bestVersion = version;
        }
    }
    return best;
}

std::string StripHtmlComments(std::string text)
{
    for (size_t begin = text.find("<!--"); begin != std::string::npos; begin = text.find("<!--", begin))
    {
        size_t end = text.find("-->", begin + 4);
        if (end == std::string::npos)
        {
            text.erase(begin);
            break;
        }
        text.erase(begin, end + 3 - begin);
    }
    return text;
}

void ParseGamesLine(const std::string& notes, const std::string& tag, std::vector<GameUpdate>& games)
{
    games.clear();
    size_t begin = notes.find("<!--");
    while (begin != std::string::npos)
    {
        size_t end = notes.find("-->", begin + 4);
        if (end == std::string::npos)
            return;
        std::string body = Trimmed(notes.substr(begin + 4, end - begin - 4));
        if (body.starts_with("games:"))
        {
            std::string rest = body.substr(6);
            size_t pos = 0;
            while (pos < rest.size())
            {
                size_t stop = rest.find_first_of(" \t\r\n", pos);
                if (stop == std::string::npos)
                    stop = rest.size();
                std::string item = rest.substr(pos, stop - pos);
                pos = stop + 1;
                size_t eq = item.find('=');
                if (eq == std::string::npos || eq == 0)
                    continue;
                GameUpdate game{ item.substr(0, eq), item.substr(eq + 1), tag };
                bool idOk = std::all_of(game.id.begin(), game.id.end(),
                    [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
                SemVer version = ParseSemVer(game.version);
                bool plain = !game.version.empty() && std::all_of(game.version.begin(), game.version.end(),
                                                          [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
                if (idOk && plain && version.valid)
                    games.push_back(std::move(game));
            }
            return; // the first games line counts
        }
        begin = notes.find("<!--", end + 3);
    }
}

const ReleaseAsset* FindAsset(const ReleaseInfo& release, std::string_view name)
{
    for (const ReleaseAsset& asset : release.assets)
        if (asset.name == name)
            return &asset;
    return nullptr;
}

std::string FindChecksum(const std::string& sums, std::string_view name)
{
    size_t begin = 0;
    while (begin < sums.size())
    {
        size_t end = sums.find('\n', begin);
        if (end == std::string::npos)
            end = sums.size();
        std::string line = Trimmed(sums.substr(begin, end - begin));
        begin = end + 1;
        size_t space = line.find_first_of(" \t");
        if (space != 64)
            continue;
        std::string file = Trimmed(line.substr(space));
        if (!file.empty() && file[0] == '*')
            file.erase(0, 1);
        if (file == name)
        {
            std::string hash = line.substr(0, 64);
            for (char& c : hash)
                c = char(std::tolower(static_cast<unsigned char>(c)));
            return hash;
        }
    }
    return {};
}

std::string LauncherAssetName()
{
#if defined(_WIN32)
    return "ArkeyanLauncher.exe";
#elif defined(__APPLE__)
    return "ArkeyanLauncher-macOS.zip";
#elif defined(__ANDROID__)
    return "ArkeyanLauncher-android-arm64.apk";
#else
    return "ArkeyanLauncher-x86_64.AppImage";
#endif
}

std::string KitPlatform()
{
#if defined(_WIN32)
    return "windows-x64";
#elif defined(__APPLE__)
    return "macos-arm64";
#elif defined(__ANDROID__)
    return "android-arm64";
#else
    return "linux-x64";
#endif
}

std::string KitAssetName() { return "skylanders-kit-" + KitPlatform() + ".zip"; }

// ARKEYAN_LAUNCHER_UPDATE_URL: a local fake release (file://) for the tests, never a remote server. Anything else, empty
// included, is ignored, and the real GitHub addresses and checks stay. Each new value is logged once.
static std::string UpdateOverride()
{
    const char* value = LauncherEnv("ARKEYAN_LAUNCHER_UPDATE_URL");
    const std::string url = value != nullptr ? value : "";
    const bool honoured = url.starts_with("file://");
    static std::mutex mutex;
    static std::optional<std::string> logged;
    std::lock_guard lock(mutex);
    if (value != nullptr && logged != url)
    {
        logged = url;
        if (honoured)
            SDL_Log("[update] test releases from %s", url.c_str());
        else
            SDL_Log("[update] ignored update URL override (only file:// is allowed)");
    }
    return honoured ? url : std::string();
}

std::string LatestReleaseUrl(const std::string& repo)
{
    if (const std::string url = UpdateOverride(); !url.empty())
        return url;
    return "https://api.github.com/repos/" + repo + "/releases/latest";
}

std::string ReleaseListUrl(const std::string& repo)
{
    if (const std::string url = UpdateOverride(); !url.empty())
    {
        std::string base = url;
        return base.substr(0, base.find_last_of('/') + 1) + "releases.json";
    }
    return "https://api.github.com/repos/" + repo + "/releases?per_page=30";
}

fs::path KitFolderFor(const fs::path& kitRoot, const std::string& tag)
{
    std::string name;
    for (char c : tag)
        name += std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_' ? c : '_';
    if (name == "." || name == "..")
        name = "kit";
    return kitRoot / FromUtf8(name.empty() ? "kit" : name);
}

std::string TaggedReleaseUrl(const std::string& repo, const std::string& tag)
{
    if (const std::string url = UpdateOverride(); !url.empty())
    {
        std::string base = url;
        return base.substr(0, base.find_last_of('/') + 1) + tag + ".json";
    }
    return "https://api.github.com/repos/" + repo + "/releases/tags/" + tag;
}

// ---- Download and checks ------------------------------------------------------------------------------------------

HttpResult HttpDownload(const std::string& url, const fs::path& file, const std::function<void(uint64_t)>& progress,
    const std::atomic<bool>* cancel)
{
    HttpResult result;
    if (url.empty() || !(url.starts_with("https://") || (url.starts_with("file://") && !UpdateOverride().empty())))
    {
        result.error = Tr("The address isn't a secure one (https)");
        return result;
    }
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    fs::path part = file;
    part += ".part";
    fs::remove(part, error);
    std::string agent = "ArkeyanLauncher/" + LauncherVersion();
    std::string output;
    uint64_t lastReport = 0;
    auto tick = [&] {
        if (cancel != nullptr && *cancel)
            return false;
        uint64_t now = SDL_GetTicks();
        if (progress && now - lastReport > 150)
        {
            lastReport = now;
            std::error_code sizeError;
            auto size = fs::file_size(part, sizeError);
            if (!sizeError)
                progress(uint64_t(size));
        }
        return true;
    };
#if defined(__ANDROID__)
    bool ok = androidapp::HttpGet(url, ToUtf8(part), agent, output, tick);
#else
    std::vector<std::string> arguments{ CurlProgram(), "-fsSL", "--connect-timeout", "15", "--max-time", "1800",
        "--retry", "2", "-A", agent, "-H", "Accept: application/vnd.github+json", "-o", ToUtf8(part), url };
    if (url.starts_with("https://"))
        arguments.insert(
            arguments.begin() + 1, { "--proto", "=https", "--tlsv1.2" }); // https only, never a redirect to plain http
    bool ok = RunCurl(arguments, output, tick);
#endif
    if (!ok || !fs::exists(part, error))
    {
        fs::remove(part, error);
        output = Trimmed(output);
        if (output.empty())
            output = Tr("no answer");
        result.error = output == "cancelled" ? output : Tf("The download failed: {}", output);
        return result;
    }
    fs::remove(file, error);
    fs::rename(part, file, error);
    if (error)
    {
        result.error = Tf("Couldn't save the download: {}", error.message());
        return result;
    }
    if (progress)
        progress(uint64_t(fs::file_size(file, error)));
    result.ok = true;
    return result;
}

bool TrustedAssetUrl(const std::string& url, const std::string& repo)
{
    if (!UpdateOverride().empty())
        return url.starts_with("file://"); // a local fake release's own files only
    const size_t slash = repo.find('/');
    if (slash == std::string::npos || slash == 0)
        return false;
    auto lower = [](std::string text) {
        for (char& c : text)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    // Only the configured repository itself. GitHub redirects the old name's API to the new
    // name, whose asset URLs carry the new one.
    std::string expected = lower(repo);
    if (expected == "mflr0/skylauncher")
        expected = "mflr0/arkeyan-launcher";
    const std::string address = lower(url);
    return address.starts_with("https://github.com/" + expected + "/releases/download/") &&
           address.find("..") == std::string::npos;
}

fs::path DownloadVerified(const ReleaseInfo& release, std::string_view assetName, const fs::path& folder,
    const std::function<void(uint64_t)>& progress, const std::atomic<bool>* cancel, std::string& error)
{
    const ReleaseAsset* asset = FindAsset(release, assetName);
    const ReleaseAsset* sums = FindAsset(release, "SHA256SUMS");
    if ((asset != nullptr && !TrustedAssetUrl(asset->url, release.repo)) ||
        (sums != nullptr && !TrustedAssetUrl(sums->url, release.repo)))
    {
        error = Tf("{} points outside its GitHub release, so it wasn't installed", release.tag);
        return {};
    }
    if (asset == nullptr)
    {
        error = Tf("{} has no {} for this device", release.tag, assetName);
        return {};
    }
    if (sums == nullptr)
    {
        error = Tf("{} can't be verified, so it wasn't installed", release.tag);
        return {};
    }
    std::error_code fsError;
    fs::create_directories(folder, fsError);
    fs::path sumsFile = folder / "SHA256SUMS";
    if (HttpResult result = HttpDownload(sums->url, sumsFile, {}, cancel); !result.ok)
    {
        error = result.error;
        return {};
    }
    std::string expected = FindChecksum(ReadText(sumsFile), assetName);
    fs::remove(sumsFile, fsError);
    if (expected.empty())
    {
        error = Tf("{} can't be verified, so it wasn't installed", assetName);
        return {};
    }
    fs::path file = folder / FromUtf8(std::string(assetName));
    if (HttpResult result = HttpDownload(asset->url, file, progress, cancel); !result.ok)
    {
        error = result.error;
        return {};
    }
    std::string actual = filelist::Sha256OfFile(file, cancel);
    if (cancel != nullptr && *cancel)
    {
        fs::remove(file, fsError);
        error = "cancelled";
        return {};
    }
    if (actual != expected)
    {
        fs::remove(file, fsError);
        error = Tr("The download is damaged: nothing was installed");
        return {};
    }
    return file;
}

// ---- Replacing what runs ------------------------------------------------------------------------------------------

namespace
{
    fs::path BackupOf(const fs::path& target)
    {
        fs::path backup = target;
        backup += ".old";
        return backup;
    }

    // An update stopped between ReplaceInPlace's two moves leaves only the .old: it goes back in place.
    void RestoreInterrupted(const fs::path& target, const fs::path& backup)
    {
        std::error_code error;
        if (!fs::exists(target, error) && fs::exists(backup, error))
            fs::rename(backup, target, error);
    }

#if defined(_WIN32)
    // A running exe can be linked and renamed, not overwritten: the backup is a second link to it, then one rename with
    // POSIX semantics (Windows 10 1809 and later) replaces the name. Folders have no such step.
    bool SwapAtomically(const fs::path& target, const fs::path& fresh, const fs::path& backup)
    {
        std::error_code error;
        if (!fs::is_regular_file(target, error) || !CreateHardLinkW(backup.c_str(), target.c_str(), nullptr))
            return false;
        bool replaced = false;
        HANDLE file = CreateFileW(fresh.c_str(), DELETE | SYNCHRONIZE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE)
        {
            const std::wstring name = target.wstring();
            std::vector<char> buffer(sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t));
            auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
            info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
            info->FileNameLength = DWORD(name.size() * sizeof(wchar_t));
            std::copy(name.begin(), name.end(), info->FileName);
            replaced = SetFileInformationByHandle(file, FileRenameInfoEx, info, DWORD(buffer.size())) != 0;
            CloseHandle(file);
        }
        if (!replaced)
            fs::remove(backup, error);
        return replaced;
    }
#else
    // Swaps the two names in one step (APFS and HFS+, Linux 3.15 and later), then the old one, now at `fresh`, becomes
    // the backup; a leftover there goes with the update's work folder.
    bool SwapAtomically(const fs::path& target, const fs::path& fresh, const fs::path& backup)
    {
#if defined(__APPLE__)
        bool swapped = renamex_np(fresh.c_str(), target.c_str(), RENAME_SWAP) == 0;
#elif defined(__linux__) && defined(SYS_renameat2)
        constexpr unsigned kRenameExchange = 2; // RENAME_EXCHANGE, absent from older C libraries
        bool swapped = syscall(SYS_renameat2, AT_FDCWD, fresh.c_str(), AT_FDCWD, target.c_str(), kRenameExchange) == 0;
#else
        bool swapped = false;
#endif
        if (swapped)
        {
            std::error_code error;
            fs::rename(fresh, backup, error);
        }
        return swapped;
    }
#endif
}

bool ReplaceInPlace(const fs::path& target, const fs::path& fresh, std::string& error)
{
    std::error_code fsError;
    const fs::path backup = BackupOf(target);
    RestoreInterrupted(target, backup);
    fs::remove_all(backup, fsError);
    bool hadTarget = fs::exists(target, fsError);
    if (hadTarget && fs::exists(fresh, fsError) && SwapAtomically(target, fresh, backup))
        return true;
    // No one-step swap here (a Windows folder, a volume without it): two moves, the .old put back if a stop falls
    // between them (RestoreInterrupted).
    if (hadTarget)
    {
        fs::rename(target, backup, fsError);
        if (fsError)
        {
            error = Tf("Couldn't move {} aside: {}", ToUtf8(target.filename()), fsError.message());
            return false;
        }
    }
    fs::rename(fresh, target, fsError);
    if (fsError)
    {
        std::string reason = fsError.message();
        error = Tf("Couldn't put the new {} in place: {}", ToUtf8(target.filename()), reason);
        if (hadTarget)
        {
            fs::rename(backup, target, fsError); // roll back
            if (fsError)
                error = Tf("Couldn't put the new {} in place, and the old one is left as {}: {}",
                    ToUtf8(target.filename()), ToUtf8(backup.filename()), reason);
        }
        return false;
    }
    return true;
}

void CleanupOldUpdate(const fs::path& target)
{
    if (target.empty())
        return;
    const fs::path backup = BackupOf(target);
    RestoreInterrupted(target, backup); // never delete the only copy
    std::error_code error;
    fs::remove_all(backup, error);
    fs::remove_all(target.parent_path() / ".skylauncher-update", error);
}

// miniz opens a narrow path in the ANSI code page on Windows, so a folder with accents (a user name) is out of its reach:
// the zip is read and the files are written through streams opened from their std::filesystem::path.
namespace
{
    size_t ReadZipAt(void* opaque, mz_uint64 offset, void* buffer, size_t size)
    {
        std::ifstream& stream = *static_cast<std::ifstream*>(opaque);
        stream.clear();
        stream.seekg(std::streamoff(offset));
        stream.read(static_cast<char*>(buffer), std::streamsize(size));
        return size_t(stream.gcount());
    }

    size_t WriteZipTo(void* opaque, mz_uint64, const void* buffer, size_t size)
    {
        std::ofstream& stream = *static_cast<std::ofstream*>(opaque);
        stream.write(static_cast<const char*>(buffer), std::streamsize(size));
        return stream ? size : 0;
    }

    // The date the file has in the zip, as miniz sets it after writing a file (a kit with no version file is told by its date).
    void SetZipTime(const fs::path& file, time_t time)
    {
#if defined(_WIN32)
        _utimbuf times{ time, time };
        _wutime(file.c_str(), &times);
#else
        utimbuf times{ time, time };
        utime(file.c_str(), &times);
#endif
    }
}

bool ExtractZip(const fs::path& zip, const fs::path& folder, std::string& error, int64_t freeBytes)
{
    std::ifstream zipFile(zip, std::ios::binary | std::ios::ate);
    mz_zip_archive archive{};
    archive.m_pRead = ReadZipAt;
    archive.m_pIO_opaque = &zipFile;
    if (!zipFile || !mz_zip_reader_init(&archive, mz_uint64(zipFile.tellg()), 0))
    {
        error = Tr("The download isn't a zip file");
        return false;
    }
    // The whole budget first, before anything is written: entry count, sizes, and names that would land on one file on a
    // disk that ignores case (shortcut: ASCII case only, kit names are ASCII).
    uint64_t total = 0;
    std::set<std::string> folded;
    bool fits = mz_zip_reader_get_num_files(&archive) <= MaxZipEntries;
    for (mz_uint i = 0; fits && i < mz_zip_reader_get_num_files(&archive); i++)
    {
        mz_zip_archive_file_stat stat;
        fits = mz_zip_reader_file_stat(&archive, i, &stat) && stat.m_uncomp_size <= MaxZipEntryBytes;
        if (!fits)
            break;
        total += stat.m_uncomp_size;
        std::string name = stat.m_filename;
        std::replace(name.begin(), name.end(), '\\', '/');
        while (!name.empty() && name.back() == '/')
            name.pop_back();
        std::transform(name.begin(), name.end(), name.begin(),
            [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + 32 : c); });
        fits = total <= MaxZipBytes && folded.insert(name).second;
    }
    if (!fits)
    {
        mz_zip_reader_end(&archive);
        error = Tr("The zip file is damaged");
        return false;
    }
    std::error_code fsError;
    fs::path existing = folder;
    while (!fs::exists(existing, fsError) && existing.has_relative_path())
        existing = existing.parent_path();
    const int64_t room = freeBytes >= 0 ? freeBytes : int64_t(fs::space(existing, fsError).available);
    constexpr uint64_t Reserve = 64ull << 20; // kept free besides the files
    if (!fsError && uint64_t(room) < total + (freeBytes >= 0 ? 0 : Reserve))
    {
        mz_zip_reader_end(&archive);
        error =
            Tf("Not enough space: {} needed, {} free.", LauncherFormatSize(total), LauncherFormatSize(uint64_t(room)));
        return false;
    }
    fsError.clear();
    fs::create_directories(folder, fsError);
    bool ok = !fsError && !ZipLink(folder);
    if (!ok)
        error = Tr("The zip file is damaged");
    for (mz_uint i = 0; ok && i < mz_zip_reader_get_num_files(&archive); i++)
    {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&archive, i, &stat))
        {
            error = Tr("The zip file is damaged");
            ok = false;
            break;
        }
        std::string name = stat.m_filename;
        if (!SafeEntry(name))
        {
            error = Tr("The zip file is damaged");
            ok = false;
            break;
        }
        fs::path out = folder / FromUtf8(name);
        if (!ZipDestination(out, folder))
        {
            error = Tr("The zip file is damaged");
            ok = false;
            break;
        }
        if (mz_zip_reader_is_file_a_directory(&archive, i))
        {
            fs::create_directories(out, fsError);
            if (fsError)
            {
                error = Tf("Couldn't unpack {}", name);
                ok = false;
            }
            continue;
        }
        fs::create_directories(out.parent_path(), fsError);
        if (fsError)
        {
            error = Tf("Couldn't unpack {}", name);
            ok = false;
            break;
        }
        unsigned mode = (stat.m_external_attr >> 16) & 07777;
        bool fromUnix = (stat.m_version_made_by >> 8) == 3; // `unix` is a predefined macro on Linux
        if (fromUnix && (stat.m_external_attr >> 16 & 0170000) == 0120000) // a symbolic link: its target is the content
        {
            if (stat.m_uncomp_size > 32768)
            {
                error = Tr("The zip file is damaged");
                ok = false;
                break;
            }
            std::string target(size_t(stat.m_uncomp_size), '\0');
            if (!mz_zip_reader_extract_to_mem(&archive, i, target.data(), target.size(), 0) || !SafeEntry(target))
            {
                error = Tr("The zip file is damaged");
                ok = false;
                break;
            }
            fs::remove(out, fsError);
            fs::create_symlink(FromUtf8(target), out, fsError);
            if (fsError)
            {
                error = Tf("Couldn't unpack {}", name);
                ok = false;
            }
            continue;
        }
        std::ofstream file(out, std::ios::binary | std::ios::trunc);
        const bool unpacked = file && mz_zip_reader_extract_to_callback(&archive, i, WriteZipTo, &file, 0);
        file.close();
        if (!unpacked || !file)
        {
            error = Tf("Couldn't unpack {}", name);
            ok = false;
            break;
        }
        SetZipTime(out, stat.m_time);
        if (fromUnix && mode != 0)
            fs::permissions(out, fs::perms(mode), fs::perm_options::replace, fsError);
    }
    mz_zip_reader_end(&archive);
    return ok;
}

fs::path LauncherSelf()
{
#if defined(_WIN32)
    wchar_t buffer[32768];
    DWORD length = GetModuleFileNameW(nullptr, buffer, DWORD(std::size(buffer)));
    return length > 0 && length < std::size(buffer) ? fs::path(std::wstring(buffer, length)) : fs::path();
#elif defined(__APPLE__)
    const char* base = SDL_GetBasePath();
    if (base == nullptr)
        return {};
    // .../<name>.app/Contents/Resources/ -> .../<name>.app (whatever the player named it)
    fs::path resources = FromUtf8(base);
    if (resources.filename().empty())
        resources = resources.parent_path();
    fs::path app = resources.parent_path().parent_path();
    if (resources.filename() == "Resources" && app.extension() == ".app" && Writable(app.parent_path()))
        return app;
    return {};
#else
    const char* image = SDL_getenv("APPIMAGE");
    return image != nullptr && *image != 0 ? FromUtf8(image) : fs::path();
#endif
}

bool InstallKitZip(const fs::path& zip, const fs::path& kitFolder, std::string& error)
{
    std::error_code fsError;
    fs::path staging = kitFolder;
    staging += ".new";
    fs::remove_all(staging, fsError);
    if (!ExtractZip(zip, staging, error))
    {
        fs::remove_all(staging, fsError);
        return false;
    }
    // A zip made around one folder ("skylanders-kit-windows-x64/...") is that folder.
    fs::path fresh = staging;
    if (!HoldsBuilder(fresh))
    {
        std::vector<fs::path> children;
        for (const auto& entry : ListDirectory(staging, fsError))
            children.push_back(entry.path());
        if (children.size() == 1 && HoldsBuilder(children[0]))
            fresh = children[0];
    }
    if (!HoldsBuilder(fresh))
    {
        fs::remove_all(staging, fsError);
        error = Tr("The download isn't a game kit");
        return false;
    }
    bool ok;
    if (fs::exists(kitFolder, fsError))
        ok = ReplaceInPlace(kitFolder, fresh, error);
    else
    {
        fs::rename(fresh, kitFolder, fsError);
        ok = !fsError;
        if (!ok)
            error = Tf("Couldn't put the kit in place: {}", fsError.message());
    }
    fs::remove_all(staging, fsError);
    if (ok)
    {
        fs::path old = kitFolder;
        old += ".old";
        fs::remove_all(old, fsError);
    }
    return ok;
}

fs::path DownloadKit(const std::string& repo, const std::string& tag, const fs::path& kitRoot,
    const std::function<void(uint64_t, uint64_t)>& progress, const std::atomic<bool>* cancel, std::string& error,
    std::string* releaseTag, const fs::path& into)
{
    std::error_code fsError;
    fs::path work = kitRoot / ".download";
    fs::remove_all(work, fsError);
    fs::create_directories(work, fsError);
    ReleaseInfo release;
    std::string tagError;
    fs::path file = work / "release.json";
    // The release of this launcher's version, else the latest one.
    if (!(HttpDownload(TaggedReleaseUrl(repo, tag), file, {}, cancel).ok &&
            ParseRelease(ReadText(file), release, &tagError)))
    {
        HttpResult result = HttpDownload(LatestReleaseUrl(repo), file, {}, cancel);
        if (result.ok)
            result.ok = ParseRelease(ReadText(file), release, &result.error);
        if (!result.ok)
        {
            fs::remove_all(work, fsError);
            error = result.error;
            return {};
        }
    }
    release.repo = repo;
    const std::string kitAsset = KitAssetName();
    const ReleaseAsset* asset = FindAsset(release, kitAsset);
    if (asset == nullptr)
    {
        fs::remove_all(work, fsError);
        error = Tf("The release {} has no {}", release.tag, kitAsset);
        return {};
    }
    uint64_t size = asset->size;
    fs::path zip = DownloadVerified(
        release, kitAsset, work,
        [&](uint64_t bytes) {
            if (progress)
                progress(bytes, size);
        },
        cancel, error);
    fs::path folder;
    if (!zip.empty())
    {
        folder = into.empty() ? KitFolderFor(kitRoot, release.tag) : into;
        if (InstallKitZip(zip, folder, error))
        {
            if (releaseTag != nullptr)
                *releaseTag = release.tag;
        }
        else
            folder.clear();
    }
    fs::remove_all(work, fsError);
    return folder;
}

void KitDownloader::Join()
{
    if (m_thread.joinable())
        m_thread.join();
}

KitDownloader::Snapshot_ KitDownloader::Snapshot()
{
    std::lock_guard lock(m_mutex);
    return m_state;
}

void KitDownloader::Start(
    const std::string& repo, const std::string& tag, const fs::path& kitRoot, const fs::path& into)
{
    if (m_running)
        return;
    Join();
    m_running = true;
    m_cancel = false;
    {
        std::lock_guard lock(m_mutex);
        m_state = {};
        m_state.state = State::Running;
    }
    m_thread = std::thread([this, repo, tag, kitRoot, into] {
        std::string error, releaseTag;
        auto progress = [&](uint64_t bytes, uint64_t size) {
            std::lock_guard lock(m_mutex);
            m_state.done = bytes;
            m_state.total = size;
        };
        fs::path folder = DownloadKit(repo, tag, kitRoot, progress, &m_cancel, error, &releaseTag, into);
        std::lock_guard lock(m_mutex);
        // A cancel during the unpacking ends here too: the kit stays on disk for next time, the install does not start.
        m_state.state = m_cancel ? State::Cancelled : !folder.empty() ? State::Done : State::Failed;
        m_state.error = error;
        m_state.tag = releaseTag;
        m_state.folder = folder;
        m_running = false;
    });
}

bool OfferLauncherRelease(const ReleaseInfo& release, std::string_view current, bool betas)
{
    const SemVer target = ParseSemVer(release.tag), running = ParseSemVer(current);
    if (!target.valid || !running.valid || (!betas && (release.prerelease || !target.pre.empty())))
        return false;
    const int order = CompareSemVer(target, running);
    return order > 0 || (!betas && !running.pre.empty() && order != 0);
}

void OfferKitVersions(std::vector<GameUpdate>& games, const std::map<std::string, std::string>& kitVersions)
{
    for (GameUpdate& game : games)
    {
        auto found = kitVersions.find(game.id);
        game.version = found != kitVersions.end() ? found->second : std::string();
    }
}

bool GameNeedsRebuild(std::string_view offered, std::string_view installed)
{
    return !offered.empty() && offered != installed;
}

bool PruneDownloadedKits(const fs::path& root, std::string_view target, std::string& error)
{
    error.clear();
    if (!ParseSemVer(target).valid)
    {
        error = Tr("Couldn't prepare the game tools");
        return false;
    }
    std::error_code ec;
    const auto entries = ListDirectory(root, ec);
    if (ec == std::errc::no_such_file_or_directory)
        return true;
    if (!ec)
        for (const auto& entry : entries)
        {
            const auto status = entry.symlink_status(ec);
            if (ec)
                break;
            const std::string tag = ToUtf8(entry.path().filename());
            if (fs::is_directory(status) && !tag.starts_with(".") && !IsKitWorkFolder(tag) && IsNewer(tag, target))
            {
                fs::remove_all(entry.path(), ec);
                if (ec)
                    break;
            }
        }
    if (ec)
        error = Tr("Couldn't prepare the game tools");
    return !ec;
}

std::vector<fs::path> DowngradeDataPaths()
{
    std::vector<fs::path> paths{ FromUtf8(collection::Folder()), datadir::Root() / "Collection", profiles::Folder() };
    for (const GameInfo& game : g_games)
    {
        paths.push_back(savebackup::Root(game.id));
        paths.push_back(savebackup::BackupRoot(savebackup::Root(game.id)));
        for (const fs::path& folder : { progress::Folder(game.id),
                 LauncherDataFolder() / datadir::GameFolderName(game.id), datadir::Game(game.id) })
        {
            paths.push_back(folder / "saves");
            paths.push_back(folder / "saves-backup");
            paths.push_back(folder / "achievements.txt");
            paths.push_back(folder / "playtime.txt");
            paths.push_back(folder / "portal.txt");
        }
    }
    return paths;
}

bool CopyDowngradeData(
    const std::vector<fs::path>& paths, std::string_view version, std::string& error, const std::string& stamp)
{
    error.clear();
    // Only a version can enter the sibling name, never a path from a release answer.
    if (!ParseSemVer(version).valid || version.find_first_of("/\\") != std::string_view::npos)
    {
        error = Tr("Couldn't copy saves and figures");
        return false;
    }
    std::string when = stamp;
    if (when.empty())
    {
        const std::time_t now = std::time(nullptr);
        char buffer[32];
        const std::tm* local = std::localtime(&now);
        if (local != nullptr && std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", local) != 0)
            when = buffer;
    }
    std::error_code ec;
    std::set<fs::path> sources, walking;
    bool ok = !when.empty() && when.find_first_of("/\\") == std::string::npos;
    for (const fs::path& source : paths)
    {
        if (!ok)
            break;
        if (source.empty())
            continue;
        const auto status = fs::symlink_status(source, ec);
        if (ec == std::errc::no_such_file_or_directory)
        {
            ec.clear();
            continue;
        }
        if (ec)
        {
            ok = false;
            break;
        }
        if (status.type() == fs::file_type::not_found)
            continue;
        const fs::path real = fs::canonical(source, ec);
        if (ec || real == real.root_path())
        {
            ok = false;
            break;
        }
        sources.insert(real);
    }
    // Copy a shared or nested folder once, before any copies can become part of another source.
    std::vector<fs::path> roots;
    for (const auto& source : sources)
    {
        bool nested = false;
        for (fs::path parent = source.parent_path(); !parent.empty() && parent != parent.parent_path();
            parent = parent.parent_path())
            if (sources.contains(parent))
                nested = true;
        if (!nested)
            roots.push_back(source);
    }
    fs::path writingRoot;
    // Follow links to keep the bytes themselves; a cycle or an unreadable entry refuses the update.
    std::function<bool(const fs::path&, const fs::path&)> copy = [&](const fs::path& source, const fs::path& dest) {
        const auto status = fs::status(source, ec);
        if (ec)
            return false;
        if (fs::is_regular_file(status))
            return fs::copy_file(source, dest, fs::copy_options::none, ec) && !ec;
        if (!fs::is_directory(status))
            return false;
        const fs::path real = fs::canonical(source, ec);
        if (ec)
            return false;
        const fs::path relative = real.lexically_relative(writingRoot);
        if ((!relative.empty() && *relative.begin() != "..") || !walking.insert(real).second ||
            !fs::create_directory(dest, ec) || ec)
            return false;
        const auto entries = ListDirectory(source, ec);
        if (ec)
            return false;
        for (const auto& entry : entries)
            if (!copy(entry.path(), dest / entry.path().filename()))
                return false;
        walking.erase(real);
        return true;
    };
    for (const fs::path& source : roots)
    {
        if (!ok)
            break;
        fs::path destination = source;
        destination += "-before-" + std::string(version) + "-" + when;
        writingRoot = destination;
        if (fs::is_directory(source, ec))
            ok = !ec && copy(source, destination);
        else
            ok = !ec && fs::create_directory(destination, ec) && !ec && copy(source, destination / source.filename());
    }
    if (!ok)
        error = Tr("Couldn't copy saves and figures");
    return ok;
}

// ---- The manager --------------------------------------------------------------------------------------------------

void UpdateManager::Join()
{
    if (m_thread.joinable())
        m_thread.join();
}

void UpdateManager::Dismiss()
{
    if (m_busy)
        return;
    std::lock_guard lock(m_mutex);
    if (m_state.phase == Phase::Failed || m_state.phase == Phase::Done)
        m_state.phase = Phase::Idle;
    m_state.error.clear();
    m_state.note.clear();
}

UpdateManager::State UpdateManager::Snapshot()
{
    std::lock_guard lock(m_mutex);
    return m_state;
}

void UpdateManager::SetPhase(Phase phase, const char* doing)
{
    std::lock_guard lock(m_mutex);
    m_state.phase = phase;
    if (phase == Phase::Copying || phase == Phase::Downloading || phase == Phase::Verifying ||
        phase == Phase::Installing)
        m_state.doing = doing;
    if (phase == Phase::Downloading)
        m_state.progress = -1;
}

void UpdateManager::Fail(const std::string& message)
{
    std::lock_guard lock(m_mutex);
    m_state.phase = Phase::Failed;
    m_state.error = message;
}

void UpdateManager::Check(const Settings& settings)
{
    if (m_busy)
        return;
    Join();
    m_busy = true;
    m_cancel = false;
    m_settings = settings;
    {
        std::lock_guard lock(m_mutex);
        m_state.phase = Phase::Checking;
        m_state.checkError.clear();
        m_state.error.clear();
    }
    m_thread = std::thread([this] {
        fs::path temp = LauncherDataFolder() / "update"; // the player's own folder, not a shared temporary one
        // Off: the latest final release. "Receive betas": the newest of the recent releases, test builds included.
        auto fetch = [&](const std::string& repo, ReleaseInfo& release, std::string& error) {
            fs::path file = temp / (m_settings.betas ? "releases.json" : "latest.json");
            HttpResult result =
                HttpDownload(m_settings.betas ? ReleaseListUrl(repo) : LatestReleaseUrl(repo), file, {}, &m_cancel);
            if (!result.ok)
            {
                error = result.error;
                return false;
            }
            if (m_settings.betas)
            {
                std::vector<ReleaseInfo> releases;
                if (!ParseReleaseList(ReadText(file), releases, &error))
                    return false;
                const ReleaseInfo* newest = NewestRelease(releases, true);
                if (newest == nullptr)
                {
                    error = Tr("The answer has no release in it");
                    return false;
                }
                release = *newest;
            }
            else if (!ParseRelease(ReadText(file), release, &error))
                return false;
            release.repo = repo;
            return true;
        };
        ReleaseInfo launcher, kit;
        std::vector<GameUpdate> games;
        std::string error, kitError;
        bool launcherOk = fetch(m_settings.repo, launcher, error);
        bool kitOk = false;
        if (!m_settings.kitRepo.empty())
        {
            // The kit has its own releases: the same file name would be overwritten by the first fetch, so each is read at once.
            kitOk = fetch(m_settings.kitRepo, kit, kitError);
            // The games' versions: one hidden line of the release's notes; none: no game updates.
            if (kitOk)
                ParseGamesLine(kit.notes, kit.tag, games);
        }
        std::error_code fsError;
        fs::remove_all(temp, fsError);
        {
            std::lock_guard lock(m_mutex);
            m_state.phase = Phase::Idle;
            m_state.checked = launcherOk;
            m_state.checkError = launcherOk ? std::string() : error;
            m_state.launcherNewer = launcherOk && OfferLauncherRelease(launcher, LauncherVersion(), m_settings.betas);
#if defined(__ANDROID__)
            // A release without the APK (a desktop-only one) is not offered: Android has no release page to fall back to.
            m_state.launcherNewer = m_state.launcherNewer && FindAsset(launcher, LauncherAssetName()) != nullptr;
#endif
            m_state.downgrade = m_state.launcherNewer && IsNewer(LauncherVersion(), launcher.tag);
            if (launcherOk)
                m_state.launcher = launcher;
            m_state.games = std::move(games);
            if (kitOk)
                m_state.kit = kit;
        }
        m_busy = false;
    });
}

void UpdateManager::UpdateLauncher()
{
    if (m_busy)
        return;
    Join();
    m_busy = true;
    m_cancel = false;
    m_thread = std::thread([this] {
        ReleaseInfo release;
        bool downgrade = false;
        {
            std::lock_guard lock(m_mutex);
            release = m_state.launcher;
            downgrade = m_state.downgrade;
            m_state.error.clear();
            m_state.note.clear();
        }
        fs::path self = LauncherSelf();
#if defined(__APPLE__)
        const bool inPlace = !self.empty();
#else
        // A folder the player can't write to (Program Files, /opt): the download could not even land there.
        const bool inPlace = !self.empty() && Writable(self.parent_path());
#endif
        auto copyData = [&] {
            if (!downgrade)
                return true;
            SetPhase(Phase::Copying, "launcher");
            std::string error;
            const std::string version = release.tag.starts_with("v") ? release.tag.substr(1) : release.tag;
            if (!CopyDowngradeData(DowngradeDataPaths(), version, error))
            {
                Fail(error);
                return false;
            }
            return true;
        };
        // Replaced in place, the data is copied once the download is checked: a failed one leaves no copy behind.
        if (!inPlace && !copyData())
        {
            m_busy = false;
            return;
        }
        auto prepareKits = [&] {
            std::string error;
            if (downgrade && !PruneDownloadedKits(DownloadedKitsFolder(), release.tag, error))
            {
                Fail(error);
                return false;
            }
            return true;
        };
        const std::string assetName = LauncherAssetName();
        auto progress = [&](uint64_t bytes) {
            const ReleaseAsset* asset = FindAsset(release, assetName);
            std::lock_guard lock(m_mutex);
            m_state.progress = asset != nullptr && asset->size > 0
                                   ? std::min(1.0f, float(double(bytes) / double(asset->size)))
                                   : -1.0f;
        };
        std::error_code fsError;
        SetPhase(Phase::Downloading, "launcher");
#if defined(__APPLE__)
        if (!inPlace)
        {
            // The app can't be replaced where it is: the disk image, opened for the player to drag from.
            std::string error;
            fs::path folder = LauncherDataFolder() / "update";
            fs::path dmg = DownloadVerified(release, "ArkeyanLauncher-macOS.dmg", folder, progress, &m_cancel, error);
            if (dmg.empty())
                Fail(error);
            else if (prepareKits())
            {
                SDL_OpenURL(("file://" + ToUtf8(dmg)).c_str());
                std::lock_guard lock(m_mutex);
                m_state.phase = Phase::Done;
                m_state.note = Tr("Drag Arkeyan Launcher to Applications, replacing the old one.");
            }
            m_busy = false;
            return;
        }
#elif defined(__ANDROID__)
        // One APK: Android replaces the app after the player's tap, which ends this process.
        {
            std::string error;
            fs::path apk =
                DownloadVerified(release, assetName, LauncherDataFolder() / "update", progress, &m_cancel, error);
            if (apk.empty())
                Fail(error);
            else if (copyData() && prepareKits())
            {
                SetPhase(Phase::Installing, "launcher");
                const int session = androidapp::CreateInstallSession();
                androidapp::Install status = androidapp::Install::Failed;
                if (session >= 0 && androidapp::BeginInstall(session, ToUtf8(apk)))
                    while ((status = androidapp::InstallStatus(session, error)) == androidapp::Install::Waiting)
                        SDL_Delay(100);
                else if (session >= 0)
                    androidapp::InstallStatus(session, error); // why it didn't start
                if (session >= 0)
                {
                    if (status == androidapp::Install::Interrupted)
                        androidapp::AbandonInstall(session);
                    androidapp::ForgetInstall(session);
                }
                if (status == androidapp::Install::Installed) // the install normally ends this process first
                {
                    std::lock_guard lock(m_mutex);
                    m_state.phase = Phase::Done;
                    m_state.launcherNewer = false;
                }
                else
                    Fail(status == androidapp::Install::Failed ? Tf("Android didn't install the update: {}", error)
                                                               : Tr("Android didn't install the update"));
            }
            m_busy = false;
            return;
        }
#else
        if (!inPlace)
        {
            if (!prepareKits())
            {
                m_busy = false;
                return;
            }
            SDL_OpenURL(release.pageUrl.c_str());
            std::lock_guard lock(m_mutex);
            m_state.phase = Phase::Done;
            m_state.note = Tr("Can't update here: the release page was opened.");
            m_busy = false;
            return;
        }
#endif
        fs::path folder = self.parent_path() / ".skylauncher-update";
        std::string error;
        fs::path file = DownloadVerified(release, assetName, folder, progress, &m_cancel, error);
        if (file.empty())
        {
            fs::remove_all(folder, fsError);
            Fail(error);
            m_busy = false;
            return;
        }
        SetPhase(Phase::Installing, "launcher");
        fs::path fresh = file;
#if defined(__APPLE__)
        fs::remove_all(folder / "app", fsError); // an earlier try's bundle: never mixed with this one
        if (!ExtractZip(file, folder / "app", error))
        {
            fs::remove_all(folder, fsError);
            Fail(error);
            m_busy = false;
            return;
        }
        // The new bundle, whatever its name: it is put where the running one is and takes its name.
        fresh.clear();
        for (const auto& entry : ListDirectory(folder / "app", fsError))
            if (entry.path().extension() == ".app" && fs::is_directory(entry.path(), fsError))
            {
                fresh = entry.path();
                break;
            }
        if (fresh.empty())
        {
            fs::remove_all(folder, fsError);
            Fail(Tr("The download holds no launcher app"));
            m_busy = false;
            return;
        }
#elif !defined(_WIN32)
        fs::permissions(fresh, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
            fs::perm_options::add, fsError);
#endif
        if (!copyData() || !prepareKits())
        {
            fs::remove_all(folder, fsError);
            m_busy = false;
            return;
        }
        SetPhase(Phase::Installing, "launcher");
        bool ok = ReplaceInPlace(self, fresh, error);
        if (ok)
        {
            std::lock_guard lock(m_mutex);
            m_state.phase = Phase::Done;
            m_state.restartNeeded = true;
            m_state.launcherNewer = false;
        }
        else
        {
            fs::remove_all(folder, fsError);
            Fail(error);
        }
        m_busy = false;
    });
}
