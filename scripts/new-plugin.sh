#!/bin/bash
# Start a new SSP module from template/ (the Surge / Hypha architecture, a working example engine).
#
#   scripts/new-plugin.sh <name> ["one-line description"] [PLUGIN_CODE]
#
#   name         lower case, letters and digits (folder, .so, namespace): e.g. "moos"
#   description  shown on the About page and in the plugin's metadata
#   PLUGIN_CODE  4 characters, unique among this repo's modules (default: from the name)
#
# Afterwards: cd <name> && scripts/test.sh && scripts/build-ssp.sh
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="$1"
DESC="${2:-a module for the Percussa SSP}"
CODE="$3"

if [[ ! "$NAME" =~ ^[a-z][a-z0-9]*$ ]]; then
    echo "usage: scripts/new-plugin.sh <name> [\"description\"] [CODE]   (name: lower case letters/digits)"
    exit 1
fi
case "$NAME" in template|scripts|common|tools|surge|hypha|spore|frond|trip|thrum|statetap|kette|schwarm|tmpl)
    echo "'$NAME' is taken"; exit 1 ;;
esac
DEST="$ROOT/$NAME"
[ -e "$DEST" ] && { echo "$DEST exists already"; exit 1; }

DISPLAY="$(echo "${NAME:0:1}" | tr a-z A-Z)${NAME:1}"
UPPER="$(echo "$NAME" | tr a-z A-Z)"
if [ -z "$CODE" ]; then
    CODE="$(printf '%-4s' "$DISPLAY" | tr ' ' 'x' | cut -c1-4)"
fi
[ ${#CODE} -eq 4 ] || { echo "PLUGIN_CODE must be 4 characters"; exit 1; }
if grep -rqs "PLUGIN_CODE $CODE\$" "$ROOT"/*/ssp/CMakeLists.txt; then
    echo "PLUGIN_CODE $CODE is used by another module; pass another one as the third argument"; exit 1
fi
# the description goes into C++ strings and CMake: keep it simple
case "$DESC" in *'"'*|*'\'*|*'$'*) echo "description: no quotes, backslashes or dollar signs"; exit 1 ;; esac

cp -R "$ROOT/template" "$DEST"
rm -rf "$DEST"/build-*
mv "$DEST/core/include/tmpl" "$DEST/core/include/$NAME"
# order matters: the longer tokens first
export DESC CODE UPPER DISPLAY NAME
find "$DEST" -type f \( -name '*.h' -o -name '*.cpp' -o -name '*.txt' -o -name '*.sh' -o -name '*.md' -o -name '*.cmake' \) -print0 |
    xargs -0 perl -pi -e 's/TMPL_DESCRIPTION/$ENV{DESC}/g; s/Tmpc/$ENV{CODE}/g; s/TMPL/$ENV{UPPER}/g; s/Tmpl/$ENV{DISPLAY}/g; s/tmpl/$ENV{NAME}/g'
# the template's own README describes the template; start the module's README from it
mv "$DEST/README.template.md" "$DEST/README.md" 2>/dev/null || true

# SSP Manager's staging folder: link the build so the app always offers the newest one
STAGING="${SSP_STAGING:-$HOME/projects/eurorack/ssp-plugins}"
if [ -d "$STAGING" ]; then
    ln -sfn "$DEST/build-ssp/$NAME.so" "$STAGING/$NAME.so"
    echo "linked $STAGING/$NAME.so -> $NAME/build-ssp/$NAME.so (SSP Manager staging)"
fi

echo "created $NAME/ ($DISPLAY, PLUGIN_CODE $CODE)"
echo "next:"
echo "  cd $NAME && scripts/test.sh          # engine tests + a render"
echo "  scripts/build-ssp.sh                  # -> build-ssp/$NAME.so (first build: a few minutes for JUCE)"
echo "  scripts/deploy.sh <ssp-host>          # or install from SSP Manager"
echo "  add a row for $DISPLAY to the repository README"
