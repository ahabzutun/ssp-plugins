#!/bin/bash
# Copy pack folders (made with trip-pack) to the SSP's card.
#   scripts/deploy-packs.sh <ssp-host> <pack-dir>...      e.g. scripts/deploy-packs.sh ssp-wifi ~/packs/forest
# The SSP has no sftp server: the folders go over ssh as a tar stream.
set -e
HOST="$1"; shift || true
[ -n "$HOST" ] && [ $# -gt 0 ] || { echo "usage: scripts/deploy-packs.sh <ssp-host> <pack-dir>..."; exit 1; }
for d in "$@"; do
    d="${d%/}"
    [ -f "$d/pack.trip" ] || { echo "$d: no pack.trip, skipped"; continue; }
    name="$(basename "$d")"
    echo "-> $HOST:/media/BOOT/trip/packs/$name ($(du -sh "$d" | cut -f1))"
    ssh "root@$HOST" "mkdir -p '/media/BOOT/trip/packs/$name'"
    tar -C "$d" -cf - . | ssh "root@$HOST" "tar -C '/media/BOOT/trip/packs/$name' -xf - && sync"
done
echo "done: open PACKS on the module (or press Pack >)"
