#!/usr/bin/env bash
# Builds a release on this Mac and makes its draft on GitHub (docs/updates.md, "Releases"):
#
#   tools/release_local.sh vX.Y.Z [--kits <forge checkout>]
#
# The tag must be pushed and checked out, with a clean tree. Every job of tools/ci/run.sh runs with that version; any
# failure stops before GitHub is touched. Then SHA256SUMS (which the launcher's updater checks), a check that no file
# holds this Mac's home folder, and the draft: a pre-release when the tag is not vX.Y.Z, the notes from
# docs/releases/<tag>.md. --kits then builds the game kits in that checkout and adds them to the draft
# (tools/ci/kits_local.sh there), then the Android APK with that checkout's Android kit, signed with the release key
# (ARKEYAN_ANDROID_KEYSTORE, ARKEYAN_ANDROID_KEY_PASS; docs/android.md), then RecompLauncher's files
# (tools/recomplauncher_assets.sh). Publishing the draft stays a separate, manual step.
set -euo pipefail

tag=${1:?usage: tools/release_local.sh vX.Y.Z [--kits <checkout>]}
kits=""
if [ $# -ge 3 ] && [ "$2" = --kits ]; then kits=$(cd "$3" && pwd); fi
if [ -n "$kits" ] && { [ ! -f "${ARKEYAN_ANDROID_KEYSTORE:-}" ] || [ -z "${ARKEYAN_ANDROID_KEY_PASS:-}" ]; }; then
    echo "error: --kits builds the APK: set ARKEYAN_ANDROID_KEYSTORE and ARKEYAN_ANDROID_KEY_PASS (the release key)" >&2
    exit 1
fi
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+([a-z0-9.-]+)?$ ]] || { echo "error: the tag must be vX.Y.Z or vX.Y.ZbN" >&2; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
repo=$(gh repo view --json nameWithOwner --jq .nameWithOwner)

[ -z "$(git status --porcelain)" ] || { echo "error: the tree has changes" >&2; exit 1; }
commit=$(git rev-parse "$tag^{commit}")
[ "$commit" = "$(git rev-parse HEAD)" ] || { echo "error: HEAD is not $tag" >&2; exit 1; }
remote=$(git ls-remote origin "refs/tags/$tag^{}" "refs/tags/$tag" | awk 'NR==1 { print $1 }')
[ -n "$remote" ] || { echo "error: $tag is not pushed" >&2; exit 1; }
[ "$(git rev-parse "$remote^{commit}")" = "$commit" ] || { echo "error: origin's $tag is another commit" >&2; exit 1; }
tools/submodules.sh

dist=$root/.scratch/release/$tag
rm -rf "${dist:?}"
VERSION=$tag tools/ci/run.sh --only format,macos,linux,sanitizers,windows --dist "$dist"

cd "$dist"
assets=(ArkeyanLauncher.exe ArkeyanLauncher-x86_64.AppImage ArkeyanLauncher-macOS.dmg ArkeyanLauncher-macOS.zip)
for asset in "${assets[@]}"; do [ -f "$asset" ] || { echo "error: $asset was not built" >&2; exit 1; }; done
# The components the release is built from (the forge's docs/release/README.md, "Components"); listed in SHA256SUMS.
python3 -I "${kits:-$(cd "$root/../forge" && pwd)}/tools/sbom.py" --launcher "$root" -o sbom.spdx.json
assets+=(sbom.spdx.json)
for asset in "${assets[@]}"; do
    if LC_ALL=C grep -aqF "$HOME" "$asset"; then echo "error: $asset holds the home folder's path" >&2; exit 1; fi
done
# The updater checks every download against this file (docs/updates.md): one line per asset.
shasum -a 256 "${assets[@]}" >SHA256SUMS
cat SHA256SUMS

kind=(--draft)
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || kind+=(--prerelease)
if [ -f "$root/docs/releases/$tag.md" ]; then
    notes=(--notes-file "$root/docs/releases/$tag.md")
else
    notes=(--notes "Built from ${commit:0:7}. You need your own copy of the game; see the README.")
fi
gh release create "$tag" "${assets[@]}" SHA256SUMS "${kind[@]}" --repo "$repo" --verify-tag \
    --title "Arkeyan Launcher $tag" "${notes[@]}"

if [ -n "$kits" ]; then
    KITS_LAUNCHER_REPO=$repo "$kits/tools/ci/kits_local.sh" --attach "$tag"
    apk=ArkeyanLauncher-android-arm64.apk
    VERSION=$tag "$root/tools/android_apk.sh" "$kits" | tee android_apk.log
    grep -q "^apk: .*, version ${tag#v}, " android_apk.log || { echo "error: $apk does not report ${tag#v}" >&2; exit 1; }
    cp "$root/dist/$apk" .
    if LC_ALL=C grep -aqF "$HOME" "$apk"; then echo "error: $apk holds the home folder's path" >&2; exit 1; fi
    # Players check the APK against the fingerprint the README gives: a release signed with another key stops here.
    fingerprint=$(sed -n 's/^certificate SHA-256: //p' android_apk.log | tr a-f A-F | sed 's/../&:/g; s/:$//')
    [ -n "$fingerprint" ] && grep -qF "$fingerprint" "$root/README.md" ||
        { echo "error: $apk is signed with a key README.md does not give ($fingerprint)" >&2; exit 1; }
    # The kits rewrote SHA256SUMS on the draft: the APK's line goes into that one.
    gh release download "$tag" --repo "$repo" --pattern SHA256SUMS --clobber
    { grep -v "  $apk\$" SHA256SUMS || true; shasum -a 256 "$apk"; } > SHA256SUMS.new
    mv SHA256SUMS.new SHA256SUMS
    gh release view "$tag" --repo "$repo" --json body --jq .body > notes.md
    printf '\nAndroid APK signing certificate SHA-256: `%s`\n' "$fingerprint" >> notes.md
    gh release upload "$tag" "$apk" SHA256SUMS --repo "$repo" --clobber
    gh release edit "$tag" --repo "$repo" --notes-file notes.md
    # RecompLauncher's files (docs/recomplauncher.md), uploaded last: it picks the last of the files that score the same,
    # and a kit zip scores as much as these.
    read -r -a store < <("$root/tools/recomplauncher_assets.sh" "$dist" "$kits/dist" "$tag" | tail -n 1)
    for asset in "${store[@]}"; do
        if LC_ALL=C grep -aqF "$HOME" "$asset"; then echo "error: $asset holds the home folder's path" >&2; exit 1; fi
    done
    { grep -v -F -f <(printf '  %s\n' "${store[@]}") SHA256SUMS || true; shasum -a 256 "${store[@]}"; } > SHA256SUMS.new
    mv SHA256SUMS.new SHA256SUMS
    gh release upload "$tag" "${store[@]}" --repo "$repo" --clobber
    gh release upload "$tag" SHA256SUMS --repo "$repo" --clobber
fi
echo "draft $tag ready: gh release view $tag --repo $repo --web"
