// shortcut: no Xbox One portal (GIP) in the launcher's --portal-toys on Windows: the forge's host/uwp/winrt_portal.h
// builds with the MinGW headers only, not the MSVC SDK the launcher's Windows release uses. Upgrade: build that header
// with both, then compile lib/forge's portal_gip_win.cpp here instead of this file.
#include "host/portal_gip_win.h"

std::unique_ptr<PortalBackend> CreateGipPortal(unsigned) { return nullptr; }

std::string ProbeGipPortal(PortalProbe&, std::string&) { return "not in the launcher"; }
