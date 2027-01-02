#include "launcher/android_app.h"
#include "launcher/env.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>

#if defined(__ANDROID__)
#include <atomic>
#include <cerrno>
#include <thread>
#include <jni.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/system_properties.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
extern char** environ;
#endif

namespace androidapp
{
    namespace
    {
        std::string PercentDecoded(std::string_view text)
        {
            auto hex = [](char c) {
                return std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : (std::tolower(c) - 'a' + 10);
            };
            std::string out;
            for (size_t i = 0; i < text.size(); ++i)
                if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1])) &&
                    std::isxdigit(static_cast<unsigned char>(text[i + 2])))
                {
                    out += char(hex(text[i + 1]) * 16 + hex(text[i + 2]));
                    i += 2;
                }
                else
                    out += text[i];
            return out;
        }

#if defined(__ANDROID__)
        bool AskGpuForBcTextures()
        {
            SDL_SharedObject* library = SDL_LoadObject("libvulkan.so");
            if (library == nullptr)
                return true;
            const auto create = reinterpret_cast<PFN_vkCreateInstance>(SDL_LoadFunction(library, "vkCreateInstance"));
            const auto destroy =
                reinterpret_cast<PFN_vkDestroyInstance>(SDL_LoadFunction(library, "vkDestroyInstance"));
            const auto devices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
                SDL_LoadFunction(library, "vkEnumeratePhysicalDevices"));
            const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties>(
                SDL_LoadFunction(library, "vkGetPhysicalDeviceFormatProperties"));
            bool reads = true;
            VkInstanceCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
            VkInstance instance = VK_NULL_HANDLE;
            if (create != nullptr && destroy != nullptr && devices != nullptr && properties != nullptr &&
                create(&info, nullptr, &instance) == VK_SUCCESS)
            {
                uint32_t count = 1;
                VkPhysicalDevice device = VK_NULL_HANDLE;
                if (devices(instance, &count, &device) >= VK_SUCCESS && count == 1) // VK_INCOMPLETE: there are more
                    for (VkFormat format : { VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC2_UNORM_BLOCK,
                             VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC4_UNORM_BLOCK, VK_FORMAT_BC5_UNORM_BLOCK })
                    {
                        VkFormatProperties found{};
                        properties(device, format, &found);
                        reads &= (found.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
                    }
                destroy(instance, nullptr);
            }
            SDL_UnloadObject(library);
            return reads;
        }
#endif
    }

    bool GpuReadsBcTextures()
    {
        if (LauncherEnv("ARKEYAN_LAUNCHER_TEST_NO_BC") != nullptr)
            return false;
#if defined(__ANDROID__)
        static const bool reads = AskGpuForBcTextures();
        return reads;
#else
        return true;
#endif
    }

    std::string PathFromDocumentUri(std::string_view uri)
    {
        if (uri.starts_with("/"))
            return std::string(uri);
        if (uri.starts_with("file://"))
            return PercentDecoded(uri.substr(7));
        constexpr std::string_view storage = "content://com.android.externalstorage.documents/",
                                   downloads = "content://com.android.providers.downloads.documents/";
        const bool isStorage = uri.starts_with(storage);
        if (!isStorage && !uri.starts_with(downloads))
            return {};
        // A tree's document URI (.../tree/<id>/document/<id>) names the file in its last part.
        const size_t document = uri.rfind("/document/");
        if (document == std::string_view::npos)
            return {};
        const std::string id = PercentDecoded(uri.substr(document + 10));
        if (!isStorage) // a download: "raw:<path>" maps, a numeric or "msf:" id does not
            return id.starts_with("raw:/") ? id.substr(4) : std::string();
        // "<volume>:<path in it>": "primary" is the device's own storage, another volume (an SD card) is /storage/<volume>.
        const size_t colon = id.find(':');
        if (colon == std::string::npos || colon == 0 || id.find('/') < colon)
            return {};
        const std::string volume = id.substr(0, colon), inside = id.substr(colon + 1);
        return (volume == "primary" ? std::string("/storage/emulated/0") : "/storage/" + volume) +
               (inside.empty() ? "" : "/" + inside);
    }

    std::string DocumentIdFromPath(std::string_view path)
    {
        while (path.size() > 1 && path.ends_with('/'))
            path.remove_suffix(1);
        for (std::string_view root : { "/storage/emulated/0", "/sdcard" })
            if (path.starts_with(root) && (path.size() == root.size() || path[root.size()] == '/'))
                return "primary:" + std::string(path.substr(std::min(path.size(), root.size() + 1)));
        constexpr std::string_view storage = "/storage/";
        if (!path.starts_with(storage))
            return {};
        path.remove_prefix(storage.size());
        const size_t slash = path.find('/');
        const std::string_view volume = path.substr(0, slash);
        if (volume.empty() || volume == "emulated" || volume == "self")
            return {};
        return std::string(volume) + ":" + std::string(slash == std::string_view::npos ? "" : path.substr(slash + 1));
    }

    std::vector<Volume> ParseVolumes(std::string_view text)
    {
        std::vector<Volume> volumes;
        while (!text.empty())
        {
            const size_t end = text.find('\n');
            const std::string_view line = text.substr(0, end);
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            const size_t tab = line.find('\t');
            if (tab == std::string_view::npos || !line.starts_with('/'))
                continue;
            const std::string_view path = line.substr(0, tab), name = line.substr(tab + 1);
            volumes.push_back(
                { std::string(path), std::string(name.empty() ? path.substr(path.rfind('/') + 1) : name) });
        }
        return volumes;
    }

    bool PicksVolumes()
    {
#if defined(__ANDROID__)
        return true;
#else
        return LauncherEnv("ARKEYAN_LAUNCHER_TEST_VOLUMES") != nullptr;
#endif
    }

    GameStart ParseGameStart(std::string_view text)
    {
        GameStart start;
        while (!text.empty())
        {
            const size_t end = text.find('\n');
            std::string_view line = text.substr(0, end);
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            if (line.ends_with('\r'))
                line.remove_suffix(1);
            const size_t space = line.find(' ');
            if (space == std::string_view::npos)
                continue;
            const std::string_view key = line.substr(0, space);
            std::string value(line.substr(space + 1));
            if (key == "apk")
                start.apk = std::move(value);
            else if (key == "package")
                start.package = std::move(value);
            else if (key == "argument")
                start.arguments.push_back(std::move(value));
            else if (key == "environment")
                start.environment.push_back(std::move(value));
            else if (key == "exit_file")
                start.exitFile = std::move(value);
        }
        if (start.apk.empty() || start.exitFile.empty())
            start.package.clear();
        return start;
    }

#if defined(__ANDROID__)
    namespace
    {
        // The launcher's activity (LauncherActivity's methods), from any thread: SDL attaches it to Java.
        struct Activity
        {
            JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
            jobject object = static_cast<jobject>(SDL_GetAndroidActivity());
            jclass type = env != nullptr && object != nullptr ? env->GetObjectClass(object) : nullptr;
            ~Activity()
            {
                if (env == nullptr)
                    return;
                if (env->ExceptionCheck())
                    env->ExceptionClear();
                if (type != nullptr)
                    env->DeleteLocalRef(type);
                if (object != nullptr)
                    env->DeleteLocalRef(object);
            }
            jmethodID Method(const char* name, const char* signature) const
            {
                return type != nullptr ? env->GetMethodID(type, name, signature) : nullptr;
            }
            jstring String(const std::string& text) const { return env->NewStringUTF(text.c_str()); }
            jobjectArray Strings(const std::vector<std::string>& texts) const
            {
                jclass string = env->FindClass("java/lang/String");
                jobjectArray array = env->NewObjectArray(jsize(texts.size()), string, nullptr);
                for (size_t i = 0; i < texts.size(); ++i)
                {
                    jstring item = String(texts[i]);
                    env->SetObjectArrayElement(array, jsize(i), item);
                    env->DeleteLocalRef(item);
                }
                env->DeleteLocalRef(string);
                return array;
            }
        };

        int64_t Version(const char* method, const std::string& name)
        {
            Activity activity;
            jmethodID id = activity.Method(method, "(Ljava/lang/String;)J");
            if (id == nullptr)
                return -1;
            jstring text = activity.String(name);
            const int64_t version = activity.env->CallLongMethod(activity.object, id, text);
            activity.env->DeleteLocalRef(text);
            return activity.env->ExceptionCheck() ? -1 : version;
        }
    }

    std::vector<Volume> Volumes()
    {
        Activity activity;
        jmethodID id = activity.Method("volumes", "()Ljava/lang/String;");
        if (id == nullptr)
            return {};
        auto text = static_cast<jstring>(activity.env->CallObjectMethod(activity.object, id));
        if (text == nullptr || activity.env->ExceptionCheck())
            return {};
        std::vector<Volume> volumes;
        if (const char* chars = activity.env->GetStringUTFChars(text, nullptr); chars != nullptr)
        {
            volumes = ParseVolumes(chars);
            activity.env->ReleaseStringUTFChars(text, chars);
        }
        activity.env->DeleteLocalRef(text);
        return volumes;
    }

    int64_t InstalledVersion(const std::string& package) { return Version("installedVersion", package); }

    int64_t ApkVersion(const std::string& apk) { return Version("apkVersion", apk); }

    int CreateInstallSession()
    {
        Activity activity;
        jmethodID id = activity.Method("createInstallSession", "()I");
        return id != nullptr ? activity.env->CallIntMethod(activity.object, id) : -1;
    }

    bool BeginInstall(int session, const std::string& apk)
    {
        Activity activity;
        jmethodID id = activity.Method("installApk", "(ILjava/lang/String;)Z");
        if (id == nullptr)
            return false;
        jstring text = activity.String(apk);
        const bool started = activity.env->CallBooleanMethod(activity.object, id, session, text);
        activity.env->DeleteLocalRef(text);
        return started && !activity.env->ExceptionCheck();
    }

    Install InstallStatus(int session, std::string& message)
    {
        Activity activity;
        if (activity.object == nullptr)
            return Install::Waiting;
        jmethodID status = activity.Method("installStatus", "(I)I");
        if (status == nullptr)
            return Install::Interrupted;
        const int value = activity.env->CallIntMethod(activity.object, status, session);
        if (activity.env->ExceptionCheck())
            return Install::Interrupted;
        if (value == 3)
        {
            jmethodID text = activity.Method("installMessage", "(I)Ljava/lang/String;");
            if (text != nullptr)
                if (auto string = static_cast<jstring>(activity.env->CallObjectMethod(activity.object, text, session));
                    string != nullptr)
                {
                    if (const char* chars = activity.env->GetStringUTFChars(string, nullptr); chars != nullptr)
                    {
                        message = chars;
                        activity.env->ReleaseStringUTFChars(string, chars);
                    }
                    activity.env->DeleteLocalRef(string);
                }
        }
        // InstallResult's values.
        switch (value)
        {
        case 0: return Install::Waiting;
        case 1: return Install::Installed;
        case 2: return Install::Refused;
        case 3: return Install::Failed;
        default: return Install::Interrupted;
        }
    }

    void ForgetInstall(int session)
    {
        Activity activity;
        if (jmethodID id = activity.Method("forgetInstall", "(I)V"); id != nullptr)
            activity.env->CallVoidMethod(activity.object, id, session);
    }

    void AbandonInstall(int session)
    {
        Activity activity;
        if (jmethodID id = activity.Method("abandonInstall", "(I)V"); id != nullptr)
            activity.env->CallVoidMethod(activity.object, id, session);
    }

    bool UninstallGame(const std::string& package)
    {
        Activity activity;
        jmethodID id = activity.Method("uninstallGame", "(Ljava/lang/String;)Z");
        if (id == nullptr)
            return false;
        jstring text = activity.String(package);
        const bool shown = activity.env->CallBooleanMethod(activity.object, id, text);
        activity.env->DeleteLocalRef(text);
        return shown && !activity.env->ExceptionCheck();
    }

    bool OpenFolder(const std::string& path)
    {
        const std::string document = DocumentIdFromPath(path);
        if (document.empty())
            return false;
        Activity activity;
        jmethodID id = activity.Method("openFolder", "(Ljava/lang/String;)Z");
        if (id == nullptr)
            return false;
        jstring text = activity.String(document);
        const bool shown = activity.env->CallBooleanMethod(activity.object, id, text);
        activity.env->DeleteLocalRef(text);
        return shown && !activity.env->ExceptionCheck();
    }

    bool StartGame(const GameStart& start)
    {
        Activity activity;
        jmethodID id = activity.Method(
            "startGame", "(Ljava/lang/String;[Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Z");
        if (id == nullptr)
            return false;
        jstring package = activity.String(start.package), exitFile = activity.String(start.exitFile);
        jobjectArray arguments = activity.Strings(start.arguments), environment = activity.Strings(start.environment);
        const bool started =
            activity.env->CallBooleanMethod(activity.object, id, package, arguments, environment, exitFile);
        for (jobject local : { jobject(package), jobject(exitFile), jobject(arguments), jobject(environment) })
            activity.env->DeleteLocalRef(local);
        return started && !activity.env->ExceptionCheck();
    }

    bool HttpGet(const std::string& url, const std::string& file, const std::string& agent, std::string& error,
        const std::function<bool()>& tick)
    {
        std::atomic<bool> done = false;
        std::string answer = "no answer";
        // The call blocks: it runs on a thread of its own (SDL attaches it to Java) while this one polls `tick`.
        std::thread worker([&] {
            Activity activity;
            jmethodID id = activity.Method(
                "httpGet", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
            if (id != nullptr)
            {
                jstring a = activity.String(url), b = activity.String(file), c = activity.String(agent);
                if (auto text = static_cast<jstring>(activity.env->CallObjectMethod(activity.object, id, a, b, c));
                    text != nullptr && !activity.env->ExceptionCheck())
                {
                    const char* chars = activity.env->GetStringUTFChars(text, nullptr);
                    answer = chars != nullptr ? chars : "";
                    activity.env->ReleaseStringUTFChars(text, chars);
                    activity.env->DeleteLocalRef(text);
                }
                for (jobject local : { jobject(a), jobject(b), jobject(c) })
                    activity.env->DeleteLocalRef(local);
            }
            done = true;
        });
        bool cancelled = false;
        while (!done)
        {
            if (!cancelled && !tick())
            {
                cancelled = true;
                Activity activity;
                if (jmethodID id = activity.Method("cancelHttpGet", "(Ljava/lang/String;)V"); id != nullptr)
                {
                    jstring text = activity.String(file);
                    activity.env->CallVoidMethod(activity.object, id, text);
                    activity.env->DeleteLocalRef(text);
                }
            }
            SDL_Delay(40);
        }
        worker.join();
        error = cancelled ? "cancelled" : answer;
        return !cancelled && answer.empty();
    }

    std::string NativeLibraryFolder()
    {
        const char* folder = std::getenv("ARKEYAN_ANDROID_LIBS");
        return folder != nullptr ? folder : "";
    }

    std::string ApkKeyFile()
    {
        const char* storage = SDL_GetAndroidInternalStoragePath();
        return storage != nullptr ? std::string(storage) + "/keys/apk.key" : std::string();
    }

    uint64_t AvailableMemoryKb()
    {
        std::ifstream file("/proc/meminfo");
        for (std::string line; std::getline(file, line);)
            if (line.starts_with("MemAvailable:"))
                return std::strtoull(line.c_str() + 13, nullptr, 10);
        return 0;
    }

    uint32_t Spawn(const char* const* arguments, char* const* environment, int* output)
    {
        int pipes[2];
        if (pipe2(pipes, O_CLOEXEC) != 0)
            return 0;
        posix_spawn_file_actions_t actions;
        posix_spawnattr_t attributes;
        posix_spawn_file_actions_init(&actions);
        posix_spawnattr_init(&attributes);
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, pipes[1], STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&actions, pipes[1], STDERR_FILENO);
        // Its own group, so that a cancel reaches the compilers it starts (kill of -pid).
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attributes, 0);
        pid_t pid = 0;
        const int result = posix_spawn(&pid, arguments[0], &actions, &attributes, const_cast<char* const*>(arguments),
            environment != nullptr ? environment : environ);
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attributes);
        close(pipes[1]);
        if (result != 0)
        {
            close(pipes[0]);
            errno = result;
            return 0;
        }
        fcntl(pipes[0], F_SETFL, fcntl(pipes[0], F_GETFL) | O_NONBLOCK);
        *output = pipes[0];
        return uint32_t(pid);
    }

    void LogDevice()
    {
        auto property = [](const char* name) {
            char value[PROP_VALUE_MAX] = {};
            __system_property_get(name, value);
            return std::string(value);
        };
        SDL_Log("[android] device: %s %s, Android %s (API %d)", property("ro.product.manufacturer").c_str(),
            property("ro.product.model").c_str(), property("ro.build.version.release").c_str(),
            SDL_GetAndroidSDKVersion());
        std::string soc = property("ro.soc.manufacturer") + " " + property("ro.soc.model");
        if (soc == " ")
            soc = property("ro.board.platform");
        SDL_Log("[android] SoC: %s, %d cores, %d MB memory, %llu MB available", soc.c_str(),
            SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM(), (unsigned long long)(AvailableMemoryKb() / 1024));
        SDL_Log("[android] GPU: BC textures %s", GpuReadsBcTextures() ? "yes" : "no (HD textures not offered)");
    }
#else
    std::vector<Volume> Volumes()
    {
        const char* test = LauncherEnv("ARKEYAN_LAUNCHER_TEST_VOLUMES");
        return ParseVolumes(test != nullptr ? test : "");
    }
#endif
}

#if defined(__ANDROID__)
// LauncherActivity.onNewIntent, on Java's own thread: SDL's copy of the environment has a lock of its own.
extern "C" JNIEXPORT void JNICALL Java_org_arkeyan_launcher_LauncherActivity_nativeSetVariable(
    JNIEnv* env, jclass, jstring name, jstring value)
{
    const char* key = env->GetStringUTFChars(name, nullptr);
    const char* text = value != nullptr ? env->GetStringUTFChars(value, nullptr) : nullptr;
    if (text != nullptr)
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), key, text, true);
    else
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), key);
    if (text != nullptr)
        env->ReleaseStringUTFChars(value, text);
    env->ReleaseStringUTFChars(name, key);
}
#endif
