# Support: logs, the crash dialog, the portal test

## Where the logs are

In the "Arkeyan" data folder (`%APPDATA%\Arkeyan\` on Windows, `~/Library/Application Support/Arkeyan/` on macOS,
`~/.local/share/Arkeyan/` on Linux; "Skylanders" before 0.10.0; docs/install.md):

| File | Written by | What |
| --- | --- | --- |
| `SSA/Arkeyan.log` (`.prev.log`: the run before; `SSARecomp.log` from a game built by a kit up to 0.7.2, read when it is the newer) | the game runtime | its own log, every line as printed: version, system, game, settings, extras, `[perf]`, how it ended |
| `SSA/Arkeyan.clear.log` (`.prev.clear.log`) | the game runtime, when no launcher started it | the same log made readable: the time on each line, repeated lines folded |
| `logs/arkeyan-game.log` (`.prev.log`; `skylauncher-game.log` before 0.10.0) | the launcher | the runtime's stdout and stderr, from its first byte (the clear log): early crashes, a missing DLL's message |
| `SSA/install.log` (`.prev.log`), `SSA/install-logs/` | the launcher, Arkeyan-Builder | what Arkeyan-Builder printed during the install, and its own step logs kept after the build (docs/install.md) |
| `logs/launcher.log` (`.prev.log`) | the launcher | its own messages: the online room's `[online]` lines (never an address), the updater's, one `gamepad` line per controller at start and when one comes or goes (name, key, GUID, vendor and product, type) (`launcher_log.cpp`; a Windows app has no console) |
| `logs/migration.log` | the first start after an update | what was moved from the older folders |

Settings (the gear) > Help: **Report a problem** (one text file with the last logs, the crash location, the settings and the versions;
see below), **Copy game log** and **Open logs folder** (`logs/`). `ARKEYAN_LAUNCHER_LOG_DIR` replaces both log folders (tests).

**Names in the logs** (`CleanGameLogs`, `launcher_report::Anonymous`). Players attach these files by hand, so when a game
ends and when the launcher starts (then off the window's thread: `CleanGameLogsInBackground`, and every reader and writer of
the logs calls `WaitGameLogs` first), both game logs and their `.prev` are rewritten as the report has them: the home folder
`~`, any other account's folder `<user>` (in any spelling: an 8.3 short name, doubled backslashes, `/var/home`), the account
and computer names, the folders launcher.ini names (never the home folder itself: a disc kept there keeps `~`), and
`<drive>/<file>` for any path on an external drive (`/Volumes`, `/media`, `/run/media`, `/mnt`, `/var/mnt`, a Windows drive
other than C:, a network share). Their time is kept. Running it again changes nothing: the placeholders are left as they
are. An account or computer named like a word a log is made of (`user`, `game`, `log`, `Mac`...) keeps its bare name in the
text, its folders still go, and a log's `[tag]` is never taken for a name. A running game's logs are left to it, and so are
the install's logs (the launcher reads them back). Not masked: a drive mounted on a folder of another name (`/data`).
The report's copy of launcher.ini keeps the name of a key holding a secret or an address (`password`, `address`, `room`,
`token`, `secret`), never its value.

**The last run** (0.9.5, `LastGameLog`, `src/launcher/game_run.cpp`): `Arkeyan.log` and `arkeyan-game.log` hold the
same lines, so a copy carries one of them: the newest of `logs/arkeyan-game.log` (or an older launcher's newer `skylauncher-game.log`, `CaptureLog`) and every game's `Arkeyan.log`; the
capture wins when both were written within 10 s (the same run, with its exit code). The capture names its game on its
second line (`# game giants`, written when PLAY starts it, then `# kit <version>`, the kit that built the game). Copy game log puts the run under one heading,
`===== Game log: Giants, last written 2026-11-10 09:12:03 (local time), arkeyan-game.log =====`; the Game log row
says "Last run: Giants, Today 09:12" (looked up again every second). The game's own log starts with the run's start
(`[log] <path>, started 2026-11-10 09:12:03 (local time)`). Why: a player pasted two copies of the same run and could not
tell an old run from the one just played (issue #20). Tests: `tests/shell_test.cpp` (the capture, an older game log, the
newest game of several, an older launcher's capture).

**The summary** (`logtext::Report`, `src/shared/log_text.cpp`, the forge's file). Copy game log, the crash dialog's copy and
the report start with the verdict (`src/shared/log_verdict.cpp`, the forge's too: the kind of problem, how sure, what to
do; the rules are in its `docs/runtime/host/gamemenu.md`), then a few lines: the game, how the run ended and why, where in the game, the versions, the system, the
speed, the extras, the settings that are not the default, the problems with how often each came. The log follows, made clear
if an older kit wrote it. Over 60 KB (a GitHub issue holds 65,536 characters) its middle is left out and the text says how
much, never the start or the end. When the last run went well and the one before crashed, the summary says so and that
crash is added. Tests: `tests/shell_test.cpp`; the format's own are in the forge (`runtime/host/log_text_test.cpp`).

The capture can be read while the game runs: on Windows `OpenCapture` opens it shared for reading, which SDL's own file
streams are not. Both copy buttons go through `CopyGameLog`: a log that is empty or can't be read leaves the clipboard as
it was and shows "Couldn't copy the game log" (issue #936). Test: `tests/game_session_checks.h`.

## Report a problem

**Report a problem** builds one text file and shows it in a window before anything else (Close, Escape or the pad's B
close it). The window has **Save to Desktop** (the file goes to the Desktop, or to the logs folder when the Desktop cannot be
written, and the folder opens in the file manager), **Save as...** (the extension is `.txt`, the name
`ArkeyanLauncher-report-<yyyymmdd-hhmmss>.txt`) and **Copy**; nothing is uploaded. Under its steps (1. Save the report,
2. Open GitHub: the issue is filled in with the verdict and the summary, `IssueSummary`: at most 5,000 characters once in the
address, without the online game's lines nor any IP address), **Or join the Discord** opens the Discord server's invite, to post in #bug-reports instead; the Credits
of Settings > Help have the same **Discord** button beside GitHub and Licenses.

The file is the one the game writes from its own F3 menu (Report a problem), with the same sections: the header has the launcher,
kit and game build versions, then from the last game log the OS (its first `[system]` line: version and machine; the
platform alone without a log), the CPU, the GPU adapter and **Graphics**, the backend the game used (`[gpu] <backend> on
<device>, <output> output`), plus the disc image path; then
**Summary of the last run** (as above); then **last crash** (the last `Fault (` block of `Arkeyan.log`, else of `Arkeyan.prev.log`: the guest thread, the guest `lr` and
`ctr`, the guest function `sub_XXXXXXXX` and the host stack; "none in the logs" when there is none); then the files, each under
a `===== name =====` heading:

- `launcher.ini`;
- `logs/migration.log`;
- the last run's log, once (`Game log: <game>, last written <time>, <file>`, chosen as above), then
  `Arkeyan.prev.log` (or `SSARecomp.prev.log`, from an older kit);
- `SSA/install.log`, `SSA/install.prev.log` and every file in `SSA/install-logs/`.

Missing files are named as empty or not found, never skipped silently. Before it is shown the text is redacted
(`src/launcher/report.cpp`): the account name becomes `<user>`, the computer name `<computer>`, the home folder and
`/Users/<name>`, `C:\Users\<name>`, `C:/Users/<name>` and `/home/<name>` become `~`, and the folder holding the
disc image becomes `<iso folder>`. The replacement is case-insensitive, whole names only, one pass; everything else is
kept byte for byte. Unit tests for the redaction, the crash block and the report are in `tests/shell_test.cpp` (`Report: ...`);
the file is written by `src/launcher/problem_report.cpp` (`SaveProblemReport`).

## The launcher stays while the game runs

PLAY starts the runtime beside the launcher's window, which stays open (`GameSession`, `launcher/game_run.cpp`; one game at a
time: `docs/launcher_ui.md`, "A game running"). The runtime's stdout and stderr go straight into `arkeyan-game.log`
(after a `# <runtime> <disc>` line; the launcher adds `# exit code N` when it sees the game end), so the game runs on, and
keeps its log, if the launcher is closed. The game's settings reach it as variables of its environment (`PrepareGameLaunch`).
On Windows the process is started without a console window and its exit code is read from a handle of our own, since SDL
reports none for such processes. (A screenshot script that plays, `ARKEYAN_LAUNCHER_TEST_PLAY`, still closes the window and
`src/main.cpp` runs the game with `RunGame`, its output piped, waiting for it.)

If the runtime exits with a non-zero code a dialog over the window says **The game stopped unexpectedly**, with its exit code,
and three buttons: **Report** (writes the same report file as above to the Desktop, shows it in the file manager and opens a new
GitHub issue with a template to attach it to), **Copy log** (copies the game's log, the dialog stays) and **Close**. Nothing is sent
by the launcher. Since 0.9.7 it is the launcher's own dialog (`ui/game_stopped.cpp`, `App::DrawGameStopped`; the gallery's last
page shows it, issue #2); a game started from its shortcut without the window (`src/main.cpp`) keeps the system message box
(`ShowGameStopped`), the same buttons. Both report through `ReportGameStopped`.

## Portal status

Under COLLECTION's title the launcher shows "Portal: <model>" (for example "Portal: Portal of Power") or "Portal: not
detected"; on the game page, beside the controller, a Pill says "Portal" (a green check) or "No portal" (a dashed circle), with
that line in its tooltip, and opens Launcher settings > Controls. The tooltips say that without a real portal the game uses the
virtual portal (its Toy Box). A worker thread (`src/launcher/portal_status.{h,cpp}`) reads two lists, opening nothing (a
game using the portal is never disturbed), so the UI never waits:
- SDL's HID API (`SDL_hid_enumerate(0x1430, 0)`, Activision's vendor id): once at start, then when
  `SDL_hid_device_change_count()` changes, at most every 2 s;
- the system's USB devices, every 2 s (an Xbox portal is not a HID device, and no change count covers it): Linux reads
  `/sys/bus/usb/devices/*/idVendor` and `idProduct`, macOS the IOKit registry (`IOUSBHostDevice`), Windows the
  configuration manager (`CM_Get_Device_ID_List`, the present `USB\VID_xxxx&PID_yyyy` ids; links `cfgmgr32`).

A device on both lists counts once. Models: `1430:0150` Portal of Power, `1430:1F17` Xbox 360 portal, `1430:09AA` Xbox One
portal (Trap Team's; Windows names it "Xbox Gaming Device"), `24C6:FA00` Xbox 360 portal (from Xenia's table; never seen here), any other Activision id "Skylanders portal (1430:XXXX)". If neither list can be read, nothing is shown. (Before
0.9.5 only the HID list was read: an Xbox 360 portal the game used showed as "Virtual portal".) Checks: `PortalChecks` in
`tests/launcher_test.cpp`: fake enumerators, a fake sysfs folder, Windows ids.

## Test the portal

Settings > Portal, the **Test** row's **Test the portal** button. It runs `<runtime> --portal-probe` (the game, so it needs to be installed)
and reads its stdout, at most 15 s:

```
{"kind":"hid","vid":"1430","pid":"0150","product":"...","opened":true,"status":"ok"}
{"done":true,"count":1}
```

Transport lines (`{"transport":"usb","available":false,"status":"error: ..."}`) become a note under the result. One JSON
object per line (`kind` `hid` or `usb`, `opened`, `status` `ok` or `error: <why>`; `name` is read as `product` too), then
the `done` line; anything else on stdout is ignored. A HID portal's line also carries `write` (the method that got an
answer) and `methods`, an object of strings (each write method tried and what the portal answered to `R` and `S`); the
parser reads objects of strings one level deep (before 0.9.5 the object ended the line's reading, and `id`, `model` and
`verdict` after it were lost).

The card lists each portal with a pill that never contradicts the verdict under it (0.9.5): **Found** (it answered the
game's reset), **Found, not answering** (it opened and did not answer) or **Found, can't be opened**, then the reason in
the launcher's words (`PortalStatusText`: "The portal didn't answer the game within 1 second.", "The portal refused the
game's command: <the system's reason>.", "Linux needs the portal's udev rule: see the README."...), translated, with the
system's own reason left as it is. Then what the game will do given the mode (`PortalVerdict`): "Real portal: the game will
use it.", "The portal doesn't answer: ..." (opened, no answer), "The portal can't be opened: ..." (none opened), "No portal
found: ...", each ending with "the game will wait" (mode real) or "using the virtual portal". **Copy** beside it puts the
whole result on the clipboard (`PortalProbeText`): the launcher's version and the mode, each portal's line, its model,
every method's line and the method the game writes with, the notes, the verdict. A USB portal's `details` (the runtime's `; `-separated steps) are split: the interfaces and driver on the `device:` line, then each step and packet on its own line (0.9.6: an Xbox 360 portal's start request and first packets, an Xbox One portal's Windows route). Windows' Xbox portals (0.9.6): "This Xbox 360 portal needs a Windows driver, set once. Windows will ask for your permission." with a **Set up the portal** button (below; `24C6:FA00` has no button and keeps "This Xbox 360 portal needs Windows' WinUSB driver, set once: see the README."), "Windows didn't hand the Xbox One portal to the game.". A portal on libusbK or libusb0 (0.9.6; the runtime's status carries its way back with `pnputil /delete-driver <inf>`): the steps, one per line (`PortalStatusText`: uninstall with "Attempt to remove the driver for this device", replug, then the two `pnputil` commands, the package's `oemNN.inf` filled in when the runtime read it), and a **Copy commands** button (`PortalDriverCommands`: both commands, CRLF). The transport line "libusb-1.0 not found" is never shown on Windows or macOS; on Linux it reads "Xbox portals need libusb-1.0: install your system's libusb-1.0 package, then test again." Each portal line of a newer runtime also
carries `id`, `model`, `verdict` and `verdict_reason` (the portal's answer to the game's reset command: "Model: Spyro's
Adventure portal (Xbox 360) (id 01 28)", then "Spyro's Adventure accepts this portal." or, in red, why the game would
reject or warn about it; the contract is the runtime's `docs/portal_probe.md`). A runtime without `--portal-probe` exits
with code 2: "This version of the game doesn't have the portal test yet". Parser, words and tests: `ParsePortalProbe`,
`PortalStatusText`, `PortalVerdict`, `PortalProbeText`, `tests/shell_test.cpp`.

### An Xbox 360 portal's driver
**Set up the portal** (Windows, 0.10.3; `src/launcher/portal_driver.{h,cpp}`) does what Device Manager's **WinUsb Device**
does. The launcher starts itself again with `--portal-driver` through Windows' administrator prompt, on a worker thread; that
copy sets the driver and nothing else, and its exit code is the answer. It finds the portal itself, by `1430:1F17` and a
driver the game can't use (the runtime's `host/portal_usb.h`): never a device named on the command line, and no other
Activision product, since the Xbox 360 guitars share the vendor id and the interface. The driver is the `WINUSB` section of
Windows' signed `winusb.inf`, chosen by section and hardware id (names are translated). SetupAPI hides it unless
`DI_FLAGSEX_ALLOWEXCLUDEDDRVS` is set, and lists only drivers of the device's own class: a portal Windows gave to
another driver changes class first. The copy also names an interface class in the device's `DeviceInterfaceGUIDs`, which this
driver lacks. If Windows refuses, the class, that value and Windows' own driver are put back. On success the portal is
tested again. Windows' error is in the launcher's log (`portal driver: ended with 0x...`), the details in Windows'
`INF\setupapi.dev.log`. Checks: `PortalDriverChecks` in `tests/shell_test.cpp`; no test sets a driver.

The copied model line adds parentheses only when `verdict_reason` is nonempty: for example,
`model: <id> <model>; Spyro's Adventure: works`, or `Spyro's Adventure: warns (<reason>)`.
The write line reads `the game writes with output-report` (or `hid-write` / `usb-control`). The launcher owns the parsed
strings. If a runtime supplies a damaged selected-method label, Copy uses the intact method name only when exactly one
method answered both commands successfully and the portal is opened with status `ok`; otherwise it omits that line.
This protects the copied text; it does not repair the runtime that supplied the damaged label.
When output-report answered both commands and the HID portal's status is `ok`, a Windows HID write diagnostic with
`ERROR_IO_PENDING` (`0x3E5`) followed by `S: not tried` reads `hid-write: not needed (output-report works)`.
Other errors remain visible, including pending writes without a successful output-report probe. This changes the report
only, never the game's writes. The per-portal formatter is `PortalProbeEntryText` in `src/launcher/portal_probe_text.cpp`;
`tests/portal_text_test.cpp` checks its exact lines with synthetic strings and no device or process, as part of the shell
checks or separately with the `ArkeyanPortalTextTest` target. With a C++20 compiler, the same test can also run without
the launcher dependencies:

```sh
c++ -std=c++20 -Isrc -DPORTAL_TEXT_TEST_STANDALONE tests/portal_text_test.cpp \
    src/launcher/portal_probe_text.cpp -o portal-text-test
./portal-text-test
```

Portal mode is `[portal] mode` = `auto`, `emulated` (Virtual) or `real`; the launcher passes it as `ARKEYAN_PORTAL`. Older
`hid` and `usb` values still work and show as "Real portal".
