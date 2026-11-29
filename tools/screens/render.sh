#!/bin/bash
# Render a module's browser / maker screens on the Mac (no SSP needed).
#   tools/screens/render.sh <module> [out-dir] [tree]
# tree: another checkout to render (e.g. a git worktree of an older commit); default this repo.
# out-dir default: build-screens/out-<module>. Compare two renders: tools/screens/compare.py <a> <b>
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
MOD=$1
[ -n "$MOD" ] || { echo "usage: $0 <module> [out-dir] [tree]"; exit 1; }
OUT=${2:-$REPO/build-screens/out-$MOD}
TREE=$(cd "${3:-$REPO}" && pwd)
TB=${TB_SSP_ROOT:-$REPO/../SSP-technobear}
export PATH="/opt/homebrew/bin:$PATH"

mkdir -p "$REPO/build-screens"
B=$REPO/build-screens/$MOD-$(echo "$TREE" | cksum | cut -d' ' -f1)
python3 "$HERE/card.py" > /dev/null
if [ ! -f "$B/build.ninja" ]; then
    cmake -S "$HERE" -B "$B" -G Ninja -DREPO="$TREE" -DMOD="$MOD" -DTB_SSP_ROOT="$TB" > "$B.cfg.log" 2>&1 \
        || { tail -20 "$B.cfg.log"; exit 1; }
fi
cmake -S "$HERE" -B "$B" > /dev/null  # copies the module's sources again
cmake --build "$B" > "$B.log" 2>&1 || { grep -m15 -E "error" "$B.log"; exit 1; }
rm -rf "$OUT"
"$B/screens_artefacts/Release/screens" "$OUT" > /dev/null
echo "$(ls "$OUT" | wc -l | tr -d ' ') screens in $OUT"
