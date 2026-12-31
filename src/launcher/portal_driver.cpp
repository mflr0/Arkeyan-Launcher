#include "launcher/portal_driver.h"
#include "host/portal_usb.h"
#include "launcher/game_run.h"
#include "launcher/i18n.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#if defined(_WIN32)
#include "host/windows_devices.h"
#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <shellapi.h>
#include <objbase.h>
#endif

namespace portaldriver
{
    namespace
    {
        constexpr uint16_t Activision = 0x1430;

        bool IsXbox360Portal(uint16_t vendor, uint16_t product)
        {
            return vendor == Activision &&
                   portal_usb::KnownXboxPortal(vendor, product) == portal_usb::XboxFamily::Xbox360;
        }

        bool SameText(std::wstring_view a, std::wstring_view upper)
        {
            return std::equal(a.begin(), a.end(), upper.begin(), upper.end(),
                [](wchar_t x, wchar_t y) { return (x >= L'a' && x <= L'z' ? x - L'a' + L'A' : x) == y; });
        }
    }

    bool Offered(const PortalProbeEntry& entry)
    {
        return IsXbox360Portal(uint16_t(strtoul(entry.vid.c_str(), nullptr, 16)),
                   uint16_t(strtoul(entry.pid.c_str(), nullptr, 16))) &&
               entry.status.find("WinUsb Device") != std::string::npos;
    }

    bool Qualifies(const std::string& instanceId, const std::string& service)
    {
        portal_usb::WindowsUsbNode node;
        if (!portal_usb::ParseWindowsUsbInstance(instanceId, node) || !IsXbox360Portal(node.vendor, node.product))
            return false;
        node.service = service;
        return !portal_usb::WindowsDriverProblem(node, false).empty();
    }

    bool IsWinUsbDevice(std::wstring_view section, std::wstring_view hardwareId)
    {
        return SameText(section, L"WINUSB") && SameText(hardwareId, L"USB\\MS_COMP_WINUSB");
    }

    Result FromExitCode(uint32_t code)
    {
        return code >= uint32_t(Result::Done) && code <= uint32_t(Result::Late) ? Result(code) : Result::Refused;
    }

    std::string Message(Result result)
    {
        switch (result)
        {
        case Result::Done: return {};
        case Result::Replug: return Tr("Almost done: unplug the portal, plug it in again, then test it.");
        case Result::Gone: return Tr("Windows sees no portal to set up. Plug it in, then test it again.");
        case Result::NoDriver: return Tr("This Windows doesn't have the driver. Nothing was changed.");
        case Result::Declined: return Tr("Windows didn't get your permission. Nothing was changed.");
        case Result::Late: return Tr("Windows is taking a long time. Test the portal again in a minute.");
        case Result::Refused: break;
        }
        return Tr("Windows refused the driver. The portal isn't set up.");
    }

#if defined(_WIN32)
    namespace
    {
        // Winusb.sys gives the portal this interface class, which the game reads back from the same value (the inbox
        // driver has none of its own: Microsoft's "Installing WinUSB by specifying the system-provided device class").
        constexpr wchar_t InterfaceClasses[] = L"{CE123482-FE74-45EF-8386-E55AE4DB8F27}\0";
        // Windows' "Universal Serial Bus devices" (USBDevice), winusb.inf's class.
        constexpr wchar_t UsbDeviceClass[] = L"{88BAE032-5A81-49F0-BC3D-A4FF138216D6}";

        std::string FindPortal()
        {
            for (const windows_devices::Device& device : windows_devices::PortalLikeDevices())
                if (Qualifies(device.instanceId, device.service))
                    return device.instanceId;
            return {};
        }

        // A device set, freed at the end.
        struct DeviceSet
        {
            HDEVINFO handle = SetupDiCreateDeviceInfoList(nullptr, nullptr);
            DeviceSet() = default;
            DeviceSet(const DeviceSet&) = delete;
            DeviceSet& operator=(const DeviceSet&) = delete;
            ~DeviceSet()
            {
                if (handle != INVALID_HANDLE_VALUE)
                    SetupDiDestroyDeviceInfoList(handle);
            }
        };

        // The WinUsb Device driver from winusb.inf's list, for a device (whose class limits the list) or, with none, for
        // any. False with the last error 0 when the file has no such driver.
        bool FindDriver(HDEVINFO set, SP_DEVINFO_DATA* device, SP_DRVINFO_DATA_W& driver)
        {
            SP_DEVINSTALL_PARAMS_W params{};
            params.cbSize = sizeof(params);
            if (!SetupDiGetDeviceInstallParamsW(set, device, &params))
                return false;
            const UINT length = GetSystemWindowsDirectoryW(params.DriverPath, MAX_PATH);
            if (length == 0 || length + 16 > MAX_PATH)
                return false;
            wcscpy_s(params.DriverPath + length, MAX_PATH - length, L"\\INF\\winusb.inf");
            params.Flags |= DI_ENUMSINGLEINF;
            params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS; // plug and play drivers are left out of the list otherwise
            if (!SetupDiSetDeviceInstallParamsW(set, device, &params) ||
                !SetupDiBuildDriverInfoList(set, device, SPDIT_CLASSDRIVER))
                return false;
            driver = {};
            driver.cbSize = sizeof(driver);
            for (DWORD i = 0; SetupDiEnumDriverInfoW(set, device, SPDIT_CLASSDRIVER, i, &driver); i++)
            {
                // The hardware id follows the structure, with the compatible ones after it.
                alignas(SP_DRVINFO_DETAIL_DATA_W) char buffer[8192] = {};
                auto& detail = *reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(buffer);
                detail.cbSize = sizeof(detail);
                if (SetupDiGetDriverInfoDetailW(set, device, &driver, &detail, sizeof(buffer), nullptr) &&
                    IsWinUsbDevice(detail.SectionName, detail.HardwareID))
                    return true;
            }
            SetLastError(ERROR_SUCCESS);
            return false;
        }

        // newdev.dll's, loaded from System32 when needed: the launcher itself never needs it.
        using InstallDevice = BOOL(WINAPI*)(HWND, HDEVINFO, PSP_DEVINFO_DATA, PSP_DRVINFO_DATA_W, DWORD, PBOOL);

        // Names the interface class in the device's own key, unless a tool already did. True when it was added.
        bool AddInterfaceClass(HDEVINFO set, SP_DEVINFO_DATA& device)
        {
            HKEY key = SetupDiCreateDevRegKeyW(set, &device, DICS_FLAG_GLOBAL, 0, DIREG_DEV, nullptr, nullptr);
            if (key == INVALID_HANDLE_VALUE)
                return false;
            const bool added =
                RegQueryValueExW(key, L"DeviceInterfaceGUIDs", nullptr, nullptr, nullptr, nullptr) ==
                    ERROR_FILE_NOT_FOUND &&
                RegSetValueExW(key, L"DeviceInterfaceGUIDs", 0, REG_MULTI_SZ,
                    reinterpret_cast<const BYTE*>(InterfaceClasses), sizeof(InterfaceClasses)) == ERROR_SUCCESS;
            RegCloseKey(key);
            return added;
        }

        void RemoveInterfaceClass(HDEVINFO set, SP_DEVINFO_DATA& device)
        {
            HKEY key = SetupDiOpenDevRegKey(set, &device, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_SET_VALUE);
            if (key == INVALID_HANDLE_VALUE)
                return;
            RegDeleteValueW(key, L"DeviceInterfaceGUIDs");
            RegCloseKey(key);
        }

        // Whether the portal runs on WinUSB, within 5 s: Windows starts it again on its new driver.
        bool StartedOnWinUsb(DEVINST device)
        {
            for (int i = 0; i < 50; i++, Sleep(100))
            {
                ULONG status = 0, problem = 0, length = 0;
                char service[64] = "";
                length = sizeof(service);
                if (CM_Get_DevNode_Status(&status, &problem, device, 0) == CR_SUCCESS && (status & DN_STARTED) != 0 &&
                    CM_Get_DevNode_Registry_PropertyA(device, CM_DRP_SERVICE, nullptr, service, &length, 0) ==
                        CR_SUCCESS &&
                    _stricmp(service, "WinUSB") == 0)
                    return true;
            }
            return false;
        }

        // Windows' error as the exit code, for the launcher's log.
        int Failed(DWORD error) { return int(error != ERROR_SUCCESS ? error : DWORD(Result::Refused)); }
    }

    bool WindowsHasDriver()
    {
        DeviceSet set;
        SP_DRVINFO_DATA_W driver;
        return set.handle != INVALID_HANDLE_VALUE && FindDriver(set.handle, nullptr, driver);
    }

    int Main()
    {
        const std::string portal = FindPortal();
        if (portal.empty())
            return int(Result::Gone);
        if (!WindowsHasDriver()) // before anything is changed
            return int(Result::NoDriver);
        HMODULE newdev = LoadLibraryExW(L"newdev.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto install = newdev != nullptr ? reinterpret_cast<InstallDevice>(
                                                     reinterpret_cast<void*>(GetProcAddress(newdev, "DiInstallDevice")))
                                               : nullptr;
        if (install == nullptr)
            return Failed(GetLastError());

        DeviceSet set;
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof(device);
        const std::wstring id(portal.begin(), portal.end()); // ASCII
        if (set.handle == INVALID_HANDLE_VALUE || !SetupDiOpenDeviceInfoW(set.handle, id.c_str(), nullptr, 0, &device))
            return Failed(GetLastError());

        // The list holds the drivers of the device's own class only: a portal Windows gave to another driver changes class
        // first. One with no driver has no class, and gets the driver's.
        const bool hadClass = device.ClassGuid != GUID{};
        BOOL restart = FALSE;
        SP_DRVINFO_DATA_W driver;
        const bool addedClass = AddInterfaceClass(set.handle, device);
        if ((!hadClass || SetupDiSetDeviceRegistryPropertyW(set.handle, &device, SPDRP_CLASSGUID,
                              reinterpret_cast<const BYTE*>(UsbDeviceClass), sizeof(UsbDeviceClass))) &&
            FindDriver(set.handle, &device, driver) && SetupDiSetSelectedDriverW(set.handle, &device, &driver) &&
            install(nullptr, set.handle, &device, &driver, 0, &restart))
            return int(!restart && StartedOnWinUsb(device.DevInst) ? Result::Done : Result::Replug);

        // Back to what it was: Windows' own choice of driver, or none.
        const DWORD error = GetLastError();
        if (addedClass)
            RemoveInterfaceClass(set.handle, device);
        SetupDiSetSelectedDriverW(set.handle, &device, nullptr);
        if (hadClass)
            install(nullptr, set.handle, &device, nullptr, 0, &restart);
        else
            SetupDiSetDeviceRegistryPropertyW(set.handle, &device, SPDRP_CLASSGUID, nullptr, 0);
        return Failed(error);
    }

    Result Run(void* window, const std::atomic<bool>& stop)
    {
        if (FindPortal().empty()) // no prompt for nothing
            return Result::Gone;
        wchar_t launcher[32768];
        const DWORD length = GetModuleFileNameW(nullptr, launcher, DWORD(std::size(launcher)));
        if (length == 0 || length >= std::size(launcher))
            return Result::Refused;
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.hwnd = static_cast<HWND>(window); // the prompt comes to the front
        info.lpVerb = L"runas";
        info.lpFile = launcher;
        info.lpParameters = L"--portal-driver";
        info.nShow = SW_HIDE;
        const bool started = ShellExecuteExW(&info) != FALSE;
        const DWORD error = GetLastError();
        if (SUCCEEDED(com))
            CoUninitialize();
        if (!started || info.hProcess == nullptr)
        {
            SDL_Log("portal driver: not started, error %lu", error);
            return error == ERROR_CANCELLED ? Result::Declined : Result::Refused;
        }
        Result result = Result::Late;
        for (int i = 0; i < 1200 && !stop; i++) // two minutes
        {
            if (WaitForSingleObject(info.hProcess, 100) == WAIT_TIMEOUT)
                continue;
            DWORD code = 0;
            GetExitCodeProcess(info.hProcess, &code);
            SDL_Log("portal driver: ended with 0x%08lX", code);
            result = FromExitCode(code);
            break;
        }
        CloseHandle(info.hProcess);
        return result;
    }
#else
    int Main() { return int(Result::Gone); }
    Result Run(void*, const std::atomic<bool>&) { return Result::Gone; }
#endif
}
