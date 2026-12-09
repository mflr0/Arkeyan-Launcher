# Android

A first Android build for arm64 handhelds (Android 9, API 28, and later): the player installs the launcher's APK, picks
their own disc image and the launcher builds the game on the device. Installing and playing the built game, updates and
release builds come later (issues #482, #483, #484). Part of #302.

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
  Later it is downloaded like the desktop kits (#483), into the same folder.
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
   - `ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1`: no updates yet.

## The disc image
There is no drag and drop: **Choose a disc** opens Android's file picker, with every file offered (it filters by MIME
type, and has none for disc images). It answers with a document URI; `androidapp::PathFromDocumentUri` turns those of
the device's storage (`primary:`), an SD card (`<volume>:`) and a download's `raw:` id into a path. Other providers
(Recent's media ids, cloud apps) have no path: the launcher says to choose the file in the device's storage.

## The log
The launcher log (`logs/launcher.log` in the Arkeyan folder) starts with the desktop's version line, then:
```
[android] device: <maker> <model>, Android 13 (API 33)
[android] SoC: <maker> <model>, 8 cores, 11846 MB memory, 7412 MB available
```
At the end of a build, both the launcher log and `install.log` get its cost:
```
[android] build: 1290 s, largest process 1460 MB, lowest available memory 2310 MB of 11846 MB, game APK made
```
For now a build ends there: once the game's APK is made, Arkeyan-Builder emits `@run-game` (the movie pass, the
forge's `docs/release/launcher/android.md`, "The shaders") and waits for the launcher to install and run the game. The
launcher cannot yet (#482): it stops Arkeyan-Builder, logs the time up to that line, and the install card says the game
is built and that installing it comes later. A build that fails before logs `exit code <n>` instead.
"Largest process" is the peak resident memory of the largest of Arkeyan-Builder and the compilers it waited for
(`getrusage(RUSAGE_CHILDREN)`); "lowest available memory" is `/proc/meminfo`'s `MemAvailable`, read every second.

## Building
`tools/android_apk.sh <forge checkout> [<kit .zip>]` builds `libmain.so` with the NDK and packs
`dist/ArkeyanLauncher-android-arm64.apk`, in the forge's Android image (its `tools/android/Dockerfile`; amd64,
emulated on Apple Silicon). The forge checkout must hold `tools/android/build.sh tools shaders kit`'s output in `dist/`.
The APK is signed with `ARKEYAN_ANDROID_KEYSTORE` (alias `launcher`, password `ARKEYAN_ANDROID_KEY_PASS`), else with a
test key made once in `private/android-test.jks`. Android updates an installed app only with an APK signed by the same
key: a tester keeps the test key's builds until the release key exists (#484), then reinstalls.

Install it with `adb install -r dist/ArkeyanLauncher-android-arm64.apk`, or copy it to the device and open it (Android
asks to allow installs from that app).

## Not yet
- Installing and starting the built game's APK, the movie shader pass's `@run-game` and the build's last link (#482).
- Downloads (the kit, updates): the desktops use `curl`, which Android lacks; Android's own HTTPS client through JNI
  will (#483). Whatever else the launcher starts as a process (the HD textures, the edition report, the portable copy,
  the Toy Box window) does not start on Android yet.
- Touch beyond taps (clicks) and a finger dragged up or down (it scrolls the page under it, `App::HandleEvent`): the
  launcher is driven with a controller or a mouse.
