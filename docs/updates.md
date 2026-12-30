# Updates

Arkeyan Launcher updates itself from GitHub releases (`src/launcher/updater.{h,cpp}`, the window side in `ui/update_page.cpp`).
No telemetry: the only request is `GET https://api.github.com/repos/<repo>/releases/latest` (with "Receive betas" on,
`/releases?per_page=30` instead), then the asset.

## Flow

1. **Check**: at **every** start (the launcher's release and the games' versions, one request each, `[update] last_check` keeps
   the time), unless `[update] auto_check=0`; and on demand in Settings > Launcher > Check now. `ARKEYAN_LAUNCHER_NO_UPDATE_CHECK`
   turns the start-up check off, and so does `RECOMPLAUNCHER=1`: RecompLauncher installs the releases itself
   ([recomplauncher.md](recomplauncher.md)). **Offline, or any failure, is silent**: nothing is shown and nothing is asked again until the
   next start.
2. The tag (`vX.Y.Z`) is compared, as semver, with the built version (`LAUNCHER_VERSION`, the CMake cache variable the
   release build sets from the tag, shown in About). Tags that aren't versions are never offered; test builds only with
   "Receive betas" on (below). A final launcher offers only newer versions. Leaving a test build for the final channel
   offers the latest final whenever it differs, including an older version.
3. A **banner** above the page (it pushes the page down 56 px, nothing overlaps): "Update available: vX.Y.Z", **Update now**,
   **What's new** (the release's notes, as written, and its page), **Later** (until the next start).
4. **Update now**: the asset for this OS is downloaded next to the running program (`.skylauncher-update/`), its SHA-256 is
   checked against the release's `SHA256SUMS` asset, then it is swapped in. A release **without** `SHA256SUMS`, or a hash
   that doesn't match, is refused and deleted: nothing is installed.
5. The banner then offers **Restart now**.

| OS | Asset | Swap |
| --- | --- | --- |
| Windows | `ArkeyanLauncher.exe` | the running exe gets a second link, `<its name>.old`, then the new one replaces its name in one step; the `.old` is deleted at the next start |
| macOS | `ArkeyanLauncher-macOS.zip` (the `.app`) | the `.app` is replaced if its folder is writable (`.old` kept until the next start); otherwise `ArkeyanLauncher-macOS.dmg` is downloaded, verified and opened |
| Linux | `ArkeyanLauncher-x86_64.AppImage` | the AppImage (`$APPIMAGE`) is replaced the same way; not an AppImage: the release page is opened |
| Android | `ArkeyanLauncher-android-arm64.apk` | downloaded into the data folder's `update/`, verified, then installed through Android's prompt (the player's tap), which ends the launcher; it is reopened by hand. A release without it is not offered. The games' updates offer only what the APK's kit builds ([android.md](android.md#updates)) |

The program is replaced **where it is, under the name the player gave it**: an install called `Skylauncher.exe`,
`Skylauncher.app` or `Skylauncher-x86_64.AppImage` (made by a launcher before 0.6.0) keeps that name after the update, and
shows "Arkeyan Launcher" everywhere it draws its name. On macOS the new bundle is found in the zip whatever its name.

The swap has no moment without the program (`ReplaceInPlace`): Windows replaces the exe's name in one step (Windows 10
1809 and later), macOS and Linux exchange the two names in one step. Where that is refused (an older Windows, a volume
without it, a kit folder on Windows) it falls back to two moves: if the second fails the first is undone, and if the
launcher stops between them, the next start or update puts the `.old` back instead of deleting it (a launcher left
without its program that way is started again by renaming its `.old` back). A copy that isn't installed (a build
folder) opens the release page instead.

### Names (0.6.1 and later)

A release carries `ArkeyanLauncher.exe`, `ArkeyanLauncher-macOS.zip`, `ArkeyanLauncher-macOS.dmg`,
`ArkeyanLauncher-x86_64.AppImage`, `ArkeyanLauncher-android-arm64.apk` (with `--kits`), `skylanders-kit-<platform>.zip` and
`SHA256SUMS`, and nothing else. The names of Skylauncher
(`Skylauncher*`, `ssa-kit-<platform>.zip`, a `Skylauncher.app` bundle) were published next to them in 0.6.0 and are gone. A
Skylauncher 0.4.x or 0.5.x asks for those names, so it finds no update: its player downloads Arkeyan Launcher 0.6.1 by hand (the
release notes say so).

What the launcher keeps for installs and folders that already exist: a kit folder named `skylanders-kit*`, `ssa-kit*` or `kit`
(a builder named `Arkeyan-Builder`, `SkyBuild` in a kit up to 0.7.2, or `SSABuild` in an old kit; kits from 0.8.0 carry `Arkeyan-Builder`
and a `SkyBuild` copy for older launchers), the builder's older files (`ssabuild-work/`, `ssabuild-ready.txt`), a game log named `SSARecomp.log`, an install named `Skylauncher.exe`, `Skylauncher.app` or `Skylauncher-x86_64.AppImage`
(replaced where it is, under its name), and `RefreshShortcuts`, which renames the shortcuts made by Skylauncher.

### Desktop shortcuts

A shortcut made by a launcher before 0.6.0 keeps working after the update. At every start the launcher rewrites the shortcuts of
its games that still name the old program (macOS `.app` script, Linux `.desktop` file; the icon and the rest are kept) so that they
start this executable and carry the new name (`RefreshShortcuts`). A Windows `.lnk` points at the exe file, whose name an update
keeps, so it needs nothing.

HTTPS is `curl` (`curl.exe` ships with Windows 10 and 11, as Arkeyan-Builder already relies on it; macOS and most Linux have it):
`--proto =https --tlsv1.2`, a 15 s connect timeout, no redirect to plain http. No new library.

### Download verification

Launcher updates and kit downloads first fetch `SHA256SUMS` and require a checksum line for the requested asset. After curl
finishes writing the download, the shared `filelist::Sha256OfFile` helper reads it in fixed 1 MiB blocks and compares its
lowercase SHA-256 with that line. This is a separate pass over the file; memory use for hashing stays at 1 MiB even for a
large kit. Install file lists and integrity checks already use the same helper.

A missing checksum list or line refuses the download. A hash mismatch or read failure deletes the downloaded asset;
cancelling during verification also deletes it. An interrupted transfer fails and removes its `.part` file, without
installing anything. Curl's retry and redirect handling are unchanged.

## Test builds (betas)

A test build of the next version is tagged `v<X.Y.Z>b<N>` (`v0.9.8b1`) and published as a GitHub **pre-release** with its own
kits, so it installs and builds games like a final release.

- **Order**: a letter after the numbers starts a pre-release, like `-beta.1`; its numbers compare as numbers
  (`ParseSemVer`, `CompareSemVer`): `0.9.7 < 0.9.8b1 < 0.9.8b2 < 0.9.8b10 < 0.9.8`.
- **Receive betas** (Settings > Launcher, `[update] betas`): off, the check reads `/releases/latest`, which GitHub never
  answers with a pre-release, so only final versions are offered. On, it reads the list of recent releases (drafts left out)
  and takes the newest version, test build or final (`NewestRelease`): each new test build, then the final version. The
  games line is read from that same release, whose kit is the one its launcher downloads (`v<launcher version>`).
- **Default**: off, and on when the running launcher is itself a test build (`IsBetaVersion(LauncherVersion())`) and the
  player has not chosen. Turning it on or off checks again immediately, even when checks at startup are off.
- **Changing channel**: a final launcher with betas off still offers newer finals only. With betas on, the newest test
  build or final is offered when newer. Turning betas off in a test build offers the latest final even when it is older:
  `0.9.8b1` can go back to `0.9.7`. The banner calls it "Version v0.9.7 (the final release)"; the update state marks it as
  `downgrade`.
- **Before going back**: Update now opens the launcher's own confirmation dialog, with Continue and Cancel:
  "Going back to {version}. Saves and figures made with the test build may not open in it. A copy of them is kept."
  Continue copies the save folders (including save backups), the collection and its metadata, achievements, play time and
  portal choices, plus the other profiles, into dated sibling folders named `<name>-before-<version>-<YYYYMMDD-HHMMSS>`.
  This includes the locations selected by `ARKEYAN_SAVE_DIR` and `ARKEYAN_COLLECTION`, the game's folders in `LauncherDataFolder()`
  and the shared data folder. A single progress file gets a sibling folder containing that file. Shared or nested sources
  are copied once. Originals are never moved, overwritten or deleted. Any read or copy failure cancels the update and
  shows a short error; an existing dated copy is never overwritten. Cancel starts no copy or update.
- **Shown**: a **Beta** badge beside the version in the sidebar and in About; the version is the first line of the
  launcher's output (`launcher: Arkeyan Launcher <version>`) and the second of each game log (`# Arkeyan Launcher
  <version>`), so a bug report says which build it came from.

## The game kit

The kit is an asset of the launcher's own release: `skylanders-kit-windows-x64.zip`, `skylanders-kit-macos-arm64.zip`,
`skylanders-kit-linux-x64.zip` and `skylanders-kit-android-arm64.zip` (also inside the APK), listed in the release's
`SHA256SUMS`. `[update] kit_repo=owner/name` says where (default `mflr0/Arkeyan-Launcher`).

- **First install**: with no kit, INSTALL starts with "Downloading the game tools" (docs/install.md): the release tagged
  `v<launcher version>`, else the latest one; the zip is checked against that release's `SHA256SUMS` (a mismatch or a missing line
  refuses it), then unpacked into `kit/<release tag>/` in the data folder.
- **Updates** are per game, below. `[update] kit_tag` is the release of the last kit downloaded, else the kit's `version=` is the
  release it comes from. `[update] repo=` changes where the launcher itself is looked up.

## Game versions and UPDATE

Each game has its own version, `X.Y.Z`, by completeness (1.0 = the game at 100 %; each fix bumps the last number). The forge
keeps it in one place per game (`version=` in the game's `game.txt`), the **kit** carries it (`kit.txt`: `game_version.<id>=0.8.2`,
and `config/<id>/game.txt`), and the **release** says it in one hidden line at the end of its notes (an HTML comment, so GitHub does not show it):

```
<!-- games: ssa=0.9.1 giants=0.8.1 swapforce=0.5.0 -->
```

Each entry is `<id>=<version>`: the id is `[a-z0-9]+`, the version `X.Y.Z`; anything else is skipped. The kit that builds those
versions is the release's own (its tag). `tools/release_kit.sh` reads the versions from the kits' `kit.txt` (the kits must
agree), replaces an earlier games line in the release's notes or appends one, and writes the notes back; the launcher reads the line
from the release it already fetches (`/releases/latest`, its `body`), with no second request. A body without the line offers no
game update. Wherever the notes are shown (What's new) HTML comments are removed, so the line is never seen.

- The version of a **built** game is recorded when it is built (`[install.<sha256>] version=`, from the kit that built it). The
  game's page shows it ("Giants 0.8.2"); before the build it shows the kit's.
- When the channel's games line gives a version different from the built one (including an older version after changing
  channel, or a build that recorded none), the game's main button
  reads **UPDATE** and the sidebar says "Update available". Under the button one muted line says the version on offer, the
  download (the kit's size; none when the kit in use is already the right one) and the time ("0.8.2 · 41 MB · ~15 min"), and
  on the same row the link **Play without updating** (below). One click fetches the kit of the release
  `kit` names if the kit in use differs, then rebuilds the game (Arkeyan-Builder is incremental); PLAY is back at the end.
- **Play without updating**, a small link after that line, under the UPDATE button, plays what is built (offline,
  in a hurry) and sets the offer aside until the launcher is closed.
- **Update all** (Home): when **two or more** games have an update, a button at the right of the "Library" title updates them
  as many at once as Settings > General > Installs allows (docs/install.md, "Builds at once"), in the order of the sidebar, each as its own UPDATE would
  (`App::StartUpdateAll`, `install_page.cpp`: the game's slot is put in place for `StartInstall`, the page the player is on
  is left alone). While it runs the button gives way to "<game>: Updating 40 % (2 of 3)" (the first game still running),
  its progress bar and **Cancel**, which stops the running builds and starts no other. The next game starts when one has
  ended, built or not, and never while tools download (it may need them): a failure shows on that game's page as it always
  does and the run goes on; at the end a note says "All games are updated" or how many were ("Games updated: 1 of 2"). The
  kit is fetched once for the first game that needs it (`[update] kit_fetched`). A game played without updating (the link
  on its page) is not in the run.
  Test: `ArkeyanLauncherTest`'s "updates" flow, steps 11 to 16 (two games made older, one click, both built together, the
  second with half the compilers, with Home shown the whole time, then a second run cancelled with both still old);
  screenshots `11-home-update-all`, `12-home-updating-all`, `13-home-updated-all`, `16-home-cancelled`.
- **Nothing is downloaded in the background**: tools are fetched only by a click on INSTALL or UPDATE, with the install card
  showing it. Only the launcher's own update is offered at start (the banner above), as before.

## The kit follows the launcher

The kit follows the selected channel, and the launcher never starts Arkeyan-Builder on a disc its kit cannot build.
(Without this a launcher that updated itself kept the kit next to it, and an old Arkeyan-Builder refused the Giants disc.)

- **Before INSTALL or UPDATE** (never in the background), a missing kit, one from a different release than the channel's
  games line names (otherwise the launcher's own `v<version>`), or one whose `games=` lacks the disc's game makes the
  checklist start with "Downloading the game tools": the release's kit is fetched, verified as above, into `kit/<tag>/`,
  then the game is built with it. It is not
  asked again for the same release (`[update] kit_fetched=<tag>`).
- **Which release a kit comes from**: the `kit/<tag>/` folder of a downloaded kit, else `version=` in `kit.txt`; a kit that says
  nothing is left alone. The requested channel release's downloaded kit is preferred even when a newer one is present.
  A kit next to the launcher that is older than a downloaded one, or cannot build the game while the downloaded one can,
  is not used. The kit the player chose with `ARKEYAN_LAUNCHER_KIT` or `[launcher] kit=` is never replaced.
- **Before a downgrade is installed**, every downloaded kit directory with a valid tag newer than the target release is
  removed from `DownloadedKitsFolder()`. Older and equal tags, unversioned folders and files are kept. A removal failure
  stops the update. This happens after the safety copy and download verification, before replacement (or before opening
  the installer). An older final launcher's parser may read `v0.9.8b1` as `0.9.8`: leaving that kit behind would make it
  keep building with the test tools. Kits outside this folder are not pruned. No build loses its kit to it: the update
  waits for installs and HD textures, which wait for a downgrade (`docs/install.md`, "Housekeeping").
- With no published release for the launcher's tag the latest release is used (a build of the development branch), and that is
  then the best there is: `kit_fetched` stops it asking again.

## Releasing

1. Bump `LAUNCHER_VERSION` in `CMakeLists.txt` and commit.
2. Tag the commit `vX.Y.Z`, push the tag and check it out.
3. `tools/release_local.sh vX.Y.Z --kits <forge checkout>` (a Mac with Docker, `gh`): runs every check of
   `tools/ci/run.sh` with that version, builds the launcher assets, writes `SHA256SUMS` and makes a **draft** release; a
   tag other than `vX.Y.Z` (`v0.9.8b1`) is also marked as a **pre-release**. With `--kits`, the forge's
   `tools/ci/kits_local.sh` then builds the four kits (Windows, macOS, Linux, Android) and adds them, as step 4 does,
   then the Android APK with the release key (docs/android.md, "Building"): `--kits` needs `ARKEYAN_ANDROID_KEYSTORE`
   and `ARKEYAN_ANDROID_KEY_PASS`.
   The Windows job also leaves `ArkeyanLauncherTest-windows.zip` in `.scratch/release/vX.Y.Z/` (never attached): the
   same checks for a real Windows PC, which Wine does not replace (file locks, Defender). The test reads the paths it
   was built with (`/work/build`, `/work/src`), so run it from a drive whose root holds the zip's `work/`: unzip it into
   a folder, `subst W: <folder>`, then from `W:\` run `work\build\ArkeyanLauncherTest.exe --no-disc <empty scratch
   folder>` with the scratch settings of `tools/ci/job.sh`'s Windows job, and `subst W: /d` after.
4. Kits built elsewhere: `tools/release_kit.sh vX.Y.Z skylanders-kit-windows-x64.zip skylanders-kit-macos-arm64.zip` (needs `gh`): uploads the kit zips,
   downloads the release's `SHA256SUMS`, replaces or appends the kit lines and uploads it again with `--clobber`, then puts the
   games line (from the kits' `kit.txt`) at the end of the release's notes. `DRY_RUN=1` prints the new notes and the upload list and
   changes nothing.
5. Check the draft (the launcher files, the APK, the kits, `SHA256SUMS` listing them all, the games line, the APK's
   certificate line in the notes), then publish it:
   `gh release edit <tag> --draft=false` (a test build stays a pre-release). Players see nothing before this step.

A test build is released the same way from the next version's release branch, tagged `v<X.Y.Z>b<N>`; no code change is
needed, `tools/release_local.sh` builds with `-DLAUNCHER_VERSION` from the tag.

A kit-only update is a new release the same way (a new tag, the launcher unchanged in behaviour).

## What a release must hold

`tools/release_local.sh` attaches `ArkeyanLauncher.exe`, `ArkeyanLauncher-x86_64.AppImage`,
`ArkeyanLauncher-macOS.dmg`, `ArkeyanLauncher-macOS.zip` and **`SHA256SUMS`**
(`sha256sum` format, one line per asset, written by the script; the kits are added by the forge's `tools/ci/kits_local.sh`
or `tools/release_kit.sh`). With `--kits` it also attaches `ArkeyanLauncher-android-arm64.apk`, which holds the Android
kit too, and `skylanders-kit-android-arm64.zip` comes with the other kits. Only a pushed tag `v<version>` makes a release, always a **draft**, and a **pre-release** when
the tag is not `vX.Y.Z`; the script builds that version (`-DLAUNCHER_VERSION` from the tag) and stops before GitHub when
a check fails or a file holds the home folder's path (`tools/check_home_path.sh`, which opens the archives; the macOS job
of `tools/ci/run.sh` checks the launcher it built too). `tools/ci/run.sh` alone publishes nothing.

## Testing

`ArkeyanLauncherTest` builds fake releases in a scratch folder (`latest.json`, assets, `SHA256SUMS`, served as `file://` through
`ARKEYAN_LAUNCHER_UPDATE_URL`; the launcher honours it only as a local `file://` release whose assets are `file://` too, logs
`[update] test releases from <url>`, and ignores any other value, empty included, with `[update] ignored update URL override
(only file:// is allowed)`: the GitHub addresses and checks then stay, and plain `http://` is never downloaded): version compare, the JSON, a good download, a damaged one, no `SHA256SUMS`, the swap and its
rollback, zip path escapes, the kit install (`Arkeyan-Builder` or `SSABuild`), the kit download (a fake release with a kit zip: good, bad hash, missing line, fallback to the latest), the games line (read, skipped entries, absent, comments stripped), the manager, and the test builds (their order, the list of releases with "Receive betas" on and off, drafts left out). "The kit follows the launcher" has its own checks (`ArkeyanLauncherTest`; `ARKEYAN_LAUNCHER_TEST_KIT_ONLY=1` runs only them; `ARKEYAN_LAUNCHER_TEST_LANGUAGE=fr` takes the screenshots in French, the text checks then fail):
`kit.txt` `games=`, the release a kit comes from, a kit next to the launcher against a downloaded one
(`ARKEYAN_LAUNCHER_BASE_PATH` stands in for the folder the launcher is in), then the window against a fake release (a kit next to the
launcher from an older release, replaced before INSTALL builds; a kit without `giants` and a Giants disc, the right kit first; at
the game updates: a fake release whose games line bumps Giants only: UPDATE for Giants and PLAY for the other, no kit downloaded
in the background, Play without updating, UPDATE fetching the kit and rebuilding Giants only; and the same offline: silent). `ARKEYAN_LAUNCHER_TEST_UPDATE=1` with `ARKEYAN_LAUNCHER_UPDATE_URL` on a
fake `latest.json` takes the banner, What's new, About and failure screenshots.

The download checks also verify an empty asset, binary hashes around SHA-256 padding and 1 MiB buffer boundaries, a missing
checksum line, read failure, cancellation during a transfer and before verification, and a sparse 320 MiB zero-filled
asset with a known digest. The large source and downloaded files are created in the scratch folder and removed after the
checks. Download verification and shared file hashing each print their elapsed time.

`ArkeyanLauncherTest --channel-switch <scratch>` checks the channel decisions, rebuilds in either direction, kit pruning,
and dated copies with untouched originals and copy failures. Built as a test version, it also checks the manager's
`downgrade` state, that copy failure cancels before installation, and the confirmation through `ARKEYAN_LAUNCHER_SHOTS`
(`channel-downgrade-dialog.png`). Run with all data and settings locations isolated, offscreen video and disk audio.
