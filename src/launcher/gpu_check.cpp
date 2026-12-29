#include "launcher/gpu_check.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <vulkan/vulkan_core.h> // SDL's copy; vulkan-1.dll itself is loaded only if it is there
#endif

namespace gpucheck
{
    Result Parse(std::string_view output)
    {
        Result result;
        while (!output.empty())
        {
            const size_t end = output.find('\n');
            std::string_view line = output.substr(0, end);
            output.remove_prefix(end == std::string_view::npos ? output.size() : end + 1);
            if (line.ends_with('\r'))
                line.remove_suffix(1);
            if (line == "gpu none")
                result.runs = false;
            else if (line.starts_with("card ") &&
                     std::find(result.cards.begin(), result.cards.end(), line.substr(5)) == result.cards.end())
                result.cards.emplace_back(line.substr(5));
        }
        return result;
    }

#if defined(_WIN32)
    namespace
    {
        template <class Function>
        Function Load(const wchar_t* library, const char* name)
        {
            const HMODULE module = LoadLibraryExW(library, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            return module == nullptr
                       ? nullptr
                       : reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name)));
        }

        // What the games ask of Direct3D 12: a hardware adapter, feature level 11_0, ID3D12Device8, shader model 6.0.
        // Prints every hardware adapter's name.
        bool Direct3D12()
        {
            const auto createFactory = Load<decltype(&CreateDXGIFactory2)>(L"dxgi.dll", "CreateDXGIFactory2");
            const auto createDevice = Load<PFN_D3D12_CREATE_DEVICE>(L"d3d12.dll", "D3D12CreateDevice");
            IDXGIFactory1* factory = nullptr;
            if (createFactory == nullptr || FAILED(createFactory(0, IID_PPV_ARGS(&factory))))
                return false;
            bool runs = false;
            IDXGIAdapter1* adapter = nullptr;
            for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, &adapter)); i++)
            {
                DXGI_ADAPTER_DESC1 desc = {};
                // 1414:008C, Microsoft Basic Render Driver: Windows lists it without the software flag too, for a display with
                // no driver.
                if (FAILED(adapter->GetDesc1(&desc)) ||
                    (desc.Flags & (DXGI_ADAPTER_FLAG_REMOTE | DXGI_ADAPTER_FLAG_SOFTWARE)) != 0 ||
                    (desc.VendorId == 0x1414 && desc.DeviceId == 0x8C))
                    continue;
                char name[512] = {};
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
                printf("card %s\n", name);
                ID3D12Device8* device = nullptr;
                if (createDevice == nullptr ||
                    FAILED(createDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
                    continue;
                D3D12_FEATURE_DATA_SHADER_MODEL model = { D3D_SHADER_MODEL_6_0 };
                runs = runs ||
                       (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) &&
                           model.HighestShaderModel >= D3D_SHADER_MODEL_6_0);
            }
            return runs; // nothing is released: the process ends here
        }

        bool Vulkan()
        {
            const auto get = Load<PFN_vkGetInstanceProcAddr>(L"vulkan-1.dll", "vkGetInstanceProcAddr");
            if (get == nullptr)
                return false;
            const auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(get(VK_NULL_HANDLE, "vkCreateInstance"));
            VkApplicationInfo app = {};
            app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
            app.apiVersion = VK_API_VERSION_1_2;
            VkInstanceCreateInfo info = {};
            info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
            info.pApplicationInfo = &app;
            VkInstance instance = VK_NULL_HANDLE;
            if (createInstance == nullptr || createInstance(&info, nullptr, &instance) != VK_SUCCESS)
                return false;
            const auto devices =
                reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(get(instance, "vkEnumeratePhysicalDevices"));
            uint32_t count = 0;
            return devices != nullptr && devices(instance, &count, nullptr) == VK_SUCCESS && count > 0;
        }
    }

    int Main()
    {
        const bool runs = Direct3D12() || Vulkan();
        printf("gpu %s\n", runs ? "ok" : "none");
        fflush(stdout);
        TerminateProcess(GetCurrentProcess(), 0); // past the drivers' own exit code
        return 0;
    }
#else
    int Main()
    {
        printf("gpu ok\n");
        return 0;
    }
#endif

    Result Run(const std::string& launcher)
    {
        const char* argv[] = { launcher.c_str(), "--gpu-check", nullptr };
        const SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (process == nullptr)
        {
            SDL_Log("graphics card check: not started: %s", SDL_GetError());
            return {};
        }
        // Its few lines fit in the pipe: nothing to read before it ends.
        const uint64_t start = SDL_GetTicks();
        bool ended = false;
        while (!(ended = SDL_WaitProcess(process, false, nullptr)) && SDL_GetTicks() - start < 10000)
            SDL_Delay(10);
        std::string output;
        if (ended)
        {
            // Not SDL_ReadProcess: it would wait for whatever a driver started, which may keep the pipe open.
            char buffer[4096];
            SDL_IOStream* pipe = SDL_GetProcessOutput(process);
            while (const size_t size = pipe != nullptr ? SDL_ReadIO(pipe, buffer, sizeof(buffer)) : 0)
                output.append(buffer, size);
        }
        else
            SDL_KillProcess(process, true);
        SDL_DestroyProcess(process);
        const Result result = Parse(output);
        SDL_Log("graphics card check: %s after %d ms",
            !ended        ? "no answer"
            : result.runs ? "ok"
                          : "none",
            int(SDL_GetTicks() - start));
        for (const std::string& card : result.cards)
            SDL_Log("graphics card check: %s", card.c_str());
        return result;
    }
}
