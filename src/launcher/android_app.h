#pragma once

// Android (docs/android.md): what the launcher needs from the system there. PathFromDocumentUri is built everywhere for its
// test; the rest only on Android.
#include <cstdint>
#include <string>
#include <string_view>

namespace androidapp
{
    // The file a document picker's content:// URI names, for the providers that map to a path the launcher may read with
    // all files access (the device's storage, an SD card, a download's "raw:" id), or a file:// URI or a path. Empty for any
    // other provider (Recent's media ids, cloud apps): the builder needs a path.
    std::string PathFromDocumentUri(std::string_view uri);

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
#endif
}
