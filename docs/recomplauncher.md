# RecompLauncher

[RecompLauncher](https://recomplauncher.com) installs recompiled games from their GitHub releases. Arkeyan Launcher
works with it as a pack: one tile per game, each set up from the player's own disc (Easy Setup), then played from
RecompLauncher. Its developer guide is `docs/DEVELOPERS.md` in
[elripalda/RecompLauncher](https://github.com/elripalda/RecompLauncher).

## The manifest
[`recomplauncher.json`](../recomplauncher.json), at the top of each release file RecompLauncher installs:

- **Inputs**: one disc per game, its id the game's id (`ssa` ... `imaginators`: an `.iso` or `.xiso` checked by its
  title id; `racing`: a Wii `.rvz`, checked by its disc ID's first letters, `SKN`).
- **Games**: the seven ids, which players keep (never rename one); each plays `--game=<id> --play`.
- **Prepare**: one step for the whole pack, `--prepare --disc-<id>={input:<id>}`. RecompLauncher leaves out the
  arguments of the discs not chosen, so the step builds the games it is given.
- **Compiler**: a required tick on Windows, Linux and macOS, "Download the compiler for the build", passes
  `--download-compiler`: the kit's builder downloads its compiler at the first build there, and RecompLauncher's
  standards say to ask first. Without the flag the step stops before building (`PrepareNeedsCompilerConsent`).
- `ARKEYAN_DATA={data}` for both, so the settings, games, saves and logs stay in RecompLauncher's data folder.
- **Saves**: each game's `saves`, `portal.txt`, `achievements.txt` and `playtime.txt` in `{data}/<Game>/`; for the
  whole pack, the figures (`{data}/Collection`) and the other profiles (`{data}/profiles`).
- No `config`/`settings` yet: RecompLauncher's settings belong to the whole pack and would write `[video]`, which a
  game's own `[<game>.video]` overrides. No `dumps`: none verified against Redump yet.

## The setup step
`ArkeyanLauncher --prepare --disc-<id>=<disc> ...` (`src/launcher/prepare.cpp`) runs with no window. For each game it
checks the disc (`wrong-input <id> <reason>` and exit 1 for a file that is not that game's disc, or a damaged image),
finds the kit beside the launcher, and builds the game with it as INSTALL does, printing `progress <0..1> <text>`
(at least once a minute). A game already built by that kit's game version (else that kit) is skipped; when every game
is, the step prints `progress 1 Already built`. A build's record is removed before it starts and written once it
ended, so a build RecompLauncher cancelled is built again at the next run. It refuses to run while Arkeyan Launcher
is open on the same data folder.

## Under RecompLauncher
RecompLauncher sets `RECOMPLAUNCHER=1` (Android: the intent extra of the same name, which `StartActivity` passes on).
Then (`ManagedByRecompLauncher`):
- no update check: Settings > Launcher > Updates says RecompLauncher keeps the launcher and its games up to date;
- the kit beside the launcher counts as the player's own: never downloaded, replaced or repaired from here (a damaged kit
  says to repair Arkeyan Launcher in RecompLauncher);
- nothing is written outside `{data}`: no Games folder elsewhere, no Desktop shortcuts (none made, none refreshed at
  start), and a problem report goes to the logs folder;
- `RECOMPLAUNCHER_MODE=bigpicture`: an Xbox 360 game starts with `--fullscreen` for that run (the setting is unchanged;
  the Wii runtime takes no settings on its command line);
- `RL_SESSION`, the channel of [Recomp Achievements](https://github.com/elripalda/RecompAchievements/blob/main/docs/SPEC.md),
  goes on to the game, which reports its unlocks there itself (the six Xbox 360 games; Racing has no achievements). On a
  PC the game inherits it with the environment; on Android it is an intent extra that `StartActivity`,
  `LauncherActivity`, the game's start (`game_run.cpp`) and the game's own activity each pass on. It holds a key: never
  write its value in a log. A figure's progress edited here while the game runs makes that session Casual
  ([toybox_window.md](toybox_window.md));
- `--play` quits the launcher when the game ends without a crash, so RecompLauncher's play time is the game's.

## Release files
`tools/release_local.sh --kits` runs `tools/recomplauncher_assets.sh` last, which adds
`ArkeyanLauncher-<version>-windows-x64.zip`, `-macos-arm64.zip` (the launcher, its `skylanders-kit-<system>/` folder,
the manifest), and on Linux the same folder packed both ways, `-linux-x86_64.AppImage` and `-linux-x86_64.tar.xz` (the
release AppImage with the kit and the manifest at its top: RecompLauncher unpacks it and runs `AppRun` with `APPDIR`
set, which the kit lookup reads). RecompLauncher picks a file by the system
words in its name, and of two that score the same, the last one uploaded; a `skylanders-kit-*.zip` scores as much, so
these are uploaded after the kits. Android uses the release APK as it is.

Not tried yet in RecompLauncher itself: each system's install, setup and play.
