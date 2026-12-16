#!/usr/bin/env bash
# The submodules a build needs: every one in lib/ with its own, except lib/forge, which is taken alone (the launcher
# builds a few of its runtime files; its own submodules are the games' and are not needed).
#   tools/submodules.sh [<checkout>]
set -euo pipefail
cd "${1:-$(dirname "$0")/..}"
git submodule update -q --init
git submodule foreach -q 'if [ "$sm_path" != lib/forge ]; then git submodule update -q --init --recursive; fi'
