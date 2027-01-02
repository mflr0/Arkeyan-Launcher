# RecompLauncher

[RecompLauncher](https://recomplauncher.com) installs recompiled games from their GitHub releases. Arkeyan Launcher
works with it as a pack: one tile per game, each set up from the player's own copy (Easy Setup), then played from
RecompLauncher. A game that came out on several consoles is one tile with editions: Easy Setup asks which one the player has. Its developer guide is `docs/DEVELOPERS.md` in
[elripalda/RecompLauncher](https://github.com/elripalda/RecompLauncher).

## Who shows what
A player who uses RecompLauncher needs Arkeyan Launcher's window only for the last row:

| Where | What |
|---|---|
| RecompLauncher | the install and its progress, the choices for every game (Settings, below), updates, play time, shortcuts, uninstall, save backups, and why a game can't start or stopped |
| The game's own menu (F3) and Toy Box | this game's settings, the controls, cheats and extras, achievements, the real portal and its setup, online play (the Xbox 360 games), the figures |
| Arkeyan Launcher's window only ("Play Opens") | player profiles, HD textures, the copy of the game's data, the portable copy, the Linux export, the game music and the launcher's own look; the settings of Racing on Wii and the Android games, which have no F3 menu |

## The manifest
[`recomplauncher.json`](../recomplauncher.json), at the top of each release file RecompLauncher installs:

- **Inputs**: one row per game, its id the launcher's game id, with the only file types RecompLauncher then lets the
  player pick:

  | Console | Files | Checked by RecompLauncher |
  |---|---|---|
  | Xbox 360 | `.iso`, `.xiso` | the title id |
  | Wii (`racing`) | `.rvz` | the disc ID's first letters, `SKN` |
  | Wii U | `.wua`, or the decrypted folder | `ssa_wiiu` only, which has one release |
  | 3DS | `.3ds`, `.cci`, `.cia`, `.cxi`, decrypted | nothing |
  | Android (`battlegrounds`, `lostislands`, `cloudpatrol`) | `.xapk`, `.apk` | nothing |

  Where nothing is checked there, the setup step does it: the title ids of the other regions are not known here, and
  RecompLauncher refuses an id that is not listed.
- **Add-ons**, optional rows named after the option that takes them: `languages-ssa_wiiu` (the `.rvz` of the Wii disc, whose
  languages the Japanese Wii U game gets, [install.md](install.md), "More languages") and `update-swapforce_wiiu`,
  `update-trapteam_wiiu`, `update-superchargers_wiiu`, `update-imaginators_wiiu` (a `.wua` or a folder).
- **Games**: twenty ids, at most 16 letters and digits, which players keep (never rename one): the Xbox 360 games, `racing`
  and the Android games have the launcher's own; `<game>wu` is the Wii U edition and `<game>3ds` the 3DS one, each
  `edition_of` its game. Each plays `--game=<id> --play` (`"opens": "game"`) and names its files again
  (`--disc-<id>={input:<id>}`), which `--play` ignores: a game reads them while it runs, and RecompLauncher asks again
  for one that was moved only when the game's arguments name it.
- **Prepare**: one step for the whole pack, `--prepare` with every row's option. RecompLauncher leaves out the
  arguments of the files not chosen, so the step builds the games it is given.
- **Compiler**: a required tick on Windows, Linux and macOS, "Download the compiler for the build", passes
  `--download-compiler`: the kit's builder downloads its compiler at the first build there, and RecompLauncher's
  standards say to ask first. Without the flag the step stops before building (`PrepareNeedsCompilerConsent`).
- `ARKEYAN_DATA={data}` for both, so the settings, games, saves and logs stay in RecompLauncher's data folder.
- **Saves**: each game's `saves`, `portal.txt`, `achievements.txt` and `playtime.txt` in `{data}/<Game>/`; for the
  whole pack, the figures (`{data}/Collection`) and the other profiles (`{data}/profiles`). `android_saves` lists the same
  places in the phone's `Arkeyan` folder, for the games Android has.
- **System**: what the README asks for. macOS 26: the kits are built for it (the forge's `tools/ci/kits_local.sh`).
- `RecompLauncherManifestChecks` (`tests/launcher_test.cpp`) fails when a game of the launcher is missing here.
- **Settings**, options for the launcher (`"in": "args"`), one choice for the whole pack (RecompLauncher keeps none per
  tile). Each starts on "As Set in the Game"; another choice is passed to every game for that run and wins over its own
  settings, which stay unchanged (`RunChoices`, `SetRunChoices`): "Display" (`--fullscreen`, `--windowed`), "Resolution"
  (`--scale=`), "Frame Rate" (`--fps-limit=`), "VSync" (`--vsync=`), which Racing on Wii and the Android games do not
  take, and "Language" (`--language=`, every game; one the disc lacks becomes the disc's first). "Play Opens"
  (`--no-play` shows the launcher's window in place of the game) is an advanced option. No `config`: it would write
  `[video]`, which a game's own `[<game>.video]` overrides. No `dumps`: none verified against Redump yet.

## The setup step
`ArkeyanLauncher --prepare --disc-<id>=<file> ...` (`src/launcher/prepare.cpp`) runs with no window. For each game it
checks the file (`wrong-input <id> <reason>` and exit 1 for a file that is not that game's, a damaged one, or a version
the kit can't build),
finds the kit beside the launcher, and builds the game with it as INSTALL does, printing `progress <0..1> <text>`
(at least once a minute). `--update-<id>=<update>` is a Wii U game's update, kept as if chosen in the launcher;
`--languages-ssa_wiiu=<disc>` adds the Wii disc's languages at the end of the build, or alone to a game already built
(never twice). Their `wrong-input` lines name `update-<id>` and `languages-<id>`. Left out, what the player chose in the
launcher's own window stays. A game already built by that kit's game version (else that kit) is skipped; when every game
is, the step prints `progress 1 Already built`. Either way it then reads the game's pictures (`ReadGameArt`, up to half
a minute the first time), so the first PLAY does not wait for them with nothing on the screen. A build's record is
removed before it starts and written once it ended, so a build RecompLauncher cancelled is built again at the next run.
It refuses to run while Arkeyan Launcher is open on the same data folder.

## Under RecompLauncher
RecompLauncher sets `RECOMPLAUNCHER=1` (Android: the intent extra of the same name, which `StartActivity` passes on).
Then (`ManagedByRecompLauncher`):
- no update check: Settings > Launcher > Updates says RecompLauncher keeps the launcher and its games up to date;
- the kit beside the launcher counts as the player's own: never downloaded, replaced or repaired from here (a damaged kit
  says to repair Arkeyan Launcher in RecompLauncher);
- with Easy Setup skipped it starts the launcher alone, without `ARKEYAN_DATA`: the data then goes in RecompLauncher's
  folder (`RECOMPLAUNCHER_DATA`, `UseRecompLauncherData`), unless the player already has an Arkeyan folder, which stays in use;
- nothing is written outside `{data}`: no Games folder elsewhere, no Desktop shortcuts (none made, none refreshed at
  start), and a problem report goes to the logs folder;
- `--play` never shows the launcher's window (`App::m_unseen`; not on Android, where nobody reads an exit code): it
  stays hidden behind the game for the portal, Discord and the report, and a game that can't start ends it with an exit
  code (below). It is shown when the player opens Arkeyan Launcher meanwhile, or when "Play online" in a game built before
  the room was in its menu needs it. An online room is opened, joined and started from the game's own menu (F3 > Online,
  [online.md](online.md)). A second game started while one runs brings that one to the front. Hidden, it
  doesn't check the other games' discs: quitting waits for the one being read, and the game would still seem to run. On
  macOS the game compiles its shaders itself;
- a real portal is tested, chosen and, for an Xbox 360 one on Windows, set up from the game's own menu (F3 > Portal);
- `RECOMPLAUNCHER_MODE=bigpicture`: an Xbox 360, Wii U or 3DS game starts with `--fullscreen` for that run, unless
  "Display" says otherwise (the setting is unchanged; the Wii and Android runtimes take no settings on their command line);
- `RL_SESSION`, the channel of [Recomp Achievements](https://github.com/elripalda/RecompAchievements/blob/main/docs/SPEC.md),
  goes on to the game, which reports its unlocks there itself (the six Xbox 360 games; Racing has no achievements). On a
  PC the game inherits it with the environment; on Android it is an intent extra that `StartActivity`,
  `LauncherActivity`, the game's start (`game_run.cpp`) and the game's own activity each pass on. It holds a key: never
  write its value in a log. A figure's progress edited here while the game runs makes that session Casual
  ([toybox_window.md](toybox_window.md));
- `--play` quits the launcher when the game ends, so RecompLauncher's play time is the game's;
- when a game ends, its report ([support.md](support.md), "What is copied", without the player's names, its description
  again at the end) goes in `{data}/logs/arkeyan-report.log`, written again as the launcher quits so that it is the newest `.log` there: the one
  RecompLauncher shows after a crash and sends with its report (`NotePlayEnded`, `PlayExitCode`);
- after a crash, or when the game can't start, the launcher's exit code is no longer 0 (`playexit`): `20` the game's
  files are missing or not the ones it was set up from, `21` no graphics card it can use, `22` not set up, or to set up
  again, `23` a damaged or unreadable file, `24` a game already running, `70` anything else. `exit_codes` explains them
  all but 70, left out on purpose, so RecompLauncher shows its crash report. 0 and 1 (the launcher could not start) keep
  their meaning.

### On Android
RecompLauncher runs no setup step there: its Play starts our app with the two extras, and doesn't say which game was
pressed. The app then shows a bare flow (`App::BareFlow`): the games as cards, the one played last first, and a game's
page with its edition, its file, the install's progress and PLAY. No sidebar at any size, and no Collection, Settings,
Tasks, portal card, achievements, online menu or controller choice: the game's own menu (F3) and Toy Box have what
matters there. Player profiles and game music are for the whole launcher only. Two pages are left:
- a phone game (Battlegrounds, Lost Islands, Cloud Patrol) has no menu of its own, so its page keeps the settings button;
- "Play online" in a game's menu closes the game and opens the app's Online page: the room can't live behind the game,
  since Android may stop an app that isn't in front.

The app can be open already: `LauncherActivity.onNewIntent` takes the extras of each start, so RecompLauncher's Play
brings the bare flow and its own session, and the app's own icon brings the whole launcher back.

## Release files
`tools/release_local.sh --kits` runs `tools/recomplauncher_assets.sh` last, which adds
`ArkeyanLauncher-<version>-windows-x64.zip`, `-macos-arm64.zip` (the launcher, its `skylanders-kit-<system>/` folder,
the manifest), and on Linux the same folder packed both ways, `-linux-x86_64.AppImage` and `-linux-x86_64.tar.xz` (the
release AppImage with the kit and the manifest at its top: RecompLauncher unpacks it and runs `AppRun` with `APPDIR`
set, which the kit lookup reads). RecompLauncher picks a file by the system
words in its name, and of two that score the same, the last one uploaded; a `skylanders-kit-*.zip` scores as much, so
these are uploaded after the kits. Android uses the release APK as it is.

## Tried in RecompLauncher itself
With RecompLauncher 0.95.0-beta.3 (2027-01-01), one game per console set up, played and closed on Windows and on Linux
(x86_64, drawn in software): Spyro's Adventure (Xbox 360 and Nintendo 3DS), Trap Team with its update (Wii U),
SuperChargers Racing (Wii) and Battlegrounds (Android). Each game reached its first screens, and the launcher's process
ended with it. On Windows also: none of our windows was seen, the page's choices reached the game and left its settings
alone, and a game that can't start showed our sentence in RecompLauncher's own message.

Before it, with the 0.10.3 files on Windows, Giants (Nintendo 3DS) too, and on macOS `--prepare` and `--play` alone.

Not tried: RecompLauncher on macOS, an Android phone, a level played to its end, an online room between two real games
opened from F3, a real portal.

The data folder must stay under about 130 characters on Windows: the compiler holds files with long paths, and the setup
step fails while unpacking it in a deeper one.
