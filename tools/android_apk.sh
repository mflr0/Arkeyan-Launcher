#!/bin/sh
# Builds the launcher's Android APK (docs/android.md) in the forge's Android image (its tools/android/Dockerfile: the NDK,
# the SDK's build tools, a JDK):
#
#   tools/android_apk.sh <forge checkout> [<kit .zip>]
#
# The forge checkout gives the image and, from its tools/android/build.sh, the programs the APK carries
# (dist/arkeyan-android-toolchain-arm64/lib/arm64-v8a/*.so: clang, lld, Arkeyan-Builder, XenonRecomp, XenosRecomp and its
# shader compiler) and the kit (default dist/skylanders-kit-android-arm64.zip), packed as assets/kit.zip. Output:
# dist/ArkeyanLauncher-android-arm64.apk. Signed with ARKEYAN_ANDROID_KEYSTORE (password ARKEYAN_ANDROID_KEY_PASS, key
# alias "launcher"); when unset, a test key made once in private/android-test.jks, which never enters git: an APK
# signed with another key cannot update an installed one. VERSION=vX.Y.Z (a release's tag) sets the version the APK and
# the app report; when unset, CMakeLists.txt's. Prints the signing certificate's SHA-256 last.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
if [ ! -f /.dockerenv ] && [ -z "${ARKEYAN_IN_ANDROID_IMAGE:-}" ]; then
    [ $# -ge 1 ] || { echo "usage: tools/android_apk.sh <forge checkout> [<kit .zip>]" >&2; exit 2; }
    forge=$(cd "$1" && pwd)
    kit=${2:-$forge/dist/skylanders-kit-android-arm64.zip}
    [ -f "$kit" ] || { echo "error: no kit at $kit (the forge's tools/android/build.sh kit)" >&2; exit 1; }
    kit=$(cd "$(dirname "$kit")" && pwd)/$(basename "$kit")
    toolchain=$forge/dist/arkeyan-android-toolchain-arm64/lib/arm64-v8a
    [ -f "$toolchain/libarkeyan-builder.so" ] || { echo "error: no $toolchain (the forge's tools/android/build.sh)" >&2; exit 1; }
    # A missing release key is an error, never a new key: the APK could not update the installed ones.
    [ -z "${ARKEYAN_ANDROID_KEYSTORE:-}" ] || [ -f "$ARKEYAN_ANDROID_KEYSTORE" ] ||
        { echo "error: no keystore at $ARKEYAN_ANDROID_KEYSTORE" >&2; exit 1; }
    keystore=${ARKEYAN_ANDROID_KEYSTORE:-$root/private/android-test.jks}
    mkdir -p "$(dirname "$keystore")"
    keystore=$(cd "$(dirname "$keystore")" && pwd)/$(basename "$keystore")
    # A git worktree's submodules name the main checkout's .git by its full path: mounted at its own path too.
    common=$(cd "$(git -C "$root" rev-parse --git-common-dir)" && pwd)
    set -- -v "$root:$root" -v "$toolchain:/toolchain:ro" -v "$(dirname "$kit"):/kit:ro" -v "$(dirname "$keystore"):/key"
    case $common in "$root"/*) ;; *) set -- "$@" -v "$common:$common" ;; esac
    docker build -q -t arkeyan-android -f "$forge/tools/android/Dockerfile" "$forge/tools/android" > /dev/null
    # The password through the environment, not on a command line other processes can read.
    KEY_PASS=${ARKEYAN_ANDROID_KEY_PASS:-testtest}
    export KEY_PASS
    exec docker run --rm --init -u "$(id -u):$(id -g)" -e JOBS="${JOBS:-4}" -e ARKEYAN_IN_ANDROID_IMAGE=1 \
        -e VERSION="${VERSION:-}" -e KIT_NAME="$(basename "$kit")" -e KEY_NAME="$(basename "$keystore")" \
        -e KEY_PASS -w "$root" "$@" arkeyan-android sh "$root/tools/android_apk.sh"
fi

api=28
b=$root/build-android
version=${VERSION#v}
[ -n "$version" ] || version=$(sed -n 's/^set(LAUNCHER_VERSION "\([^"]*\)".*/\1/p' "$root/CMakeLists.txt")
# fmt uses malloc and free without <cstdlib>, which the NDK's libc++ does not bring in through its other headers.
cmake -S "$root" -B "$b" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$api -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release -DLAUNCHER_VERSION="$version" \
    -DCMAKE_C_FLAGS="-ffile-prefix-map=$root=." -DCMAKE_CXX_FLAGS="-include cstdlib -ffile-prefix-map=$root=." > "$b.cmake.log" 2>&1 ||
    { tail -30 "$b.cmake.log"; exit 1; }
nice ninja -C "$b" -j"${JOBS:-4}" ArkeyanLauncher > "$b.build.log" 2>&1 || { grep -E 'error|FAILED' "$b.build.log" | head -30; exit 1; }

w=$b/apk
rm -rf "${w:?}"
mkdir -p "$w/classes" "$w/pack/lib/arm64-v8a" "$w/pack/assets" "$root/dist"
sdl_java=$root/lib/SDL/android-project/app/src/main/java
# shellcheck disable=SC2046
javac -nowarn --release 11 -encoding utf-8 -classpath "$ANDROID_JAR" -d "$w/classes" "$sdl_java"/org/libsdl/app/*.java \
    $(find "$root/android/src" -name '*.java') 2> "$w/javac.log" || { cat "$w/javac.log"; exit 1; }
# shellcheck disable=SC2046
"$ANDROID_BUILD_TOOLS/d8" --release --min-api $api --lib "$ANDROID_JAR" --output "$w/pack" $(find "$w/classes" -name '*.class')
# The version code: minutes since 2025, so that each build installs over the one before.
code=$(( ($(date +%s) - 1735689600) / 60 ))
"$ANDROID_BUILD_TOOLS/aapt2" compile --dir "$root/android/res" -o "$w/res.zip"
"$ANDROID_BUILD_TOOLS/aapt2" link -o "$w/base.apk" -I "$ANDROID_JAR" --manifest "$root/android/AndroidManifest.xml" \
    -R "$w/res.zip" --version-code "$code" --version-name "$version"
"$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" -o "$w/pack/lib/arm64-v8a/libmain.so" "$b/libmain.so"
cp /toolchain/*.so "$w/pack/lib/arm64-v8a/"
cp "/kit/$KIT_NAME" "$w/pack/assets/kit.zip"
# The kit is a .zip already: stored, not compressed again.
(cd "$w/pack" && zip -q -r "$w/base.apk" classes.dex lib && zip -q -0 "$w/base.apk" assets/kit.zip)
"$ANDROID_BUILD_TOOLS/zipalign" -f -P 16 4 "$w/base.apk" "$w/aligned.apk"
[ -f "/key/$KEY_NAME" ] || keytool -genkeypair -keystore "/key/$KEY_NAME" -storepass "$KEY_PASS" -keypass "$KEY_PASS" \
    -alias launcher -keyalg EC -groupname secp256r1 -validity 10000 -dname CN=test > /dev/null 2>&1
apk=$root/dist/ArkeyanLauncher-android-arm64.apk
"$ANDROID_BUILD_TOOLS/apksigner" sign --ks "/key/$KEY_NAME" --ks-pass env:KEY_PASS --ks-key-alias launcher \
    --out "$apk" "$w/aligned.apk"
"$ANDROID_BUILD_TOOLS/aapt2" dump badging "$apk" |
    grep -q "^application-icon-640:'res/mipmap-xxxhdpi-v4/ic_launcher.png'" || { echo "error: the APK has no icon" >&2; exit 1; }
echo "apk: $apk ($(du -h "$apk" | cut -f1), version $version, code $code)"
"$ANDROID_BUILD_TOOLS/apksigner" verify --print-certs "$apk" | sed -n 's/.*certificate SHA-256 digest: /certificate SHA-256: /p'
