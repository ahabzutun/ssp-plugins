#!/bin/bash
# Copy pack folders (made by tools/hypha-pack.py) to the SSP: every subfolder of <folder> is a pack.
#   scripts/deploy-packs.sh <ssp-host-or-ip> <folder>   over the network
#   scripts/deploy-packs.sh "" <folder>                 to a mounted SD card (/Volumes/BOOT)
set -e
HOST="$1"; SRC="${2:?usage: deploy-packs.sh <ssp-ip or \"\"> <folder with pack folders>}"
if [ -n "$HOST" ]; then
    ssh "root@$HOST" mkdir -p /media/BOOT/hypha/packs
    for d in "$SRC"/*/; do scp -O -r "${d%/}" "root@$HOST:/media/BOOT/hypha/packs/"; done
    echo "copied packs to $HOST:/media/BOOT/hypha/packs"
elif [ -d /Volumes/BOOT ]; then
    mkdir -p /Volumes/BOOT/hypha/packs
    for d in "$SRC"/*/; do cp -R "${d%/}" /Volumes/BOOT/hypha/packs/; done
    echo "copied packs to /Volumes/BOOT/hypha/packs"
else
    echo "no SSP host given and no SD card at /Volumes/BOOT"; exit 1
fi
