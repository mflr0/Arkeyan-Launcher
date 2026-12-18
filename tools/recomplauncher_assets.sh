#!/usr/bin/env bash
# The release files RecompLauncher installs (docs/recomplauncher.md): the launcher, its kit and recomplauncher.json in one
# file per system, named by the words RecompLauncher picks a file by.
#
#   tools/recomplauncher_assets.sh <release dist folder> <kits dist folder> vX.Y.Z
#
# The release folder holds what tools/ci/run.sh --dist made (ArkeyanLauncher.exe, ArkeyanLauncher-macOS.zip,
# ArkeyanLauncher-x86_64.AppImage); the kits folder the forge's dist/skylanders-kit-*.zip. Writes into the release folder
# ArkeyanLauncher-<version>-windows-x64.zip, -macos-arm64.zip, and -linux-x86_64.AppImage with -linux-x86_64.tar.xz (the
# same folder packed both ways, as RecompLauncher asks), and prints their names.
# The AppImage is unpacked and packed again in the checks' amd64 image (tools/ci/run.sh builds it).
set -euo pipefail

dist=$(cd "${1:?usage: tools/recomplauncher_assets.sh <dist> <kits dist> vX.Y.Z}" && pwd)
kits=$(cd "${2:?kits dist folder}" && pwd)
version=${3:?version}
version=${version#v}
root=$(cd "$(dirname "$0")/.." && pwd)
work=$dist/recomplauncher
rm -rf "${work:?}"
mkdir -p "$work"

unpack_kit() { # system folder
    unzip -q "$kits/skylanders-kit-$1.zip" -d "$2"
    [ -d "$2/skylanders-kit-$1" ] || { echo "error: skylanders-kit-$1.zip has no skylanders-kit-$1/ folder" >&2; exit 1; }
}

windows=ArkeyanLauncher-$version-windows-x64.zip
mkdir -p "$work/windows"
cp "$dist/ArkeyanLauncher.exe" "$root/recomplauncher.json" "$work/windows/"
unpack_kit windows-x64 "$work/windows"
(cd "$work/windows" && zip -qry "$dist/$windows" .)

macos=ArkeyanLauncher-$version-macos-arm64.zip
mkdir -p "$work/macos"
ditto -x -k "$dist/ArkeyanLauncher-macOS.zip" "$work/macos"
[ -d "$work/macos/Arkeyan Launcher.app" ] || { echo "error: ArkeyanLauncher-macOS.zip has no Arkeyan Launcher.app" >&2; exit 1; }
cp "$root/recomplauncher.json" "$work/macos/"
unpack_kit macos-arm64 "$work/macos"
ditto -c -k --norsrc --noextattr "$work/macos" "$dist/$macos"

linux=ArkeyanLauncher-$version-linux-x86_64.AppImage
mkdir -p "$work/linux"
cp "$dist/ArkeyanLauncher-x86_64.AppImage" "$root/recomplauncher.json" "$work/linux/"
unpack_kit linux-x64 "$work/linux"
chmod +x "$work/linux/ArkeyanLauncher-x86_64.AppImage"
# RecompLauncher unpacks the AppImage and reads /recomplauncher.json in it; the kit sits beside usr/ (APPDIR).
docker run --rm --platform linux/amd64 -v "$work/linux:/w" -w /w arkeyan-launcher-linux-amd64 sh -euc '
    # The AppImage magic at offset 8 keeps x86_64 emulation from running it (as tools/ci/linux.Dockerfile does).
    printf '\''\0\0\0'\'' | dd of=ArkeyanLauncher-x86_64.AppImage bs=1 seek=8 count=3 conv=notrunc 2>/dev/null
    ./ArkeyanLauncher-x86_64.AppImage --appimage-extract >/dev/null
    rm ArkeyanLauncher-x86_64.AppImage
    mv recomplauncher.json skylanders-kit-linux-x64 squashfs-root/
    chmod -R u+rwX,go+rX squashfs-root # unpacked folders come out readable by their owner only
    /opt/linuxdeploy --appimage-extract-and-run --appdir squashfs-root --output appimage >/dev/null
    mv ./*.AppImage out.AppImage'
mv "$work/linux/out.AppImage" "$dist/$linux"
tarball=ArkeyanLauncher-$version-linux-x86_64.tar.xz
# No macOS metadata (._ files) and no owner from this machine in the tarball.
COPYFILE_DISABLE=1 tar --no-mac-metadata --uid 0 --gid 0 --uname "" --gname "" -C "$work/linux/squashfs-root" \
    -cJf "$dist/$tarball" .

rm -rf "${work:?}"
echo "$windows $macos $tarball $linux"
