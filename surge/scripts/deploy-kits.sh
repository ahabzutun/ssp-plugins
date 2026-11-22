#!/bin/bash
# Copy kit folders to the SSP: every subfolder of <folder> becomes a kit.
#   scripts/deploy-kits.sh <ssp-host-or-ip> <folder>   over the network
#   scripts/deploy-kits.sh "" <folder>                 to a mounted SD card (/Volumes/BOOT)
set -e
HOST="$1"; SRC="${2:?usage: deploy-kits.sh <ssp-ip or \"\"> <folder with kit folders>}"
if [ -n "$HOST" ]; then
    ssh "root@$HOST" mkdir -p /media/BOOT/surge/kits
    for d in "$SRC"/*/; do scp -O -r "${d%/}" "root@$HOST:/media/BOOT/surge/kits/"; done
    echo "copied kits to $HOST:/media/BOOT/surge/kits"
elif [ -d /Volumes/BOOT ]; then
    mkdir -p /Volumes/BOOT/surge/kits
    for d in "$SRC"/*/; do cp -R "${d%/}" /Volumes/BOOT/surge/kits/; done
    echo "copied kits to /Volumes/BOOT/surge/kits"
else
    echo "no SSP host given and no SD card at /Volumes/BOOT"; exit 1
fi
