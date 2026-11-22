#!/bin/bash
# Copy surge.so to the SSP.
#   scripts/deploy.sh <ssp-host-or-ip>   over the network (scp as root, like TheTechnobear's scripts)
#   scripts/deploy.sh                    to a mounted SD card (/Volumes/BOOT)
# Restart the SSP afterwards so it rescans plugins.
set -e
cd "$(dirname "$0")/.."
SO=build-ssp/surge.so
[ -f "$SO" ] || { echo "build first: scripts/build-ssp.sh"; exit 1; }
if [ -n "$1" ]; then
    scp -O "$SO" "root@$1:/media/BOOT/plugins/surge.so"
    echo "copied to $1:/media/BOOT/plugins/surge.so"
elif [ -d /Volumes/BOOT/plugins ]; then
    cp "$SO" /Volumes/BOOT/plugins/surge.so
    echo "copied to /Volumes/BOOT/plugins/surge.so"
else
    echo "no SSP host given and no SD card at /Volumes/BOOT"; exit 1
fi
