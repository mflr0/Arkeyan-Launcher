#!/bin/sh
# One job inside a container of tools/ci/run.sh: linux, sanitizers and tsan (build and checks, native architecture), appimage
# (the x86_64 AppImage, amd64), windows (the exe and its checks under Wine, amd64). The checkout is mounted read only at /repo; sources and the build live in the job's volume
# (/work), so rebuilds are incremental. Results go to /out. VERSION (vX.Y.Z) sets the version of a release build;
# CMAKE_BUILD_PARALLEL_LEVEL (set by run.sh) the compiles of the build.
set -eu

job=${1:?usage: job.sh linux|sanitizers|tsan|appimage|windows}
mkdir -p /work/src /out
rsync -a --delete --exclude .git --exclude '/build*' --exclude /dist --exclude /.scratch --exclude /AppDir /repo/ /work/src/
cd /work/src
version=${VERSION:-}; version=${version#v}
scratch=/work/launcher-test
rm -rf "$scratch" "$scratch-env"
mkdir -p "$scratch-env"

case "$job" in
    linux)
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-15 \
            -DCMAKE_CXX_COMPILER=clang++-15 ${version:+"-DLAUNCHER_VERSION=$version"}
        cmake --build /work/build --target ArkeyanLauncher ArkeyanLauncherTest FakeArkeyanBuilder
        SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy /work/build/ArkeyanLauncherTest --no-disc "$scratch"
        ;;
    appimage)
        # The checks ran natively in the linux job: under amd64 emulation (Rosetta) posix_spawn does not report a missing
        # program, and llvmpipe's JIT crashes with the sanitizers.
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-15 \
            -DCMAKE_CXX_COMPILER=clang++-15 ${version:+"-DLAUNCHER_VERSION=$version"}
        cmake --build /work/build --target ArkeyanLauncher
        rm -rf /work/AppDir
        cmake --install /work/build --prefix /work/AppDir/usr
        rsvg-convert -w 256 -h 256 resources/icons/arkeyan-launcher.svg -o /work/arkeyan-launcher.png
        cd /work
        /opt/linuxdeploy --appimage-extract-and-run --appdir AppDir -e AppDir/usr/bin/ArkeyanLauncher \
            -d src/resources/linux/arkeyan-launcher.desktop -i arkeyan-launcher.png --output appimage
        mv Arkeyan*.AppImage /out/ArkeyanLauncher-x86_64.AppImage
        ;;
    sanitizers)
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DARKEYAN_SANITIZE=ON \
            -DCMAKE_C_COMPILER=clang-15 -DCMAKE_CXX_COMPILER=clang++-15
        cmake --build /work/build --target ArkeyanLauncher ArkeyanLauncherTest FakeArkeyanBuilder
        # ASLR off (children inherit it): clang-15's AddressSanitizer crashes at start on kernels with 32 bits of mmap
        # randomness (vm.mmap_rnd_bits), where a mapping can land on its shadow memory.
        ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 \
            ARKEYAN_LAUNCHER_TEST_PADWALK_MINUTES=45 SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
            setarch "$(uname -m)" -R /work/build/ArkeyanLauncherTest --no-disc "$scratch"
        ;;
    tsan)
        # ThreadSanitizer, in its own volume (it cannot share a build with AddressSanitizer): the install, update and
        # download threads. A race fails the run; the known ones are in tools/ci/tsan.supp, each with its reason. ASLR
        # off, as for the sanitizers job: clang-15's ThreadSanitizer needs its fixed memory layout. The image has no
        # llvm-symbolizer: addr2line names the reports' lines, from DWARF 4 (its version reads no DWARF 5).
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DARKEYAN_SANITIZE=thread \
            -DCMAKE_C_COMPILER=clang-15 -DCMAKE_CXX_COMPILER=clang++-15 \
            -DCMAKE_C_FLAGS=-gdwarf-4 -DCMAKE_CXX_FLAGS=-gdwarf-4
        cmake --build /work/build --target ArkeyanLauncher ArkeyanLauncherTest FakeArkeyanBuilder
        export TSAN_OPTIONS="suppressions=/work/src/tools/ci/tsan.supp halt_on_error=1"
        TSAN_OPTIONS="$TSAN_OPTIONS external_symbolizer_path=$(command -v addr2line)"
        ARKEYAN_LAUNCHER_TEST_PADWALK_MINUTES=45 SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
            setarch "$(uname -m)" -R /work/build/ArkeyanLauncherTest --no-disc "$scratch"
        ;;
    windows)
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE=/work/src/tools/ci/clang-cl-xwin.cmake ${version:+"-DLAUNCHER_VERSION=$version"}
        cmake --build /work/build --target ArkeyanLauncher ArkeyanLauncherTest FakeArkeyanBuilder
        export WINEPREFIX=/work/wine
        [ -d "$WINEPREFIX/drive_c/windows/system32" ] || xvfb-run -a wineboot -i
        cp /opt/wincurl/curl.exe "$WINEPREFIX/drive_c/windows/system32/curl.exe"
        # Every folder and settings file in the job's scratch folder, no update check (no network); Z: is Wine's /.
        win=$(printf 'Z:%s' "$scratch-env" | tr / '\\')
        SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 \
            ARKEYAN_SETTINGS="$win\\none.ini" ARKEYAN_LAUNCHER_INI="$win\\none.ini" ARKEYAN_COLLECTION="$win\\collection" \
            ARKEYAN_SAVE_DIR="$win\\save" ARKEYAN_DATA="$win\\data" ARKEYAN_LAUNCHER_DATA="$win\\launcher-data" \
            ARKEYAN_LAUNCHER_DESKTOP="$win\\desktop" ARKEYAN_LOG="$win\\game.log"  \
            xvfb-run -a wine /work/build/ArkeyanLauncherTest.exe --no-disc "$(printf 'Z:%s' "$scratch" | tr / '\\')"
        cp /work/build/ArkeyanLauncher.exe /out/ArkeyanLauncher.exe
        # The same checks for a real Windows PC (never published): the test reads the paths it was built with
        # (/work/build, /work/src), so they keep their place under work/ (docs/updates.md, "Releasing").
        pc=/work/windows-test
        rm -rf "$pc" /out/ArkeyanLauncherTest-windows.zip
        mkdir -p "$pc/work/build" "$pc/work/src"
        cp -R /work/build/ArkeyanLauncherTest.exe /work/build/ArkeyanLauncher.exe /work/build/fonts \
            /work/build/fake-kit "$pc/work/build/"
        cp -R src resources recomplauncher.json "$pc/work/src/"
        (cd "$pc" && python3 -m zipfile -c /out/ArkeyanLauncherTest-windows.zip work)
        ;;
    *) echo "error: unknown job $job" >&2; exit 2 ;;
esac
