# Android

The Android build for arm64 handhelds (Android 9, API 28, and later): the player installs the launcher's APK, picks
their own disc image, the launcher builds the game on the device, installs it as an app of its own and starts it. Part of #302.

## Why it is built this way
An app with a current `targetSdk` may neither run nor load a file of its own data folder (Android 10's behaviour
changes): code runs only from an installed APK's native library folder. So:
- The launcher is SDL's `libmain.so`, loaded by SDL's Java activity (`android/`), not an executable.
- The programs that build a game ship in the APK as `lib*.so` files (`android:extractNativeLibs="true"`, so they are files
  on disk): `libclang.so`, `liblld-gnu-ld.so`, `libarkeyan-builder.so`, `libxenonrecomp.so`, `libxenosrecomp.so`,
  `libdxcompiler.so`. They are built by the forge (`tools/android/build.sh`, its `docs/release/launcher/android.md`).
- The kit is data only (headers, libraries, the bionic sysroot, the game configs). For now the APK carries it,
  `assets/kit.zip`, and `StartActivity` unpacks it into the app's own storage (`files/kit/skylanders-kit-android-arm64`)
  once per installed APK. The shared storage cannot hold it: its Linux headers have names that differ only in case.
  It is never downloaded: the programs that use it come with the APK, so an update is one APK ("Updates" below).
- SDL has no processes on Android: the launcher starts Arkeyan-Builder itself (`androidapp::Spawn`, `posix_spawn` in a
  process group of its own, so that Cancel stops its compilers too). Arkeyan-Builder finds the other programs beside
  itself; the launcher passes `--apk-key <app storage>/keys/apk.key`, the key that signs the game's APK, which
  Arkeyan-Builder makes the first time.

## The start
1. `StartActivity` asks for all files access (Android's settings page from Android 11, the storage permission before); refused,
   it explains why and offers **Allow** again. The disc images may be anywhere on the device's storage, and the launcher
   shares the Arkeyan folder with the games.
2. It unpacks the kit when the APK is new ("Preparing the game tools…"; written beside, then renamed).
3. `LauncherActivity` sets the launcher's environment, then SDL starts `libmain.so`:
   - `ARKEYAN_DATA`: `/sdcard/Arkeyan` (the shared Arkeyan folder, as the games use), else the app's own storage;
   - `ARKEYAN_ANDROID_LIBS`: the native library folder, where `KitIn` finds `libarkeyan-builder.so` for a kit holding a
     `kit.txt`;
   - `ARKEYAN_LAUNCHER_KIT`: the unpacked kit (a chosen kit: never replaced);
   - `RECOMPLAUNCHER` and `RL_SESSION`, when RecompLauncher started it: a bare flow in place of the whole launcher
     ([recomplauncher.md](recomplauncher.md), "On Android").

## The phone's layout
A phone's screen gets the compact layout: no sidebar, Home a grid of the games with Settings and Collection under it, a
Back bar on the other pages (`docs/launcher_ui.md`, "Compact layout (a phone)"). The app stays in landscape
(`sensorLandscape`): the other pages are laid out for a wide window. Back from another app (a game, the file picker,
Home), `LauncherActivity.onWindowFocusChanged` hides the system bars again: SDL left the status bar over the window's
top, where the Back bar is.

## The disc image
There is no drag and drop: **Choose a disc** opens Android's file picker, with every file offered (it filters by MIME
type, and has none for disc images). It answers with a document URI; `androidapp::PathFromDocumentUri` turns those of
the device's storage (`primary:`), an SD card (`<volume>:`) and a download's `raw:` id into a path. Other providers
(Recent's media ids, cloud apps) have no path: the launcher says to choose the file in the device's storage.

## Games on an SD card
Settings > General > **Games folder** > **Choose...** lists **This device** and each SD card or USB drive, with its free
space (`LauncherActivity.volumes`, `androidapp::Volumes`, asked again every 2 s), since SDL has no folder dialog on
Android. A card stands for `<card>/Arkeyan`, made when it is chosen; from there it is the desktop's Games folder
([install.md](install.md), "Games folder"): the games move there and back, the saves, settings and logs stay in the
shared Arkeyan folder, and a card that is out is asked about at PLAY and INSTALL.
- The games read the card with their own all files access, through `ARKEYAN_GAMES_DIR`. Nothing runs from the card: the
  game's library is in its installed app, which Android keeps on the device.
- A card's root can be written to from Android 11, with all files access. On Android 9 and 10 no card is listed.
- Android closes the apps that have a file open on a card being ejected: a game that reads its copied game data there
  (or HD textures), and the launcher while it installs or moves a game. Otherwise the launcher stays open, since
  `LauncherActivity.apkVersion` lets go of the game's APK once it has read its version.
- The card's own folder for an app (`Android/data/...`) is not used: a game can't read the launcher's, and Android
  empties it when the app is removed.

## Game settings and repair

Android hides what only a computer has: Desktop shortcut and the portable export in Game settings > Manage, and the
antivirus advice in the dialog of a missing or changed file (the file and its repair stay). Its text says "device",
names the controller's Game menu buttons where a desktop says F3, and has no "drop it on the window" line: the install
card says "Choose your .iso.", an empty Collection "No figures yet. Add one to start." A
controller shortcut being set cancels after 5 s without a press (there is no Escape key).

Every **Open … folder** button opens the system Files app on that folder (`androidapp::OpenFolder`: a document URI
from `DocumentIdFromPath`, since Android refuses a `file://` one), before any other file manager, which may not read that
URI. A folder in the app's own storage (no all files access) has none: the launcher says it couldn't open the folder.

## The log
The launcher log (`logs/launcher.log` in the Arkeyan folder) starts with the desktop's version line, then:
```
[android] device: <maker> <model>, Android 13 (API 33)
[android] SoC: <maker> <model>, 8 cores, 11846 MB memory, 7412 MB available
[android] GPU: BC textures yes
```
On `no`, **Use HD textures** is not offered (docs/settings.md, "HD textures on a GPU without BC textures").
At the end of a build, both the launcher log and `install.log` get its cost:
```
[android] build: 1290 s, largest process 1460 MB, lowest available memory 2310 MB of 11846 MB, game APK made
```
The time is up to the game's first APK (`@run-game`, "The game" below); a build that fails before logs `exit code <n>`
instead. The installs, the movie pass and the last link follow on a line of their own:
```
[android] install and movie pass: 240 s, exit code 0
```
"Largest process" is the peak resident memory of the largest of Arkeyan-Builder and the compilers it waited for
(`getrusage(RUSAGE_CHILDREN)`); "lowest available memory" is `/proc/meminfo`'s `MemAvailable`, read every second.

## The game
Each game is an app of its own, `org.arkeyan.game.<id>` (the forge's `tools/arkeyan-builder/game_apk.cpp`), signed with
the launcher's key. `LauncherActivity` installs and starts it; the C++ side calls it through JNI (`androidapp::BeginInstall`,
`InstallStatus`, `StartGame`, `InstalledVersion`, `ApkVersion`, from any thread). The manifest asks for
`REQUEST_INSTALL_PACKAGES` and lists the six packages under `<queries>` (package visibility, Android 11 and later).
- **Installing**: a `PackageInstaller` session; the launcher opens Android's prompt when it is in the foreground
  (the first time Android also asks to allow installs from the launcher). An app-level receiver saves the result by
  session ID, including when the launcher activity has been closed. A refusal stops the install and offers Retry.
- **The build** (the forge's `docs/release/launcher/android.md`, "The shaders"): after the first link Arkeyan-Builder emits
  `@run-game <movies/run.txt>` and waits. The launcher reads the request (`androidapp::ParseGameStart`), says on the
  install card that Android asks for a tap and that the game opens and closes by itself, installs the APK and starts the
  game with the request's extras. The game ends itself; Arkeyan-Builder links again and emits `@done <apk>`, which the
  launcher installs too (a second tap) before the build counts as done.
- **Restarting during the last install**: the launcher logs the final APK's install session before handing it to Android.
  On reopening, an active session keeps waiting for Android. A confirmed install makes PLAY available. If Android
  dropped the session or the earlier launcher recorded only the builder's completion, the install card offers Retry.
- **PLAY**: the runtime is the built APK. When it is newer than the installed game (or the game is not installed),
  Android's prompt comes first, then the game starts: `StartActivity` with the disc as its `arguments` and the launcher's
  `ARKEYAN_`/`SDL_` variables (and RecompLauncher's `RL_SESSION`) as its `environment`. The game is over when it writes its
  exit file (`logs/<id>.exited`). **Stop** writes `quit` to its press file (`logs/<id>.presses.txt`, `ARKEYAN_PRESS_FILE`) and
  brings the game to the front, since SDL holds a game's loop while it is in the background; a game that does not
  answer counts as ended after 5 s (close it from Android's recent apps). **Show the game** sends the same
  intent, which brings its task to the front. The game's output is not captured: its own `Arkeyan.log` is the log.
- **Remove game** deletes the build and asks Android to remove the game's app too (Android's own prompt,
  `REQUEST_DELETE_PACKAGES`). A game whose app was removed in Android's settings, its build kept, shows **INSTALL**
  ("Ready to install"): the button plays as PLAY does, Android's install prompt first (the app is looked for every 2 s).
- The game's own home-screen icon starts it without a disc: not supported yet.

## Updates
The check is the desktop's ([updates.md](updates.md)); downloads go through Android's HTTPS client
(`LauncherActivity.httpGet`, called by `androidapp::HttpGet`; Android has no `curl`), which follows a redirect only within
the same scheme.
- **The launcher**: a release is offered only when it carries `ArkeyanLauncher-android-arm64.apk`. **Update now**
  downloads it, checks it against `SHA256SUMS`, and installs it like a game (Android's prompt). The install ends the
  launcher; the player opens it again, and `StartActivity` unpacks the new kit. Refused or failed, the banner says so and
  offers to try again. Android takes the APK only when it is signed with the installed one's key (#484).
- **The games**: the kit comes with the APK and is never replaced, so a game is offered a rebuild only for the version
  that kit builds (`OfferKitVersions`, from its `kit.txt`): a release that bumps a game offers its rebuild once its APK is
  installed, never before (a rebuild with the old kit would build the old version again). Saves are in the shared
  Arkeyan folder and the game key in the app's storage, which an update keeps.

## Building
`tools/android_apk.sh <forge checkout> [<kit .zip>]` builds `libmain.so` with the NDK and packs
`dist/ArkeyanLauncher-android-arm64.apk`, in the forge's Android image (its `tools/android/Dockerfile`; amd64,
emulated on Apple Silicon). The forge checkout must hold `tools/android/build.sh tools shaders kit`'s output in `dist/`.
Its home-screen icon is `android/res/mipmap-xxxhdpi/ic_launcher.png`, rendered once from
`resources/icons/arkeyan-launcher.svg` (`rsvg-convert -w 192 -h 192`; render it again when the SVG changes).
The APK is signed with `ARKEYAN_ANDROID_KEYSTORE` (alias `launcher`, password `ARKEYAN_ANDROID_KEY_PASS`; a path that
does not exist is an error), else with a test key made once in `private/android-test.jks`. The script prints the
signing certificate's SHA-256 last. Android updates an installed app only with an APK signed by the same key: an APK
signed with the test key must be uninstalled once before a release installs.

Releases: `tools/release_local.sh vX.Y.Z --kits <forge checkout>` (docs/updates.md, "Releasing") builds the APK with
that checkout's Android kit, signs it with the release key (EC P-256, kept by the maintainers outside every
repository, with a backup) and refuses to start without it. It stops if the certificate is not the one `README.md`
gives, then adds `ArkeyanLauncher-android-arm64.apk` and its `SHA256SUMS` line to the draft and the fingerprint to the
release's notes.

Install it with `adb install -r dist/ArkeyanLauncher-android-arm64.apk`, or copy it to the device and open it (Android
asks to allow installs from that app).

## Not yet
- Whatever else the launcher starts as a process (the HD textures, the edition report,
  the Toy Box window) does not start on Android yet.
- Touch beyond taps (clicks) and a finger dragged up or down (it scrolls the page under it, `App::HandleEvent`): the
  launcher is driven with a controller or a mouse.
