#pragma once

// Android (docs/android.md): what the launcher needs from the system there. What is above the #if is built everywhere;
// the rest only on Android.
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace androidapp
{
    // The file a document picker's content:// URI names, for the providers that map to a path the launcher may read with
    // all files access (the device's storage, an SD card, a download's "raw:" id), or a file:// URI or a path. Empty for any
    // other provider (Recent's media ids, cloud apps): the builder needs a path.
    std::string PathFromDocumentUri(std::string_view uri);
    // The other way: the external storage provider's document ID of a path ("primary:Arkeyan/logs", "<volume>:<path>"
    // on an SD card); empty outside the shared storage (the app's own storage), which no other app may open.
    std::string DocumentIdFromPath(std::string_view path);

    // A game the launcher installs and starts: Arkeyan-Builder's @run-game request (its movies/run.txt: "apk",
    // "package", "argument", "environment NAME=value" and "exit_file" lines), or PLAY's.
    struct GameStart
    {
        std::string apk, package;
        std::vector<std::string> arguments, environment;
        std::string exitFile; // the game creates it when it ends
    };
    // Empty package when the text lacks the APK, the package or the exit file.
    GameStart ParseGameStart(std::string_view text);

    // An SD card or a USB drive the games can go to (the Games folder).
    struct Volume
    {
        std::string path, name;
    };
    // "<path>\t<name>" lines, as LauncherActivity.volumes gives them.
    std::vector<Volume> ParseVolumes(std::string_view text);
    // Those plugged in now that can be written to. Empty off Android, unless ARKEYAN_LAUNCHER_TEST_VOLUMES holds such lines.
    std::vector<Volume> Volumes();
    // The games folder is picked from Volumes() instead of in a folder dialog, which SDL doesn't have on Android.
    bool PicksVolumes();

    // Whether the GPU samples BC textures (the games' DXT), by the rule the games use: some phones' Mali GPUs do not, and
    // the games then ignore HD textures. Asked once; true off Android and when the GPU cannot be asked.
    // ARKEYAN_LAUNCHER_TEST_NO_BC=1: false, on any system.
    bool GpuReadsBcTextures();

#if defined(__ANDROID__)
    // The folder the APK's lib*.so files were extracted to, the only place code may run from: ARKEYAN_ANDROID_LIBS, which
    // the launcher's activity sets.
    std::string NativeLibraryFolder();
    // The key that signs the games' APKs (Arkeyan-Builder's --apk-key; made by it the first time), in the app's private
    // storage: a game APK can be updated only with the same key.
    std::string ApkKeyFile();
    // The [android] lines of the launcher log: model, Android version, SoC, memory.
    void LogDevice();
    // /proc/meminfo's MemAvailable, in KB; 0 when unknown.
    uint64_t AvailableMemoryKb();
    // Starts `arguments` (null-terminated, the first a path) with `environment` (null-terminated; null: this process's) in
    // a process group of its own, its output and errors into a pipe whose non-blocking read end goes to *output. Its pid;
    // 0 on failure, errno saying why. SDL has no processes on Android.
    uint32_t Spawn(const char* const* arguments, char* const* environment, int* output);

    // The versionCode of the installed package, or of an APK file; -1 when not installed or unreadable.
    int64_t InstalledVersion(const std::string& package);
    int64_t ApkVersion(const std::string& apk);
    // Creates the session separately so a finished build can record its ID before committing the APK.
    enum class Install
    {
        Waiting,
        Installed,
        Refused,
        Failed,
        Interrupted
    };
    int CreateInstallSession();
    bool BeginInstall(int session, const std::string& apk);
    Install InstallStatus(int session, std::string& message);
    void ForgetInstall(int session);
    void AbandonInstall(int session);
    // Downloads `url` into `file` with Android's HTTPS client (there is no curl), polling `tick` every 40 ms; false stops
    // it ("cancelled"). Why it failed in `error`.
    bool HttpGet(const std::string& url, const std::string& file, const std::string& agent, std::string& error,
        const std::function<bool()>& tick);
    // Android's prompt to remove the game's app; false when it couldn't be shown.
    bool UninstallGame(const std::string& package);
    // The system Files app on a folder of the shared storage; false for the app's own storage or when nothing opened.
    bool OpenFolder(const std::string& path);
    // Starts the installed game's StartActivity with the request's extras; a game that runs is brought back instead.
    bool StartGame(const GameStart& start);
#endif
}
