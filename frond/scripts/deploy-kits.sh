#!/bin/bash
# Copy kit folders to the SSP: every subfolder of <folder> becomes a Frond kit.
#   scripts/deploy-kits.sh <ssp-host-or-ip> [folder]   over the network (default folder: kits/)
#   scripts/deploy-kits.sh "" [folder]                 to a mounted SD card (/Volumes/BOOT)
set -e
cd "$(dirname "$0")/.."
HOST="$1"; SRC="${2:-kits}"
if [ -n "$HOST" ]; then
    ssh "root@$HOST" mkdir -p /media/BOOT/frond/kits /media/BOOT/samples
    for d in "$SRC"/*/; do scp -O -r "${d%/}" "root@$HOST:/media/BOOT/frond/kits/"; done
    echo "copied kits to $HOST:/media/BOOT/frond/kits"
elif [ -d /Volumes/BOOT ]; then
    mkdir -p /Volumes/BOOT/frond/kits /Volumes/BOOT/samples
    for d in "$SRC"/*/; do cp -R "${d%/}" /Volumes/BOOT/frond/kits/; done
    echo "copied kits to /Volumes/BOOT/frond/kits"
else
    echo "no SSP host given and no SD card at /Volumes/BOOT"; exit 1
fi
