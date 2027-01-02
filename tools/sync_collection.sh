#!/usr/bin/env bash
# Copies the forge's figure and collection library, its disc picture readers, the Toy Box link and the games' art
# manifests (runtime/host -> src/shared, games/<id>/art.json -> resources/games/<id>/art.json) into this checkout
# (docs/collection_ui.md), or with --check only lists the files that differ. The forge's copies are the reference (they
# have the tests): change them there. Same files as the forge's tools/sync_launcher.sh.
#   tools/sync_collection.sh [--check] <forge dir>
set -euo pipefail
check=0
[[ "${1:-}" == "--check" ]] && { check=1; shift; }
[[ $# -eq 1 && -d "$1/runtime/host/collection" ]] || { echo "usage: $0 [--check] <forge dir>" >&2; exit 2; }
from="$(cd "$1" && pwd)"
here="$(cd "$(dirname "$0")/.." && pwd)"

pairs=()
for f in figure_catalog figure_crypto figure_data figure_tag; do
    pairs+=("runtime/host/figures/$f.h:src/shared/figures/$f.h" "runtime/host/figures/$f.cpp:src/shared/figures/$f.cpp")
done
for f in json catalogue collection icons datadir save_backup game_data file_list portable_pack upgrades search progress achievements; do
    pairs+=("runtime/host/collection/$f.h:src/shared/collection/$f.h" "runtime/host/collection/$f.cpp:src/shared/collection/$f.cpp")
done
for f in xenos_texture alchemy_archive lux_images game_art game_text disc_languages pkz stfs; do
    pairs+=("runtime/host/art/$f.h:src/shared/art/$f.h" "runtime/host/art/$f.cpp:src/shared/art/$f.cpp")
done
pairs+=("runtime/host/dir_list.h:src/shared/dir_list.h" "runtime/host/env.h:src/shared/env.h")
pairs+=("runtime/host/pad_key.h:src/shared/pad_key.h")
# The Wii disc readers (Racing's disc check and logo).
for f in disc/rvz disc/sha1 disc/wii_disc wii/gx_texture; do
    pairs+=("runtime/$f.h:src/shared/$f.h" "runtime/$f.cpp:src/shared/$f.cpp")
done
for f in log_text log_verdict toybox_link toybox_socket room_link secure_random; do
    pairs+=("runtime/host/$f.h:src/shared/$f.h" "runtime/host/$f.cpp:src/shared/$f.cpp")
done
pairs+=("runtime/host/runtime_names.h:src/shared/runtime_names.h")
pairs+=("resources/collection/catalogue.json:resources/collection/catalogue.json" "cmake/embed_file.cmake:cmake/embed_file.cmake")
# Each game's art manifest (where its pictures are on the disc), joined and built in by cmake/join_json.cmake.
pairs+=("cmake/join_json.cmake:cmake/join_json.cmake")
for manifest in "$from"/games/*/art.json; do
    id=$(basename "$(dirname "$manifest")")
    pairs+=("games/$id/art.json:resources/games/$id/art.json")
done

status=0
for pair in "${pairs[@]}"; do
    source="$from/${pair%%:*}" target="$here/${pair#*:}"
    cmp -s "$source" "$target" && continue
    if [[ $check -eq 1 ]]; then
        echo "differs: ${pair#*:}"
        status=1
    else
        mkdir -p "$(dirname "$target")"
        cp "$source" "$target"
        echo "copied: ${pair#*:}"
    fi
done
exit $status
