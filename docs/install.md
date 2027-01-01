# Installing the game

Arkeyan Launcher contains no game code. The game is recompiled and built on the player's own machine, from their own disc,
by `Arkeyan-Builder`, the build driver of the **player kit** (its contract is `docs/release/launcher/kit_contract.md` in the forge).
The launcher finds the kit, runs it, shows its progress and then starts the game it built.

## The flow

1. The player drops their disc image; the launcher verifies it (`CheckGameSource`). Xbox 360 uses the SHA-256 of
   `default.xex`; SuperChargers Racing uses the Wii disc ID from the RVZ header;
   a phone game uses the SHA-256 of its `.apk`.
   Before any game is installed, Home's **Choose your discs** (desktop; Android keeps **Choose a disc**) takes a folder
   instead: `FindDiscs` reads, on a worker, each `.iso`, `.rvz`, `.wua`, `.xapk` and `.apk` directly in it (no subfolder, no link), and keeps the
   first by name for each game. Each game found without a disc or a build gets the image as its remembered disc
   (`[<game>] iso=`), checked one after the other like the discs at start-up. A toast says how many were found, or "No
   game disc in that folder".
   Nothing installs by itself: each game waits for its **INSTALL**.
2. No game built for that disc, and no runtime set up by hand (below): **INSTALL** replaces PLAY, with one line
   saying the game is built from the disc, about 10 minutes and 6 GB (a 3DS game: 5 minutes and 1 GB), and internet is needed once for the compiler
   (`InstallMinutes`, `InstallGigabytes` in `game_install.h`).
3. With no kit (below), a kit from an older release than the launcher's, or a kit that does not build this disc's game
   (`games=` in its `kit.txt`; a kit without it builds Spyro's Adventure only), INSTALL first downloads the kit of the
   launcher's own release: the checklist starts with **Downloading the game tools** (a bar in MB,
   retry with **Retry**; a failure says "The game tools couldn't be downloaded"). The downloads share one folder, so one
   runs at a time (`KitDownloadBusy`): meanwhile another game's INSTALL says "Wait for the game tools
   to finish downloading", and an install already past its disc check waits, then goes on with the kit it finds.
   Arkeyan-Builder never runs on a disc its kit cannot build. A kit the player chose (`ARKEYAN_LAUNCHER_KIT`, `[launcher] kit=`) is never replaced: if it lacks the game, INSTALL
   says "These game tools can't build <game>" and stops. Linux (from 0.3.1) gets
   `skylanders-kit-linux-x64.zip` the same way: its Arkeyan-Builder downloads zig as the compiler, no root needed (macOS too: no Xcode). See `docs/updates.md`
   for the release it comes from.
   Then INSTALL runs `Arkeyan-Builder --iso <iso> --out <game folder> --kit <kit>`. The progress card replaces the logo
   (`ui/install_page.cpp`, its model is `install_checklist.{h,cpp}`):
   - a fixed **checklist** of eight steps: Preparing the compiler, Reading the disc, Translating the game code, Translating
     the shaders, Compiling the game, Linking the game, Adding the movie shaders, Finishing (the second shaders / compile /
     link pass Arkeyan-Builder runs after the movie shaders). Each is waiting, running (a spinner, its own bar from `@progress`
     and its time), done (a tick and how long it took) or failed. An unknown `@step` gets a row of its own;
   - one **overall bar** with a percentage (each step weighted by its usual time for that game), the elapsed time and
     a **time left** from the start: each step's usual seconds per game (measured on a 16-thread PC with 15 compilers),
     the compile and the disc scaled to this machine's compilers (Arkeyan-Builder's rule: one per GB past the first 2, at
     most one per thread), the shaders and the HD textures to its threads. Once a step that measures the machine has run
     (not the disc, the compiler or the kit download, which wait on the disc or the network; not an "up to date" step),
     its pace against the table scales the rest, and the current step goes by its own progress. A rebuild (the game
     folder already holds `arkeyan-work`) shows no time until then: most of its steps may be up to date;
   - **one line** under the steps with Arkeyan-Builder's last `@log` of the step: it replaces itself, it is never a log;
   - **Show details**: the log in a scrollable monospace panel, the current step above it;
   - on **failure**: a human headline ("Couldn't download the compiler. Check your connection."), Arkeyan-Builder's
     `@error`, "Retry to continue from this step.", and **Copy log**, **Logs** (opens the logs folder), **Retry**;
   - **across a restart**: `[install.<sha256>] state=running|failed` and `pid=` are kept in `launcher.ini` while an install
     runs or after it failed. Next start, with the disc verified, the card comes back with the steps read from
     `install.log` ("Installation interrupted", **Resume**; Resume waits for an Arkeyan-Builder that is still running).
4. `@done <path>` and exit code 0: the path is saved for that disc and PLAY appears. After `@warn movies-incomplete`
   (the movie pass ended short, for a game whose kit allows it), the toast that ends the install is a warning that stays:
   "<game> is installed, but some movies or loading screens may show black. Reinstall it from its settings to try again." On Windows SDL cannot report the
   exit code of a process started without a console window, so there `@done` alone means success.
5. When the release publishes a newer version of the game than the one built (the games line of its notes, `docs/updates.md`), the Play page's button is **UPDATE**, with the update's line and a small link **Play without updating** under it; the game's settings
   (Settings button on its Play page) > Game has **Reinstall** (held a second), **Remove game** and
   **Game files**. Arkeyan-Builder is incremental, so a reinstall is quick when little changed.

**HD textures (0.9.2; every Xbox 360 game since 0.9.4).** With `[<game>] hd_textures=1` (Game settings > Video > Textures > Use HD textures, off by default), an install or an update adds `--hd-textures auto` to the build, and the checklist ends with a
ninth row, **Making the HD textures** (`hdtextures`, weighted like a fifth of an install), expected from the start
(`InstallProgress::hdTextures`). The kit must know the option. `KitIn` asks the builder with `Arkeyan-Builder
--capabilities --json` (kit 0.10.0 and later): `hd_textures` and `games_directory` in its list set
`InstallKit::hdTextures` and `gamesFolder`. The answer is kept for each builder file (path, size, date),
so a kit scan starts it once. An older builder answers with its usage and exit code 2, and the launcher then searches its
file for `--hd-textures` (its usage line, kit 0.9.1 and later) and `ARKEYAN_GAMES_DIR` or
`SKY_GAMES_DIR`. On Android the builder ships with the launcher and only the search is used. With an older kit the
install does not ask for the HD textures and the row is disabled. On a game already built the switch runs the step alone (`GameInstaller::StartHdTextures`, no `--out`; log
`<game folder>/hd-textures.log`, never `install.log`; none of an install's housekeeping). If that step fails, the build is reported as failed (Retry redoes only what is left); turning the switch off in the game's settings lets the next try finish
without it. Remove game deletes `textures-hd/` and `languages/` with the build (they are not among the folders kept, `game_settings.cpp`), the switch keeps its value, and
the next install makes the pack again. [V] by `HdTexturesChecks` (`tests/hd_textures_checks.h`, the fake builder) and `ARKEYAN_LAUNCHER_TEST_HDTEX` (`docs/launcher_ui.md`).

Cancel stops only the process the launcher started: SIGTERM then SIGKILL after 3 s on macOS and Linux; on Windows
Arkeyan-Builder runs in a job object, so the compilers it started stop with it (also when the launcher is closed).
Arkeyan-Builder's output is also written to `install.log` in the game folder. `ARKEYAN_LAUNCHER_BUILD_JOBS=N` passes `--jobs N`.

### Builds at once
Each Arkeyan-Builder run takes most of the machine, so the launcher looks at it first (`PowerOf`, `game_install.h`): with 12
threads and 16 GB of memory or more, **two** builds run together and a game can be played meanwhile; with less, one build
at a time and no game beside it. Settings > General > **Installs** says otherwise:
- **Installs at once** (`[launcher] builds_at_once`): Automatic, 1 to 4, or No limit, where every build starts at once with
  all its compilers. The older switch "Update every game at once" (`[update] all_at_once=1`) is read as No limit.
- **Play during an install** (`[launcher] play_beside_builds`): Automatic, Always or Never.

A build also waits for the one that runs while the games' disk has less than 6 GB free for each (`RoomForBuild`).
A first install, an update or a reinstall with no place left waits on its page ("Waiting for another game to finish", the
checklist's `wait` row) and starts by itself when its turn comes, the first asked first (`App::BuildMayStartNow`,
`WaitsItsTurn`, `PollInstall`); Cancel takes it off. A build started beside others shares the compilers with them
(`SharedBuildJobs`, passed as `--jobs`, unless `ARKEYAN_LAUNCHER_BUILD_JOBS` says). The HD textures and the languages made
alone count too (`BuildsRunning`): they wait under their switch, with Stop (`hdWaiting`, `languagesQueued`), or are dropped
when that game's own build starts, which makes them at its end. Removing them and the tools downloads (one at a time
already) do not count. "Update all" follows the same limit (docs/updates.md).
While a game runs, the builds beside it keep to the last quarter of the processor's threads, two at least
(`GameInstaller::MakeRoom`, every frame; Windows and Linux; macOS and Android offer no such choice). Measured on 8 cores and 16
threads: Spyro's Adventure's heaviest level runs at 58 FPS alone, 34 beside a build at a lower priority only, 51 with this.
Where a game may not run beside a build, each waits for the other's end. Never together, whatever the settings: a game and
the work on its own files, and any build and an online game.
[V] `ARKEYAN_LAUNCHER_TEST_TASKS=1` (the fake builder, no disc: `TasksChecks`, `ArkeyanLauncherTest`) and
`ARKEYAN_LAUNCHER_TEST_KIT=updates` steps 12-18.

## Games

The sidebar lists Spyro's Adventure, Giants, Swap Force, Trap Team, SuperChargers, SuperChargers
Racing, Imaginators, Battlegrounds and Lost Islands, in that order. Most have several editions (Xbox 360, Wii, Wii U, 3DS), picked on their page or by
what the player gives. The six Xbox 360 games use `.iso` images; the Wii U editions
a `.wua` archive or their decrypted folder; the 3DS editions a decrypted 3DS file; Racing a Wii `.rvz` image; the phone games their Android package.

### Other consoles

`NotPlayableText` (`src/launcher/console_file.h`) looks at what the player gives before the disc check. It reads the console and the game's
title from the file's own header, never from its name, and refuses what no kit builds yet:

| Console | What is recognised | The game's title |
|---|---|---|
| PS3 | a disc image, a folder (`PS3_GAME`), a `.pkg` | `PARAM.SFO`; a `.pkg` encrypts it: the console alone is named |
| PS4 | a `.pkg`, a folder | `param.sfo` |
| 3DS | `.3ds`, `.cci`, `.cxi`, `.cia` | the icon's titles; an encrypted file names no game. The five games are played ([3DS games](#3ds-games)) |
| Wii | `.iso`, `.wbfs`, `.rvz` | the disc's header. Racing is played, from an `.rvz` only; Spyro's Adventure's `.rvz` adds its languages to the Wii U edition |
| Wii U | a `.wua`, a decrypted folder; a `.wud` or `.wux` is encrypted and refused | `meta/meta.xml` |

The Wii, Wii U and 3DS ones were tried on real files. The PS3 and PS4 ones only on files made for the tests:
`ArkeyanLauncherTest --which-console <file>` says what a real one is recognised as.

### Spyro's Adventure (Wii U)

- Game ID and settings section: `ssa_wiiu`; built executable: `Skylanders Spyro's Adventure Wii U` (plus `.app` or `.exe`). Given,
  checked and installed as the two others' (below), but the title has no update: `HasUpdate` (one entry in its
  `WiiURelease` list) hides everything about one.
- It came out in Japan only, in Japanese (`JapaneseOnly`): the steps on its page and the line under its version say so before the
  install. The game's language is then passed as the launcher's own, for its F3 menu (`GameLanguageToPass`).
- **More languages** (0.10.2, `languages_page.cpp`, [#200](https://github.com/mflr0/Arkeyan-Launcher/issues/200)): the player's own
  **Wii disc** of the game (`.rvz`, a game ID starting with `SSP`: `CheckLanguagesDisc`) adds the languages it holds, texts,
  voices and movies. It is optional and asked for in the game's settings, Sound and language (its page's **Add languages (optional)**
  opens them); dropping the disc on the window works too. `[ssa_wiiu] languages_disc=` remembers it.
  - On an installed game the kit's step runs alone (`GameInstaller::StartLanguages`, `Arkeyan-Builder --languages <disc>`, log
    `<game folder>/languages.log`): a minute or two, about 1 GB in the game's `languages/`. **Remove the languages** passes `off`.
    Before the game is installed the disc is only remembered, and the install ends with a row more, **Adding the
    languages** (`languages`). If that step fails, the game is installed all the same and the launcher says so.
    A disc dropped while the game's file is checked waits for the check's end (`languagesWaiting`).
  - The game has to know how to read them: a build records `[install.<sha256>] languages=1` when its kit's builder has the
    `languages` capability. Without it nothing is added, the page asks for a reinstall, and the reinstall uses the disc.
  - The builder writes in `languages.new`, then swaps it with `languages/`. What a stop, a failure or a closed launcher left of it
    is deleted (`CleanLanguages`: when the step ends, and at the game's next check).
  - The game's files and the disc are never changed. What is made stays on the player's computer: the kit holds no text,
    voice or picture of the game.
  - The game's lists then hold these languages, English first and Japanese last (`WithAddedLanguages`, read from the
    folder at each check). With nothing chosen, the launcher's language is used if it is there, else English.
  - PLAY waits while the step runs. Remove game deletes the folder and keeps the disc's path, so the next install adds
    them again. The builder must know the option (`languages` in `--capabilities`, `InstallKit::languages`).
  - Checked by `LanguagesChecks` (`tests/languages_checks.h`, the fake builder) and
    `ARKEYAN_LAUNCHER_TEST_LANGUAGES` (`docs/launcher_ui.md`).

### Swap Force, Trap Team, SuperChargers and Imaginators (Wii U)

- Game IDs and settings sections: `swapforce_wiiu`, `trapteam_wiiu`, `superchargers_wiiu`, `imaginators_wiiu`; built executables:
  `Skylanders Swap Force Wii U`, `Skylanders Trap Team Wii U`,
  `Skylanders SuperChargers Wii U`, `Skylanders Imaginators Wii U` (plus `.app` or `.exe`).
- The player gives the game's **decrypted folder**, the one that holds `code`, `content` and `meta` (a folder or a file
  inside it works too), or its **`.wua`** archive, and, if they have it, the **update's**, in either form. Nothing is copied or
  unpacked: the game reads both where they are. `[<game>] iso=` is the game's, `update=` the update's.
- A `.wua` (`shared/disc/wua.h`) may hold the game and its update together. Then the update is always used, there is no
  `update=`, and nothing is offered to add or remove it (`App::UpdateInside`).
- `CheckGameSource(path, game, progress, update)` reads the title ID from `code/app.xml` (`shared/disc/wiiu_title.h`) and
  compares the SHA-256 of the executable, the update's when there is one, with `WiiURelease` in
  `src/launcher/launcher_games.cpp`. The install identity is `wiiu-<that SHA-256>`: the game with and without its update are two
  builds. The update alone, one of another game or region, and one that is gone each have their own message.
- **A region or an update nobody tried.** The game is known by its title ID or by the first three characters of its product code
  (`meta/meta.xml`, `WUP-P-BS5P`: `GameInfo::product`), the same in every region. An executable no `WiiURelease` lists is accepted
  when it can be read whole (`ReadRpx`), with `GameSourceCheck::untested`: the page says "Version 1.0, never tested" and has
  **Ask for this version** in place of "Add the update" ([launcher_ui.md](launcher_ui.md#the-wii-u-editions)). The port's hooks go by
  name, so it is tried as it is. The builder refuses one that lacks a name it needs: the install card then says "This version isn't
  supported yet." and has **Ask for this version** in place of Retry (`UnsupportedVersion`, `install_checklist.cpp`).
- **The update is optional.** It is added, changed or removed on the game's page ("Add the update (optional)"; Imaginators' says it
  adds two levels, `UpdateAddsLevels`) and in the
  settings, Manage, Game file. An update found beside the game's is offered there with "Use this update", never used
  without a press. Any change checks the files again, then the game asks for INSTALL: `RecordInstalledGame` keeps one
  record per built executable, so the other version's build is never started by mistake. Dropping the update on the
  page of a game already checked adds it.
- **Saves.** The game without the update shows the update's saves as damaged, so each version has its own folder,
  `<saves>/v1` and `<saves>/v97` (the three others: `v16`); the update's first start copies the first one. The settings say so before the update is added
  or removed. The launcher works on `<saves>` as a whole: backups, Restore, Export, Import and Uninstall cover both folders,
  and changing the version touches none.
- INSTALL and the **Use HD textures** switch pass `--iso <folder>` and `--update <folder>` to the builder. The game's logo, scenes and portraits are read from
  the folder at the check, as from an Xbox 360 disc.
- Uninstalling never deletes a game's folder nor an update's: both are protected as disc images are.
- Tests: `WiiUChecks` (`tests/wiiu_checks.h`, invented folders), alone with `ArkeyanLauncherTest --wiiu <scratch folder>`.

### Battlegrounds and Lost Islands (Android)

- Game IDs and settings sections: `battlegrounds`, `lostislands`; built executables: `Skylanders Battlegrounds`,
  `Skylanders Lost Islands` (plus `.app` or `.exe`).
- The player gives an `.xapk`, a zip of the game's `.apk` and its data file (`.obb`), or the `.apk` with the `.obb` beside it.
  Only the original version is accepted (Battlegrounds 1.3.3, Lost Islands 2.0.2): `AndroidRelease` in `src/launcher/launcher_games.cpp` holds the SHA-256 of
  both files. A phone game is a row of that table: `src/launcher/android_package.{h,cpp}` names none.
- `CheckGameSource` hashes the `.apk` (install identity `apk-<SHA-256>`) and looks for the data file. Another release, known
  by the package name in its files' names, is `WrongVersion`; a phone game offered to another game's page is `WrongGame`.
  The image check then hashes the data file: the version's number when it is the original, "This file is damaged." when not.
- INSTALL is the same as the other games', with `--iso <file>`. Its checklist has no shader and no movie step. The built
  game holds a copy of its data; the original file is still asked for at each start, as a disc image is.
- It starts **without arguments**, with `ARKEYAN_SETTINGS` and `ARKEYAN_LANGUAGE`. It offers Fullscreen, Volume, Language
  (English, French, German, Spanish, Italian), its file, Saves and Repair. No online play, portable export, copied game data,
  figures or controller choice: it is played with the mouse, or with any controller, whose left stick or directions move a
  pointer; A (cross) presses and B (circle) goes back.
- Its logo and its title screen's background are read from the data file at the check (`resources/games/<id>/art.json`,
  `androidpackage::ReadData`); a data file compressed inside its `.xapk` gives none.
- On Android the kit builds Battlegrounds on the phone, as the other games, into its own app (`org.arkeyan.game.battlegrounds`),
  which reads the built game from the games folder (`ARKEYAN_GAMES_DIR`), is played sideways and full screen, and is played
  with the fingers. Lost Islands and Cloud Patrol are built the same way; Cloud Patrol's C# is compiled by the game itself,
  installed once for it (the launcher's first install prompt), before the finished game is installed.
- Tests: `AndroidPackageChecks` (`tests/android_package_checks.h`, invented packages), alone with
  `ArkeyanLauncherTest --android-packages <scratch folder>`; `ARKEYAN_LAUNCHER_TEST_GAMETABS=<id>` captures its
  settings.

### SuperChargers Racing (Wii)

- Game ID and settings section: `racing`; title and built executable: `Skylanders SuperChargers Racing` (plus `.app` on
  macOS or `.exe` on Windows). The supported disc ID is `SKNP52` (Europe). Another Racing region is reported as an
  unsupported edition; offering an Xbox disc for Racing, or Racing's RVZ for an Xbox game, reports the wrong game.
- The launcher reads at most `0xD8` bytes: `RVZ\x01`, the second header's Wii disc type and its uncompressed `0x80`-byte
  disc-header copy at file offset `0x58`. It reads the six-character ID there and checks the Wii signature. No RVZ
  decompression or Xbox executable reading is involved. The layout follows the public
  [WIA and RVZ format description](https://github.com/dolphin-emu/dolphin/blob/master/docs/WiaAndRvz.md).
  This identifies the disc edition; the image check then reads the whole disc (see "Image check").
- INSTALL uses the same kit selection and `Arkeyan-Builder --iso <disc.rvz> --out <game folder> --kit <kit>`, progress,
  failure, retry and `@done` handling. The kit must list `racing` in `kit.txt`. The install identity is `rvz-SKNP52`
  (`[install.rvz-SKNP52]`), rather than an XEX hash. The launcher remembers the image in `[racing] iso=`.
- The built app starts **without arguments**, with `ARKEYAN_SETTINGS` pointing to the saved settings. The original RVZ
  remains required. The built game lives in `<data>/Racing/`, or `<games folder>/Racing/`; player data stays in
  `<data>/Racing/`. Saves and `nand/` live in `Racing/saves/`, under the active profile when selected, or under
  `ARKEYAN_SAVE_DIR` when overridden. The virtual portal's seats are written to that saves folder's `portal.txt`.
- Racing's settings offer Language, Disc, Saves and Game. Its language is the console's: the launcher offers the six
  languages of its disc a Wii console has (`StoredDiscLanguages`) and passes the choice as `ARKEYAN_LANGUAGE`, which
  the game writes into the console's settings. Xbox video, keys, audio, voice and online settings, XEX metadata,
  achievements extraction, copied game data, portable exports and HD textures are skipped or hidden.
  The shared collection and portal pages remain available, using SuperChargers' figure compatibility and seats,
  including the Wii vehicles.
- Racing uses SuperChargers' colours but never its pictures. Its logo (at the disc check) and its scenes (its races'
  loading screens, one at random on its game page as for the other games; read right after) come from its own disc,
  read by the launcher as an Xbox disc's, so before any kit is there: `src/shared/vfs.cpp` opens the RVZ
  (`src/shared/disc/`, zstd for its groups) and `src/shared/art/pkz.cpp` decodes the textures that
  `resources/games/racing/art.json` names. Until then the card and the game page write its name and the game page keeps
  the drawn sky. Its figures' portraits are read at the same disc check, before INSTALL: the textures
  `resources/collection/catalogue.json` names for `racing` (342 toys and variants, `ICON_Portrait_*_DA` of
  `FrontScreen.pkz`) go to `<data>/Racing/portraits/`. Its menu music is still missing; its app icon, as an Xbox game's, comes from the
  kit's Arkeyan-Builder (0.10.0 kits). No game art is shipped. Gameplay and a real Racing kit install
  still need validation with the player's disc on each supported system.
- Synthetic coverage lives in `RacingChecks` in `tests/launcher_test.cpp`: header bounds and malformed data, supported
  and unsupported IDs, cross-platform refusal, registry, collection, settings, paths, builder success/failure and a
  subprocess that verifies an argument-free launch; with `ARKEYAN_LAUNCHER_TEST_RACING_RVZ` (the player's disc, read only), its logo,
  its scenes and its image check. `ARKEYAN_LAUNCHER_TEST_GAMETABS=racing` captures the three settings
  pages; the pad walk includes Racing's Play, Disc, Saves and Game pages.

### Xbox 360 installation

The sidebar lists the three games as playable. Each has its own folder in the data folder (`SSA/`, `Giants/`, `SwapForce/`,
the name `datadir::GameFolderName` gives), its own remembered disc (`[ssa] iso=`, `[giants] iso=`, `[swapforce] iso=`), its own
built game and its own install log; **one kit builds them all** (`kit.txt` `games=ssa,giants,swapforce`; a kit that does not
list Swap Force makes the launcher fetch the right one first, as for Giants).

- Clicking the other game switches the window to it in place, with that game's state kept in a slot (docs/launcher_ui.md); the
  choice is kept as `[launcher] game=` so the launcher starts on the game last shown. Code: `App::SelectGame` and `PollSlots`,
  `RunLauncherWindow(..., played)`, `SetActiveGame()` in `game_install.cpp` (the folder helpers answer for the active game, which
  the launcher sets to each slot's game while it polls that slot).
- The disc check is per game: the table in `src/launcher/launcher_games.cpp` (title ID, SHA-256 of `default.xex`). A Giants
  disc dropped on Spyro's Adventure says it is another game, and the other way round. The name and icon on the game page come
  from the disc's own XDBF, as for SSA.
- INSTALL runs the same Arkeyan-Builder with the disc; **Arkeyan-Builder finds the game itself** from `default.xex`'s SHA-256
  (forge `docs/release/launcher/kit_contract.md`, "Several games in one kit"). The built apps use the titles
  `Skylanders Spyro's Adventure`, `Skylanders Giants`, `Skylanders Swap Force` and `Skylanders Trap Team`
  (plus `.app` on macOS or `.exe` on Windows). `GameInfo::runtime` gives the new name and `legacyRuntime` gives
  `SSARecomp`, `SGRecomp`, `SSFRecomp` or `TTRecomp`. Both names are found beside the launcher; recorded 0.8.0, 0.6.1
  and beta install paths keep working. A valid recorded path wins; if it was renamed, the matching sibling with the
  other name is tried. Bundle paths and paths to their executables both work. No reinstall is needed.
  Arkeyan-Builder removes the old executable or bundle only after a successful rebuild and signing. Existing shortcuts
  still open the launcher with the game id, so their destination stays valid after the rename.
  Each game logs to `Arkeyan.log` in its own folder (`SSARecomp.log` for a game built by a kit up to 0.7.2; the launcher reads
  either).
- One disc-derived icon family is generated by Arkeyan-Builder for every game: a transparent square, centred cropped logo,
  margin 1/24, with the title icon fitted by the same rule if the logo cannot be read. `game_icon.png` is 512 px;
  `game_icon.ico` contains 16, 24, 32, 48, 64, 128 and 256 px, and `game_icon.icns` contains 16 through 1024 px
  including Retina entries. Desktop shortcuts reuse the installed ICO/ICNS bytes and PNG, so they match the app,
  window, taskbar and Dock. Existing installs with only a PNG keep their old fallback until rebuilt.
  No art comes with the launcher or kit. If the disc has no readable logo or icon, Arkeyan-Builder logs why defaults apply.
  Linux builds also include `game.desktop`, with the title and safely quoted executable path.
  All formats are generated on every host; actual desktop rendering still needs a check on each OS.

- The Giants install is about 15 minutes (4443 shaders to translate instead of 1118): `InstallMinutesFor()`. Measured with kit 0.5.0 on an M1 Pro: SSA 193 s, Giants 563 s (the second shader pass is incremental since 0.5.0).
- The shared figure collection serves all three games (the catalogue already holds all six games' toys).
- Swap Force's disc is "Skylanders - Swap Force (USA, Australia) (En,Fr)": English and French (its Language tab lists the
  languages the disc holds). The install estimate shown is the generic one (`InstallMinutes`); only Giants has its own figure.
- Verify: `ArkeyanLauncherTest <spyro iso> <scratch>` checks the table and folders; with `ARKEYAN_LAUNCHER_TEST_GIANTS_ISO=<giants iso>` it
  also checks that each disc is accepted by its own game and refused by the other; `ARKEYAN_LAUNCHER_TEST_SWAPFORCE_ISO=<swap force iso>`
  adds the Swap Force disc (accepted by its game, refused by the others, its pictures and portraits read into `SwapForce/`). End to end: see "Testing without the kit".

## Where things are

| What | Where |
| --- | --- |
| The kit | `ARKEYAN_LAUNCHER_KIT`, else `[launcher] kit=` in `launcher.ini`, else next to the launcher (next to the `.app` on macOS): `skylanders-kit/`, `ssa-kit/`, `kit/`, or a folder whose name starts with `skylanders-kit` or `ssa-kit` (an unzipped `skylanders-kit-windows-x64`), else the newest `kit/<release tag>/` Arkeyan Launcher downloaded into its data folder. A downloaded kit from a newer release than the one next to the launcher (by its `kit.txt` `version=`), or the only one that builds the game, wins over it. It must hold `Arkeyan-Builder` (`Arkeyan-Builder.exe`), or `SSABuild` (`SSABuild.exe`) in a kit made for 0.4.x launchers. |
| The kit's version | `build=` (else `version=`) in the kit's `kit.txt`, else Arkeyan-Builder's size and date |
| What the kit builds, its release | `games=` in `kit.txt` (none: `ssa`); its release is the `kit/<tag>/` folder it was downloaded to, else `version=` |
| The built game | `<data>/SSA`, or `<games folder>/SSA` when the Games folder is set (see below). Never next to the ISO. |
| What was built | `[install.<sha256>]` in `launcher.ini`: `runtime=` (the `@done` path), `kit=` (the kit version it was built with) |

Which runtime PLAY starts: `ARKEYAN_LAUNCHER_RUNTIME`, else the game built for this disc, else `[launcher] runtime=`, else
the current or legacy runtime name for that game next to the launcher. A runtime set up by hand (the last two) also hides INSTALL.

### One data folder, "Arkeyan"

The launcher, the game and Arkeyan-Builder keep everything under one root per OS, chosen by the shared `datadir` helper
(`src/shared/collection/datadir.{h,cpp}`, copied from ArkeyanRecomp by `tools/sync_collection.sh`):

| OS | Root |
| --- | --- |
| Windows | `%APPDATA%\Arkeyan` (everything, the built game and the compiler too) |
| macOS | `~/Library/Application Support/Arkeyan` |
| Linux | `$XDG_DATA_HOME/Arkeyan`, by default `~/.local/share/Arkeyan` |

Before 0.10.0 the folder was named "Skylanders". At its first start the launcher renames it "Arkeyan", whole, and the
paths in `launcher.ini` follow (`datadir::MigrateOnce`, logged in `logs/migration.log`); while the rename fails (a file
in use on Windows) "Skylanders" stays the data folder (`datadir::DefaultRoot`) and the next start tries again. Every game
the launcher starts gets the folder in `ARKEYAN_DATA` and `SKYLANDERS_DATA` (`CreateGameEnvironment`), so a game built
by an older kit, which knows only "Skylanders", uses it too.

| Inside the root | What |
| --- | --- |
| `Collection/` | the figures, shared by every game |
| `launcher.ini` | the settings shared by the launcher and the games |
| `kit/<release tag>/` | the kits the launcher downloaded |
| `toolchains/` | the compiler Arkeyan-Builder downloads (Windows) |
| `logs/` | `arkeyan-game.log` (+ `.prev.log`; `skylauncher-game.log` before 0.10.0) and `migration.log` |
| `SSA/` | the built game (`Skylanders Spyro's Adventure.app` / `Skylanders Spyro's Adventure.exe`, `game_icon.*`, `fonts/`, `files.sha256`), `textures-hd/`, `languages/` and `gamedata/` unless the Games folder is set; `install.log` + `install.prev.log`, `install-logs/`, `layout.txt`, and its data: `saves/`, `saves-backup/`, `pipelines.bin`, `portal.txt`, `achievements.txt`, `playtime.txt`, `figures/`, `portraits/`, `launcher-cache/`, `textures/`, `textures-dump/`, `SSARecomp.log` (+ `.prev.log`). Giants has its own folder, `Giants/`, with the same layout (`Skylanders Giants.app` / `Skylanders Giants.exe`). |

### Games folder

Settings > Launcher > **Games folder** (`[launcher] games=`, hidden in portable mode) puts the big rebuildable files of every
game on another drive: `<games folder>/<Game>` holds the built game (what `--out` builds: the runtime or its `.app`, the
icons, `THIRD_PARTY_NOTICES.md`, `fonts/`, `files.sha256`, the build's work folder), `textures-hd/`, `languages/` and `gamedata/`.
Everything else stays in `<data>/<Game>` (table above): saves, settings, figures, portraits, logs, `install.log`,
`install-logs/`, `layout.txt`, `textures/`, `textures-dump/`; the kits and `launcher.ini` stay in the data folder. Empty is
today's layout. The launcher sets `ARKEYAN_GAMES_DIR` for itself, Arkeyan-Builder and the games it starts
(`ApplyGamesFolder`); `datadir::GameFiles` (shared) answers `<ARKEYAN_GAMES_DIR>/<Game>` for the game and the builder.
`GameFilesFolder` and `GameDataFolder` (`game_install.h`) are the two sides in the launcher.

- **Choosing a folder moves the games** (`src/launcher/games_folder.{h,cpp}`, the window's part `ui/games_folder_page.cpp`),
  with a bar and Stop; nothing is rebuilt. Disabled while a game runs, installs, makes its HD textures, checks a disc or
  exports a portable copy. Refused: a folder that is missing or read-only, inside a game's folder (either side) or inside
  the downloaded kits (`gamesfolder::Check`). The data folder itself means the default. Free space is checked first for
  what must be copied. Each entry is renamed when both places are on one volume, else copied, flushed to the
  drive, checked byte for byte, and only then deleted (like `datadir::Migrate`); every entry is staged as
  `.<name>.moving` beside its place until all are there, so a stop or a failure renames back what moved and deletes the copies: the old place keeps everything. A rename
  that fails is tried again for a second (a scanner can hold a file), and the old copies go only once every entry has
  its own name. Then every path of `launcher.ini` into a moved entry (`[install.<sha256>] runtime=`, `[<game>] iso=` of
  the copied game data) is rewritten and `games=` saved (`gamesfolder::Record`). A game's emptied folder in the old games
  folder goes.
- **On Android**, **Choose...** lists the device and its SD cards instead of opening a folder dialog
  ([android.md](android.md), "Games on an SD card"). `ARKEYAN_LAUNCHER_TEST_VOLUMES` (`<path><tab><name>` lines) shows that
  list on a computer, for the tests.
- **Older builds**: a game built by a kit before 0.9.9 reads `textures-hd/` and `gamedata/` in the data folder only. A
  build records `[install.<sha256>] games_folder=1` when its kit's builder reads `ARKEYAN_GAMES_DIR` (`InstallKit::gamesFolder`);
  without it, a move leaves those two in place, the launcher keeps looking for them there (`GameFileOf`), and the HD step
  alone is started with an empty `ARKEYAN_GAMES_DIR`.
- **A missing folder** (an unplugged drive, a deleted folder) at Play or Install: a dialog says "The games folder isn't
  there. Plug in the drive, or choose another folder." with **Retry** and **Use default** (the setting goes; the games on
  the drive are not touched). The builder, the HD step and the game data copy refuse to start while it is missing
  (`GamesFolderMissing`), so nothing is ever built in its place on the system's disk.

**Environment variables.** The launcher reads `ARKEYAN_LAUNCHER_<X>` (its own: `ARKEYAN_LAUNCHER_DATA`, `ARKEYAN_LAUNCHER_INI`, `ARKEYAN_LAUNCHER_KIT`...)
and `ARKEYAN_<X>` (shared with the games and Arkeyan-Builder: `ARKEYAN_COLLECTION`, `ARKEYAN_SAVE_DIR`, `ARKEYAN_SETTINGS`...), then the names of earlier
versions (`SKY_LAUNCHER_<X>`, `SKYLAUNCHER_<X>`, `SSA_LAUNCHER_<X>`, `SKY_<X>`, `SSA_<X>`; `SKYLANDERS_DATA` for `ARKEYAN_DATA`), so
every old script keeps working; a variable that is set wins over the older names (`src/shared/env.h`). A game the launcher starts gets
every name of each variable that is set (`CreateGameEnvironment`: the launcher's own environment is not changed): a game built by a kit
before 0.10.0 reads only the `SKY_` names, an older one the `SSA_` names.

On Linux the game also gets the system's library path, not Steam's: a launcher added to Steam as a non-Steam game and
started in Game Mode carries Steam's runtime libraries in `LD_LIBRARY_PATH`, which the game's display drivers loaded
instead of the system's, so no video driver started (issue #22). `GameLibraryPath`: Steam's saved
`SYSTEM_LD_LIBRARY_PATH` when set, else the path without its `steam-runtime` and `ubuntu12_*` folders; empty: unset.

**Shaders on macOS** (issue #962). No Xcode is needed: Arkeyan-Builder downloads zig as on Linux, and macOS itself compiles
the game's shaders, in the install's last step. macOS forgets them at each of its updates, so the launcher has every game
compile them again when it opens, and after a move of the games folder: macOS keeps them for the app's path
(`shader_prepare.h`): `<game> --prepare-shaders`, one game after the other, without a
window, stopped while a game runs or installs. The game's page says how far it is. PLAY before the end puts that game first
and starts it when it is ready. The macOS a game was prepared for is `macos=` in its `[install.<sha256>]` (`sysctl
kern.osversion`); a build without the key is from an older kit and needs nothing. A game started without the launcher
prepares its shaders itself, with a message in its window.

`ARKEYAN_DATA` replaces the root (tests). **Portable mode**: a file `portable.txt` next to the launcher (on macOS next to the `.app`) makes `<that folder>/data` the root; `datadir::ApplyPortable()` sets `ARKEYAN_DATA` to it at the start of `main`, so the games the launcher starts inherit it and no older folder is migrated. `ARKEYAN_LAUNCHER_DATA` still replaces the launcher's part of it
(the game folder, the kits, the logs). The launcher settings (the gear) > Launcher > **Show in folder** opens the root, and each game's settings > Game > Folders > **Game files** opens its own folder.

**Save backups.** The game's settings > Saves lists the backups the game keeps of its saves (`SSA/saves-backup/<time>/`, see
ArkeyanRuntime's `docs/settings.md`): date, time and size, newest first. **Restore** (held a second) first keeps the saves the player has now
as a backup of its own, then copies the chosen one back byte for byte; when that first copy fails (a full disk, an unreadable save), it stops and overwrites nothing. It is refused while the game runs: the game holds
`SSA/saves-backup/game.lock` with its process id while it plays, and a marker a crash left behind is dropped once that
process is gone. The game also holds a lock of the system on `SSA/saves-backup/saves.lock` (`savebackup::SavesLock`) from
its start to its end, and a restore, an import or an export holds it for the whole operation: a game started meanwhile
stops at once ("... is already running"), and a restore, import or export started while it is held is refused. The code is the shared library's `save_backup.{h,cpp}` (`src/shared/collection/`, synced from
ArkeyanRecomp by `tools/sync_collection.sh`), so the game and the launcher agree on the folder, the names and the rotation
(the last 10, plus one per day for 7 days). Restoring a backup an import made also puts back the achievements and play time it holds.

**Export and import saves.** The game's settings > Saves has **Export...** and **Import...** (held a second); the Profiles dialog has
the same for every game of the active profile (**All saves**). The file is a zip (`src/launcher/save_transfer.{h,cpp}`):
`arkeyan-saves.ini` (`format=1`, the profile's Xbox id `xuid=`, `games=` the ids), then for each game `<id>/saves/...` (its saves folder,
Racing's NAND included), `<id>/achievements.txt` and `<id>/playtime.txt`; never the backups, the portal seats or the figures. A game with
nothing to export is left out. An import makes each game's saves exactly the file's (a save the file does not hold goes too) and replaces
its achievements and play time, after keeping the current ones as a backup (`savebackup::ImportSaves`, progress files under `.progress/`);
a game's settings take only that game from an all-games file, and the Profiles dialog takes every game in the file, installed or not,
leaving the others alone. Export and import are refused while one of the games concerned runs (an import of several games then changes
nothing). The file is unpacked first into the launcher's `saves-import/` folder, removed afterwards: only regular files under a known
game's `saves/` and its two progress files, never a link or a name leaving the folder, at most 512 MB in all. A file from another profile
or computer (another `xuid`) is imported too, with a warning: a game that keeps the Xbox id inside its saves may not open them, and the
latest backup undoes the import. A newer `format` is refused.

**Moving from the older layout.** Before 0.3.1 the data was in `<roaming>/SSARecomp/` (and its nested `SSARecomp/`),
in `Skylauncher/` (`games/<sha256>/`, `kit/`; `%LOCALAPPDATA%\Skylauncher` on Windows) and, on Windows,
`%LOCALAPPDATA%\SSARecomp\toolchains`. The first start of the new launcher **or** the new game moves them (`datadir::MigrateOnce`):
entries are renamed one by one; nothing is overwritten or deleted (a taken name keeps the moved entry as
`<name>.old-<time>`); a failed rename is copied, checked, then deleted, else left for the next start; an old folder is
removed only once empty; `launcher.ini` paths into a moved folder are rewritten (the ISO's stays); everything is logged
in `logs/migration.log`. The full table and rules: ArkeyanRuntime's `docs/settings.md`. A run with `ARKEYAN_DATA`,
`ARKEYAN_LAUNCHER_DATA`, `ARKEYAN_LAUNCHER_INI`, `ARKEYAN_SETTINGS`, `ARKEYAN_SAVE_DIR` or `ARKEYAN_COLLECTION` set never migrates.

**Older builds.** A game built by a kit up to 0.3.0 still uses the older folders, which the migration emptied. Installs
from 0.3.1 on leave `layout.txt` in the game folder. When PLAY starts a game under `SSA/` without it, the launcher points
it at the new places through variables that build already reads: `ARKEYAN_LAUNCHER_INI` (the root's `launcher.ini`),
`ARKEYAN_SAVE_DIR` (`SSA/saves`; that build also keeps `pipelines.bin` and `portal.txt` there), `ARKEYAN_LOG` and
`ARKEYAN_PORTRAITS`. A `launcher-cache` it makes again in the old folder is dropped at the next start. UPDATE
rebuilds it with the new kit and ends this.

### Delete data, uninstall

Each game's settings > **Game** tab (the Settings button on the game's Play page) has the buttons below. They act on that game
only, in its folder (`<root>/SSA`, `<root>/Giants` or `<root>/SwapForce`); the shared `Collection/`, the other game, the kits and the launcher's
`launcher.ini` are never touched. All of them are **refused while the game runs** (`saves-backup/game.lock`, the same marker
Restore uses) and **disabled while the game installs**. The sizes shown next to them are measured when the tab opens.

| Button | Goes | Stays |
| --- | --- | --- |
| **Clear caches** (plain button) | `pipelines.bin` (shader cache), `launcher-cache/` (the disc's art), `portraits/`, the game's `*.log` | everything else: the saves too |
| **Delete saves and data** (held a second) | the saves (`saves/`, or `ARKEYAN_SAVE_DIR`), `saves-backup/`, `portal.txt` (the seats of the next session), `achievements.txt` and `playtime.txt` (the unlocked achievements and the play time: they go with the saves), and the caches above | the built game, the disc image, the settings in `launcher.ini`, `textures/`, `figures/`, the shared figure collection |
| **Remove game** (held a second) | the built game (the game’s `.app` or `.exe`, its libraries and shaders), `install.log` and `install-logs/`, `pipelines.bin`, the game's logs, `textures-hd/`, `languages/`, in the data folder and in the Games folder (whose `<Game>` folder goes once empty); and `[install.<sha256>]` in `launcher.ini`, so the Play page offers INSTALL again | the saves and their backups, `portal.txt`, `achievements.txt`, `playtime.txt`, `textures/`, `figures/`, `launcher-cache/`, `portraits/`, the disc image (any `.iso`, `.xiso` or `.rvz`, or the file the settings name, and a folder holding one), the settings |
| **Reinstall** (held a second) | nothing is deleted: Arkeyan-Builder builds again (incremental) | all of it |

After an uninstall the disc is still known, so INSTALL builds the game again and the saves are where they were. To remove
everything the launcher keeps for a game, uninstall, then delete saves and data, then delete the game's folder by hand; to remove everything of every game
and the launcher, see "Uninstall everything" below.
**Remove** (Disc tab) only makes the launcher forget the image (`[<game>] iso=` goes): the file is not touched.
The copied game data (`<Game>/gamedata/`, "Copy files" in the Disc tab, `docs/launcher_ui.md` "Game data") is kept by **Uninstall** and
untouched by the two delete buttons, like the disc image: only **Remove the copy** (Disc tab) deletes it, and the disc image comes back.
The code is `src/launcher/game_settings.{h,cpp}` (no UI; `ArkeyanLauncherTest` runs it on scratch folders, `tests/settings_test.cpp`).

### Uninstall everything

Settings (the gear) > Launcher > **Remove Arkeyan Launcher** > **Uninstall everything...** (`docs/launcher_ui.md`, "Uninstall everything") removes what
Arkeyan Launcher and the games put on the machine, after a list with sizes and a held button. The code is `src/launcher/uninstall.{h,cpp}` (no UI:
a **plan** that only measures, then the run), the window is `ui/uninstall_page.cpp`.

| Goes | What it is |
| --- | --- |
| Games | each game's folder (`SSA/`, `Giants/`, `SwapForce/`) but the player's data below: the built game, its install logs, `layout.txt`, the shortcut icon; and each game's folder in the Games folder (the built game, `textures-hd/`, `languages/`) |
| Game data copies | `<Game>/gamedata/`, in the data folder or the Games folder |
| Game tools | `kit/` and `toolchains/` |
| Caches and logs | `pipelines.bin`, `launcher-cache/`, `portraits/`, the games' `*.log`, `logs/` |
| Settings | `launcher.ini` (the remembered discs go with it) |
| Desktop shortcuts | the `<Game>.app`, `.lnk` or `.desktop` the launcher made, only if it holds `--game` |
| Arkeyan Launcher | the `.app` (macOS), the `.exe` (Windows), the AppImage (Linux), and the `.old` an update left beside it |
| **Only with the box "Also delete my saves and my figures"** | the saves (`saves/`, `saves-backup/`, `portal.txt`), the games' `figures/` and `textures/`, and the collection: the figures (`.sky`, `.bin`, `.dmp`), `.lock`, `collection.json`, `last_edit`, `backups/` and `trash/` |

**What is never removed**: the disc images (a path `[<game>] iso=` remembers, and any `.iso` / `.xiso` / `.rvz` / `.wua` / `.xapk` file, wherever it is, even in a game's folder:
the folder stays around it and the result says so); a game the player moved out of its folder (the settings' `[install.*] runtime=` is outside the games'
folders: said, not touched); other files in the data folder or in the figure folder (said as "Other files in the figures folder stay"); the
older-layout folders of before 0.3.1, which the first start moved (`datadir::MigrateOnce`); the data folder itself unless it is empty at the end;
in the Games folder, anything that is not in a game's `<Game>` folder (the list names the folder: "The games in Games go too; your other files there
stay."), and the Games folder itself unless it is empty at the end. A Games folder that fails the path rules below (the home folder, a link...) is left.

**Safety, because it deletes** (all in `uninstall.cpp`, and checked again at run time, so a plan cannot be forged):
- Targets come only from the `Environment`: the data root (`datadir::Root()`), Arkeyan Launcher's data folder (`ARKEYAN_LAUNCHER_DATA`), each game's folder
  and its folder in the Games folder (`gamesFolder`, `GameEntry::files`: strictly inside it, never holding the data folders),
  the shared figure folder, the settings file, the Desktop shortcuts and the launcher. Nothing is searched for.
- A path must be absolute, without `..`, not the filesystem root nor a folder straight under it, not the home folder nor a folder that holds it, not a
  link, and strictly inside the data root or the launcher's data folder (links resolved). The figure folder and the settings file may be
  elsewhere only because the environment names them (`ARKEYAN_COLLECTION`, `ARKEYAN_LAUNCHER_INI`). A data folder that fails refuses everything.
  Saves kept elsewhere (`ARKEYAN_SAVE_DIR`) are not ours: left, and said.
- Inside a game's folder a link goes as a link and is never followed; the figure folder is cleaned by name only (its links stay).
- A game that runs (`saves-backup/game.lock`) or a figure on a running portal stops everything; so does an install or a disc check in the window.

**The launcher itself** is the last step, done after the window has quit by a small helper the launcher starts (`StartScheduled`; the command is
`ScheduleCommand`, pure and tested): it waits for the launcher's process to end (a minute at most), then
- **macOS**: `/bin/sh` moves the `.app` (and its `.old`) into `~/.Trash`, with a free name ("Arkeyan Launcher 1.app") when one is taken. The `.app` must be a
  bundle (`Contents/MacOS`) whose folder is writable (the same rule as updates; run from a disk image it cannot be moved: the result says to delete it by hand);
- **Windows**: a hidden `powershell.exe` (`-EncodedCommand`, so no quoting) waits for the process, then deletes the `.exe` and its `.old`, retrying for 20 s
  (an exe cannot delete itself while it runs);
- **Linux**: `/bin/sh` deletes the AppImage (`$APPIMAGE`) and its `.old`. A launcher started another way (a build folder) has no path to remove: the result
  says to delete it by hand.
A launcher path that is not of this system's kind (not a `.app`, not an `.exe`), a link, a disc image, inside the data folder or in a system folder
(Linux) is refused: `PlanLauncherRemoval`. When the rest could not run (a game plays) the helper is not started.

**Tests** (`tests/uninstall_test.cpp`, in `ArkeyanLauncherTest`; `ARKEYAN_LAUNCHER_TEST_UNINSTALL_ONLY=1` runs only them): scratch trees with each system's
layout (the paths are pure; the data folder of each system, the shortcut names); the plan with exact sizes and nothing touched; the run without and with
the tick; disc images, links, the player's own files kept; unsafe roots (`/`, a folder under it, home, a folder holding it, relative, `..`), a forged plan,
a moved game, a game running; the launcher removal's refusals per system; the commands (Windows decoded back from its encoding); and the macOS and Linux
helper scripts **run for real** on a dummy bundle or file copied into the scratch folder, with a scratch Trash, on a process that is already gone and on one
that is still running. The real launcher, the real Trash and the real data folders are never named: `ThisMachine` ignores the real launcher while any of
`ARKEYAN_DATA`, `ARKEYAN_LAUNCHER_DATA`, `ARKEYAN_LAUNCHER_INI` or `ARKEYAN_COLLECTION` is set, and takes a dummy only from `ARKEYAN_LAUNCHER_UNINSTALL_SELF` (on
macOS together with `ARKEYAN_LAUNCHER_UNINSTALL_TRASH`).

### Housekeeping

After a **successful** install: `arkeyan-work/` (or `ssabuild-work/` from an older kit; 2-3 GB) is deleted and its `logs/` kept as `install-logs/` in the game's data folder (an update
therefore rebuilds everything); the kits in `kit/` older than the one that built the game are deleted, unless another
install or HD texture job still runs (it may use one: they go after a later install); a compiler archive
(`toolchains/*.zip`) whose extracted copy is ready is deleted. A kit never changes under a build: the launcher's update
and a kit's Repair wait for installs and HD textures, which wait for a Repair or a downgrade (a notification says so).
Each log keeps one previous run (`.prev.log`). The art
cache `<Game>/launcher-cache` holds three pictures (logo, background, title icon; `docs/launcher_ui.md`, "Disc art") and the
achievements' list with their pictures (`achievements/`, "Achievements and play time"), and the menu theme the kit's `Arkeyan-Builder --menu-music` decoded (`menu_music.wav`, "Game music"); it needs no trimming; the per-title folders of older launchers in it are removed at the next disc check.

### File check

An antivirus can quarantine or "clean" a file of the kit (an ML false positive on `Arkeyan-Builder.exe` was seen on Windows) or
of an installed game. The kit zip is verified against `SHA256SUMS` when it is downloaded, but nothing looked at the files once
extracted, and the next build then failed in an unclear way. Since 0.8.1 the launcher checks them:

- **The lists.** A kit carries `files.sha256` (every other file of the kit with its SHA-256, as `shasum -a 256` prints it,
  relative paths with `/`, written by the kit's build). When an install ends the launcher writes the game folder's own
  `files.sha256`: the runtime (on macOS its whole `.app`), and next to it `fonts/`, `THIRD_PARTY_NOTICES.md`, `game_icon.*` and
  `game.desktop` (`InstalledGameFiles`). Saves, settings, caches and logs are in no list. A kit or a game from before 0.8.1 has
  no list and is not checked.
- **At every start**, on a thread (the window opens at once): the kit each enabled game would use and every game's folder
  (`IntegrityCheck`, `src/launcher/integrity.h`). Hashing everything takes about 2 s on an M1 (a macOS kit and four games,
  919 files, 379 MB), so each check also writes `files.sha256.verified` next to the list: a file whose size and modification
  time are still the ones recorded for the same listed hash is not read again (7 ms for the same 919 files). A file an
  antivirus removed is missing; one it rewrote has a new time and is read again. A file changed with its size and time put
  back is not seen. The launcher's log has one line: `file check: <files>, <read> (<MB>) in <s>, <n> with a problem`.
- **What the player sees**: a dialog, "Files missing or changed", naming the first file (and how many others), saying that an
  antivirus often does this (restore it from the quarantine, or add an exclusion for the folder, whose path is shown, with
  **Open the folder**), and **Repair**. Close leaves it until the next start.
- **Repair** of a kit downloads its release's kit again (the release of its `kit/<tag>/` folder, else of its `kit.txt`'s
  `version=`, else the launcher's own) and unpacks it over the damaged kit, in its place (`DownloadKit`'s `into`), then checks
  again. A kit the player chose (`ARKEYAN_LAUNCHER_KIT`, `[launcher] kit=`) has no Repair: the dialog says to restore the file.
  Repair of a game removes its changed files and runs the game's INSTALL, as UPDATE does; it needs the game's disc (else a
  notification says so).
- **Before an install** the kit is checked again (quick, with the record): a damaged kit blocks INSTALL and shows the same
  dialog instead of a build that fails.
- **Before an install: the graphics card** (Windows; `gpu_check.{h,cpp}`, `ui/gpu_warning.cpp`). The console games need Direct3D 12
  (a hardware adapter, feature level 11_0, `ID3D12Device8`, shader model 6.0) or a Vulkan device. When the device has neither,
  INSTALL first shows "The game can't run on this device" with the card's name, **Install anyway** and **Cancel**: a warning, never
  a block, since a game installed here can be exported to another device. **Install anyway** holds until the launcher closes; an
  update is never held; the phone games (OpenGL) are not concerned. The launcher asks from a second copy of itself
  (`--gpu-check`, 10 seconds at most, in the background once a game's page shows INSTALL): a driver that crashes or hangs there, or a check that can't start, means no warning.
  `--prepare` does not check. Tests: `ARKEYAN_LAUNCHER_TEST_GPU=<card>` shows the warning on any system,
  `ARKEYAN_LAUNCHER_NO_GPU_CHECK=1` skips the check.
- **The builder itself taken**: a folder with a `files.sha256` is a kit even without `Arkeyan-Builder` (`KitIn`), and a
  downloaded zip with one is unpacked even if the antivirus removed the builder as it was extracted (`HoldsBuilder`): the
  check then names `Arkeyan-Builder.exe` instead of "no kit" or "The download isn't a game kit". When a Repair's new copy is
  taken again, the dialog comes back (no "repaired" notification): the folder needs the exclusion.
- **A zip's budget** (`ExtractZip`, kits and the macOS update): before anything is written, a zip past 20 000 entries,
  1 GiB for one file, 4 GiB in all, or with two names one file apart on a disk that ignores case is "damaged"; one that
  does not fit in the free space (plus 64 MiB) says "Not enough space". Today's kits: at most ~5000 entries, 300 MB.
- **Test**: `ARKEYAN_LAUNCHER_TEST_KIT_ONLY=1 ArkeyanLauncherTest <spyro iso> <scratch>` runs `InstalledFilesChecks` and the
  `integrity` case of the kit flow (`App::TestIntegrityScript`): a kit next to the launcher that lost its `Arkeyan-Builder` is named at
  start, INSTALL is blocked, Repair unpacks the fake release's kit over it, the install writes the game's list, a changed game
  file is named at the next check and Repair builds the game again. The list format and the checker have their own tests in the
  forge (`ArkeyanFileListTest`; `src/shared/collection/file_list.*` is a copy).

### Image check

The disc check reads `default.xex` only, so a damaged image can pass it and then stop a game at its loading screen (issue
#64: Spyro's Adventure's intro movies failed to open, a fresh copy of the same disc played). Once a disc is verified, the
launcher reads every file of it and compares them with a good copy of the same edition (issue #73). A damaged image is never
installed.
- **What is compared**: the disc's files, not the image file (`disccheck::ComputeDigest`, `src/launcher/disc_check.h`). One
  SHA-256 over every file sorted by its lowercase path, each as `<path>\0<size>\0<SHA-256 of its bytes>\n`, read in 1 MB
  blocks. A good disc gives the same fingerprint whatever its image's layout (the whole XGD2 or XGD3 disc, its game partition
  alone, a trimmed image) and from its copied game data, so no good image is called damaged for its layout. The files are
  hashed several at once (one worker per core but one, eight at most, the largest files first), through the CPU's SHA-256
  instructions on Apple silicon (`src/launcher/sha256.cpp`; the portable code elsewhere): Giants (988 files, 8.4 GB) takes
  2.6 s on an M1 Pro with the image in memory, 42 s on one core without them. From a slow drive, the drive sets the time.
- **The references**: `GameRelease::contentSha256` in `src/launcher/launcher_games.cpp`, one per edition, matched by the disc's
  `default.xex` (another edition that only shares the game code has its own files, so no reference). Fingerprints only, never
  game content. `Arkeyan Launcher --disc-digest <image>` prints one (`<sha256>  <files> files, <bytes> bytes`) for a good image;
  an edition without one keeps `nullptr`. Today: Giants (USA, Europe). Without a reference every file is still read: a cut or
  unreadable image is caught, a changed byte is not.
- **A Wii disc** (Racing's RVZ) needs no reference: every sector of every partition is checked against the disc's own
  hash tree, up to its title metadata (`disc::WiiDisc::Verify`, `src/shared/disc/wii_disc.h`), so a good copy matches
  ("Good copy", its edition its disc ID) and a changed byte anywhere differs. Its kept fingerprint is its title
  metadata's SHA-256; a mismatch is kept as `differs <where>`.
- **A phone game's file** has its data file's SHA-256 as its fingerprint, compared with `AndroidRelease::dataSha256`.
- **When it runs**: by itself once the disc is verified (its image, or its copy when the game plays from it), one game at a
  time (an install waiting for it first, then the game shown), never while a game runs (a running check stops when a game
  starts and runs again after). The fingerprint is kept in the game's section of the settings (`disc_check`, with
  `disc_check_of`: the file's size and time, or the copy's manifest's, and its path), so an unchanged image is not read again;
  it is compared again at each start, so a later launcher's new reference applies. **Check again** (Disc tab) forgets it.
- **What the player sees**: the Disc tab's pill says "Checking files, 45 %", then "Good copy, 8.1 GB" (it matches the
  reference), "Readable, 8.1 GB" (no reference, every file read) or "Damaged copy" (a file differs, the image is cut short, or
  it can't be read), with one line under it saying what was found and, when damaged, to copy the disc again. A damaged image
  also shows a notification.
- **Install**: INSTALL can be pressed during the check; the install then waits for it, as its first row ("Checking the
  disc", with Cancel). A damaged image stops it there ("The disc image is damaged.") and greys INSTALL, with "Disc image
  damaged" as the game's state and the advice to copy the disc again. An update of a built game doesn't wait, and a built game
  whose image is found damaged still plays, with the same warning. The game data can't be copied from a damaged image, nor
  before its check.
- **Offered after a game**: when a game ends (crashed, closed or stopped from the launcher), its log is read (the last 4 MB);
  a `[bink] open failed` or `[bink] invalid movie header` line opens "The disc image may be damaged", which says to copy the
  disc again, with **Choose image**. It comes after the crash dialog, if both, and not when that disc matches a good copy. A
  game stuck on a loading screen with no movie line has nothing to tell it by.
- **Test**: `DiscCheckChecks` (`tests/disc_check_test.cpp`): invented images in two layouts and a copied folder give one
  fingerprint, one changed byte or a renamed file another, a cut image names its file, Cancel, the comparison, what can't be
  installed, the kept fingerprint and its stamp, the log lines; a Wii disc's verdicts and an RVZ header the reader refuses.

## Linux

The kit's zip keeps the Unix modes of `Arkeyan-Builder` and its `bin/` programs, and `InstallKitZip` restores them, so the
AppImage runs the downloaded Arkeyan-Builder directly. The game is built in the data folder's `SSA/` (`~/.local/share/Arkeyan/SSA/Skylanders Spyro's Adventure`); PLAY starts it and
keeps its output in `arkeyan-game.log`, as on the other systems. Arkeyan-Builder caches its compiler (zig) in the data folder's
`toolchains/` (`~/.local/share/Arkeyan/toolchains`).

The real portal needs read and write access to its device node, which udev rules give the logged-in user: `/dev/hidraw*` for Wii, Wii U, PlayStation and PC portals, `/dev/bus/usb/*` for Xbox 360 and Xbox One portals (the rule takes every Activision device, `1430:1F17` and `1430:09AA` included; those also need libusb-1.0, the `libusb-1.0-0` package, which most desktops have):

```sh
printf '%s\n' 'SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1430", ATTRS{idProduct}=="0150", MODE="0660", TAG+="uaccess"' 'SUBSYSTEM=="usb", ATTRS{idVendor}=="1430", MODE="0660", TAG+="uaccess"' 'SUBSYSTEM=="usb", ATTRS{idVendor}=="24c6", ATTRS{idProduct}=="fa00", MODE="0660", TAG+="uaccess"' | sudo tee /etc/udev/rules.d/70-skylanders-portal.rules
sudo udevadm control --reload-rules && sudo udevadm trigger
```

then unplug and replug the portal. Without it the game's log has `[portal] hid: Linux needs this udev rule ...`.

Tested in containers only (amd64 under Rosetta, Mesa's lavapipe, offscreen): a fake release over `file://`
(`ARKEYAN_LAUNCHER_UPDATE_URL`) with the real kit, INSTALL to PLAY with `ARKEYAN_LAUNCHER_TEST_INSTALL=real` and
`ARKEYAN_LAUNCHER_TEST_PLAY=1` (PLAY once the install has finished). Not yet on a Linux desktop or a Steam Deck.

## Code

- `src/launcher/game_install.{h,cpp}`: finding the kit and the runtime, the game folder, `InstallProgress::Apply` (one
  stdout line), `ReadInstallLog`, `GameInstaller` (the process and the thread reading its output).
- `src/launcher/install_checklist.{h,cpp}`: the checklist, the overall fraction, the time left, the failure headline.
- `src/launcher/ui/hd_textures_page.cpp`: the Use HD textures switch, its progress and its failure (Game settings > Video > Textures).
- `src/launcher/ui/install_page.cpp`: `App::StartInstall`, `PollInstall`, `RefreshInstall`, `DrawInstall`; the INSTALL button
  stays in `DrawPlay` (`launcher_ui.cpp`).

## Testing without the kit

`tests/fake_arkeyan_builder.c` prints the same events with delays (target `FakeArkeyanBuilder`, built as `<build>/fake-kit/Arkeyan-Builder`
with a `kit.txt`). `FAKE_ARKEYAN_BUILDER_FAIL=<step id>` makes it fail half way through that step, `FAKE_ARKEYAN_BUILDER_DELAY` sets
the pause between events (0.05 s).

- `ArkeyanLauncherTest` parses events, then runs the fake kit through `GameInstaller` (a failure, a success, a cancel), and
  checks the checklist model on event streams (`tests/shell_test.cpp`).
- The fake kit prints Arkeyan-Builder's real step ids, titles and order, including the movie pass and the second pass.
- The screenshot test with `ARKEYAN_LAUNCHER_TEST_INSTALL=1` and `ARKEYAN_LAUNCHER_KIT=<build>/fake-kit` writes
  `10-install.png` (INSTALL), `11-installing.png`, `12-installing-compile.png`, `13-install-details.png`,
  `14-install-failed.png`, `15-installed.png` (PLAY after a retry), `16-game-data.png` and `17-install-interrupted.png`.
  `ARKEYAN_LAUNCHER_TEST_INSTALL=real` with the real kit takes a shot every `ARKEYAN_LAUNCHER_TEST_EVERY` seconds (default 120).
- The detailed card measures and wraps its actions inside the padding; **Show details** keeps a neighbouring action
  when the row wraps. The card ends above the device pills and grows upward with its message and log, stopping at the
  page's top margin while the log scrolls. The device pills and portal panel keep the ordinary game page's exact rectangles
  throughout installation, including interrupted updates. The portal header shares a baseline with a small secondary
  **Open the Toy Box** button (**Toy Box** at compact widths); the seats fill the panel between equal outer padding.
  Progress is the weighted overall percentage (steps take different amounts of time); a paused step has a pause icon.
  An interrupted update keeps **Play without updating** for the installed build, without repeating the original download
  estimate; choosing it closes the stopped card and restores **PLAY**. A first install offers neither that estimate
  nor a play action while the card is open.
- `ARKEYAN_LAUNCHER_TEST_INSTALL=layout` captures deterministic Giants display fixtures without a disc or build process:
  the install states, an interrupted update from 0.8.1 to 0.8.4, a first interruption, failed/interrupted details,
  tools downloading, startup, completion, failure before the first step and a long log, plus Home, Play and Settings controls.
  `ArkeyanLauncherTest` checks rendered action bounds, the card's bottom anchor and unchanged device/panel rectangles in
  English and French at `1024x680`, `1080x720` and `1600x1000`, including failed and interrupted cards with details open.
  The `control-game` and `control-update` fixtures cover the ordinary page and an offered update.
  Use `ARKEYAN_LAUNCHER_LANGUAGE` and `ARKEYAN_LAUNCHER_TEST_SIZE` for captures.
- Try it by hand: `ninja -C build FakeArkeyanBuilder`, then start the launcher with `ARKEYAN_LAUNCHER_KIT=$PWD/build/fake-kit`.

## Windows build from a Mac

```sh
cmake -S . -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/x86_64-w64-mingw32-clang.cmake \
    -DLLVM_MINGW_ROOT=<llvm-mingw release> -DCMAKE_BUILD_TYPE=Release
ninja -C build-win64 ArkeyanLauncher
```

`build-win64/ArkeyanLauncher.exe` is a single file (fonts built in; only system DLLs and the UCRT, which Windows 10 and
11 include). Releases are built with clang-cl (`tools/ci/windows.Dockerfile`).

## 3DS games

Spyro's Adventure, Giants, Swap Force, Trap Team and SuperChargers Racing each have a 3DS **edition**, picked in
**Edition** on that game's page ([launcher_ui.md](launcher_ui.md#the-3ds-editions)). Not on Android. Each edition keeps its
own build, settings, saves and data folder (`SSA3DS`, `Giants3DS`, `SwapForce3DS`, `TrapTeam3DS`, `Racing3DS`).

| Game id and settings section | European product | Built executable |
|---|---|---|
| `ssa_3ds` | CTR-P-ASPP | Skylanders Spyro's Adventure (3DS) |
| `giants_3ds` | CTR-P-AG6P | Skylanders Giants (3DS) |
| `swapforce_3ds` | CTR-P-BSFP | Skylanders Swap Force (3DS) |
| `trapteam_3ds` | CTR-P-BS9P | Skylanders Trap Team (3DS) |
| `racing_3ds` | CTR-P-BL5P | Skylanders SuperChargers Racing (3DS) |

- The player gives a decrypted `.3ds`, `.cci`, `.cia` or `.cxi`, chosen on the 3DS edition or dropped on any game's page: the file says which game it is
  (`CtrGameOfFile`) and the launcher switches to that 3DS edition. The launcher never copies it: `[<id>] iso=` is its
  path, for the builder (`--iso`) and for the game.
- `CheckGameSource` reads it with `shared/disc/ctr.h`: the product code's three middle characters name the game, its last
  one the region. The install identity is `ctr-<SHA-256 of the program>` (`.code`, decompressed).
- An encrypted file is refused, and the message says so. So are a damaged one and another game's.
- A program that is not the European one (`GameInfo::ctrCodeSha256`) is `untested`: it can be installed, the page says
  "never tested", and **Ask for this version** gives its product code, its title ID and its program's size and SHA-256. The
  kit's builder has the last word: when it refuses the edition, the install page says so.
- The file does not say which languages it holds: the launcher lists the console's European ones. Spyro's Adventure,
  Trap Team and SuperChargers Racing ask for theirs, among ten, at their first start.
- Tests: `CtrChecks` (`tests/ctr_checks.h`, invented files), alone with `ArkeyanLauncherTest --ctr <scratch folder>`.
