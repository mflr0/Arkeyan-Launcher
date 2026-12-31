// shortcut: no Xbox One portal (GIP) in the launcher's --portal-toys on Windows: Windows gives that portal's answers only
// to the program whose window is in front, and --portal-toys has no window. Upgrade: read it in the launcher itself, with
// lib/forge's portal_gip_win.cpp in place of this file.
#include "host/portal_gip_win.h"

std::unique_ptr<PortalBackend> CreateGipPortal(unsigned) { return nullptr; }

std::string ProbeGipPortal(PortalProbe&, std::string&) { return "not in the launcher"; }
