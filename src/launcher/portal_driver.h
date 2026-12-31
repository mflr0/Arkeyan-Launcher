#pragma once

// An Xbox 360 portal on Windows needs Windows' own WinUSB driver, set once (docs/support.md, "An Xbox 360 portal's
// driver"). "Set up the portal" does what Device Manager's Update driver > Let me pick > WinUsb Device does: the launcher
// starts itself again as administrator, behind Windows' prompt, only for that. Nothing here on the other systems.
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

struct PortalProbeEntry;

namespace portaldriver
{
    // The administrator copy's exit codes. In the range Windows keeps for programs, so neither a crash nor an error of
    // Windows' reads as one of them: any other code is Refused.
    enum class Result : uint32_t
    {
        Done = 0x20000001,
        Replug,   // the driver is set, but the portal has not started on it yet
        Gone,     // no portal to set up is plugged in
        NoDriver, // this Windows has no WinUsb Device in its winusb.inf
        Refused,
        Declined, // the player said no to Windows' prompt
        Late,     // no answer in time
    };

    // Whether the button goes with a portal the test found: an Activision Xbox 360 portal its driver keeps from the game.
    bool Offered(const PortalProbeEntry& entry);
    // Whether a present device ("USB\\VID_1430&PID_1F17\\...") and its driver service make it one to set up. Known by its
    // ids only: Activision's vendor id is on Xbox 360 guitars too, with the same kind of interface.
    bool Qualifies(const std::string& instanceId, const std::string& service);
    // The one driver to take among winusb.inf's, by its section and hardware id (the names are translated).
    bool IsWinUsbDevice(std::wstring_view section, std::wstring_view hardwareId);
    Result FromExitCode(uint32_t code);
    // What to tell the player, translated; empty for Done.
    std::string Message(Result result);

    // What `ArkeyanLauncher --portal-driver` runs, as administrator. It finds the portal itself: no device is named on the
    // command line. Returns the exit code.
    int Main();
    // Asks Windows and waits for the answer, or until `stop`: a worker thread only. `window`: the launcher's HWND.
    Result Run(void* window, const std::atomic<bool>& stop);
#ifdef _WIN32
    // Whether winusb.inf offers the driver (a list read, nothing changed), for the tests.
    bool WindowsHasDriver();
#endif
}
