#include "launcher/shader_prepare.h"
#include "launcher/game_install.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace
{
    constexpr std::string_view InstallPrefix = "install.";
}

std::string SystemBuild()
{
#if defined(__APPLE__)
    char build[64] = {};
    size_t size = sizeof(build) - 1;
    if (sysctlbyname("kern.osversion", build, &size, nullptr, 0) == 0)
        return build;
#endif
    return {};
}

std::vector<std::string> GamesToPrepare(const LauncherConfig& config, const std::string& systemBuild)
{
    std::vector<std::string> runtimes;
    if (systemBuild.empty())
        return runtimes;
    for (const auto& [section, values] : config)
    {
        const auto macos = values.find("macos");
        if (!section.starts_with(InstallPrefix) || macos == values.end() || macos->second == systemBuild)
            continue;
        if (std::string runtime = FindInstalledGame(config, section.substr(InstallPrefix.size())).runtime;
            !runtime.empty())
            runtimes.push_back(std::move(runtime));
    }
    return runtimes;
}

void RecordPrepared(LauncherConfig& config, const std::string& runtime, const std::string& systemBuild)
{
    for (auto& [section, values] : config)
        if (section.starts_with(InstallPrefix) && values.contains("macos") &&
            FindInstalledGame(config, section.substr(InstallPrefix.size())).runtime == runtime)
            values["macos"] = systemBuild;
}

int PreparedPercent(std::string_view output)
{
    const size_t end = output.rfind('\n');
    if (end == std::string_view::npos)
        return 0;
    const std::string whole(output.substr(0, end));
    const size_t at = whole.rfind("Progress ");
    unsigned long long done = 0, total = 0;
    if (at == std::string::npos || sscanf(whole.c_str() + at, "Progress %llu %llu", &done, &total) != 2 || total == 0)
        return 0;
    return int(std::min(done, total) * 100 / total);
}

void ShaderPreparation::Add(const std::vector<std::string>& runtimes)
{
    for (const std::string& runtime : runtimes)
        if (!Pending(runtime))
            m_waiting.push_back(runtime);
}

bool ShaderPreparation::Pending(const std::string& runtime) const
{
    return std::find(m_waiting.begin(), m_waiting.end(), runtime) != m_waiting.end();
}

int ShaderPreparation::Percent(const std::string& runtime) const
{
    return m_process != nullptr && m_waiting.front() == runtime ? PreparedPercent(m_output) : 0;
}

void ShaderPreparation::First(const std::string& runtime)
{
    const auto found = std::find(m_waiting.begin(), m_waiting.end(), runtime);
    if (found == m_waiting.end() || found == m_waiting.begin())
        return;
    Stop();
    m_waiting.erase(found);
    m_waiting.push_front(runtime);
}

void ShaderPreparation::Stop()
{
    if (m_process == nullptr)
        return;
    SDL_KillProcess(m_process, true);
    SDL_WaitProcess(m_process, true, nullptr);
    SDL_DestroyProcess(m_process);
    m_process = nullptr;
}

std::optional<std::string> ShaderPreparation::Poll(bool hold, uint64_t nowMs)
{
    if (hold)
        Stop();
    if (hold || m_waiting.empty())
        return std::nullopt;
    if (m_process == nullptr)
    {
        m_output.clear();
        m_heardMs = nowMs;
        const char* argv[] = { m_waiting.front().c_str(), "--prepare-shaders", nullptr };
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
        m_process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (m_process != nullptr)
            return std::nullopt;
        SDL_Log("shaders: cannot start %s: %s", m_waiting.front().c_str(), SDL_GetError());
    }
    else
    {
        char buffer[1024];
        SDL_IOStream* output = SDL_GetProcessOutput(m_process);
        while (const size_t size = output != nullptr ? SDL_ReadIO(output, buffer, sizeof(buffer)) : 0)
        {
            m_output.append(buffer, size);
            m_heardMs = nowMs;
        }
        int exitCode = 0;
        if (!SDL_WaitProcess(m_process, false, &exitCode))
        {
            if (nowMs - m_heardMs < StallMs)
                return std::nullopt;
            exitCode = -1;
        }
        SDL_Log("shaders: %s ended (%d)", m_waiting.front().c_str(), exitCode);
        Stop();
    }
    std::string ended = std::move(m_waiting.front());
    m_waiting.pop_front();
    return ended;
}
