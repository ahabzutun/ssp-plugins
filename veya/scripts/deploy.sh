#!/bin/bash
# Copy veya.so to the SSP (common/scripts/deploy.sh) and the shipped tunings to
# /media/BOOT/veya/tunings (files of the same name are replaced, tunings of your own are left alone),
# then restart the SSP.
#   scripts/deploy.sh <ssp-host-or-ip>   over the network (as root), checksum compared
#   scripts/deploy.sh                    to a mounted SD card (/Volumes/BOOT)
set -e
cd "$(dirname "$0")/.."
../common/scripts/deploy.sh veya "$@"
if [ -n "$1" ]; then
    # COPYFILE_DISABLE: no macOS ._ files in the archive
    COPYFILE_DISABLE=1 tar -C tunings -cf - . | ssh "root@$1" "mkdir -p /media/BOOT/veya/tunings && tar -C /media/BOOT/veya/tunings -xf - && sync"
    echo "tunings copied to $1:/media/BOOT/veya/tunings"
else
    mkdir -p /Volumes/BOOT/veya/tunings && cp tunings/* /Volumes/BOOT/veya/tunings/
    echo "tunings copied to /Volumes/BOOT/veya/tunings"
fi
