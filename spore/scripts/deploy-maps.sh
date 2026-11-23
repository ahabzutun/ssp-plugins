#!/bin/bash
# Copy maps (.utu files, or folders of them) to Spore's maps folder on the SSP.
#   scripts/deploy-maps.sh <file.utu | folder> ... [--host <ssp-host-or-ip>]
# Without --host: to a mounted SD card (/Volumes/BOOT). A folder keeps its name, so
# `scripts/deploy-maps.sh ~/maps/voices` ends up as /media/BOOT/spore/maps/voices/*.utu.
# Make maps from WAVs with: build-desktop/spore-analyse sound.wav (after scripts/test.sh).
set -e
HOST=""
ITEMS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --host) HOST="$2"; shift 2 ;;
        *) ITEMS+=("$1"); shift ;;
    esac
done
[ ${#ITEMS[@]} -gt 0 ] || { echo "usage: scripts/deploy-maps.sh <file.utu | folder> ... [--host <ssp>]"; exit 1; }
for item in "${ITEMS[@]}"; do
    [ -e "$item" ] || { echo "not found: $item"; exit 1; }
    if [ -f "$item" ] && [[ "$item" != *.utu ]]; then echo "not a .utu file: $item"; exit 1; fi
done

if [ -n "$HOST" ]; then
    DEST=/media/BOOT/spore/maps
    ssh "root@$HOST" "mkdir -p $DEST"
    scp -O -r "${ITEMS[@]}" "root@$HOST:$DEST/"
    echo "copied ${#ITEMS[@]} item(s) to $HOST:$DEST"
elif [ -d /Volumes/BOOT ]; then
    DEST=/Volumes/BOOT/spore/maps
    mkdir -p "$DEST"
    cp -R "${ITEMS[@]}" "$DEST/"
    echo "copied ${#ITEMS[@]} item(s) to $DEST"
else
    echo "no --host given and no SD card at /Volumes/BOOT"; exit 1
fi
