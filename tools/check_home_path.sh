#!/usr/bin/env bash
# Fails when a file holds the path of this machine's home folder: a build must never take it into a release.
# A .zip, .apk, .tar.xz or .dmg is opened first, as its compressed bytes hide the path (macOS: its tar reads zip files).
#
#   tools/check_home_path.sh <file>...
#
# Not opened: an AppImage, built in a container that never sees that folder, and the kit in the APK, which the forge's
# tools/kit_scan.sh checks.
set -euo pipefail

[ $# -gt 0 ] || { echo "usage: tools/check_home_path.sh <file>..." >&2; exit 2; }
work=$(mktemp -d)
trap 'hdiutil detach -quiet "$work/dmg" 2>/dev/null || true; rm -rf "${work:?}"' EXIT
bad=0
for file in "$@"; do
    inside=$work/files
    case $file in
        *.zip | *.apk | *.tar.xz) mkdir "$inside"; tar -xf "$file" -C "$inside" ;;
        *.dmg) inside=$work/dmg; mkdir -p "$inside"
            hdiutil attach -quiet -nobrowse -readonly -mountpoint "$inside" "$file" ;;
        *) inside=$file ;;
    esac
    # grep: 1 is not found; 2, a file it could not read, is no pass.
    status=0
    hits=$(LC_ALL=C grep -rlaF "${HOME:?}" "$inside") || status=$?
    [ "$status" -le 1 ] || { echo "error: $file could not be read" >&2; exit 1; }
    if [ -n "$hits" ]; then
        echo "error: $file holds the home folder's path:" >&2
        sed "s#^$work/[a-z]*/#    #" <<<"$hits" >&2
        bad=1
    fi
    [ "$inside" != "$work/dmg" ] || hdiutil detach -quiet "$inside"
    rm -rf "${work:?}/files"
done
exit $bad
