#!/bin/bash
# Copy a module's plugin to the SSP. Run from the module's folder (its scripts/deploy.sh does):
#   common/scripts/deploy.sh <name> <ssp-host-or-ip>   over the network (as root), checksum compared
#   common/scripts/deploy.sh <name>                    to a mounted SD card (/Volumes/BOOT)
# Restart the SSP afterwards so it rescans plugins. (Or install it from SSP Manager: the staging
# folder links to build-ssp/<name>.so.) Don't rebuild while a copy is running.
set -e
NAME="$1"
HOST="$2"
[ -n "$NAME" ] || { echo "usage: $0 <name> [ssp-host]"; exit 1; }
SO="build-ssp/$NAME.so"
[ -f "$SO" ] || { echo "build first: scripts/build-ssp.sh"; exit 1; }
if [ -n "$HOST" ]; then
    # the SSP has no sftp-server: stream through ssh into a temporary name, then move it in place
    SNAP=$(mktemp)
    cp "$SO" "$SNAP"  # a rebuild during the copy can't mix two builds
    want=$(md5 -q "$SNAP" 2>/dev/null || md5sum "$SNAP" | cut -d' ' -f1)
    ssh "root@$HOST" "cat > /media/BOOT/plugins/$NAME.so.new && mv /media/BOOT/plugins/$NAME.so.new /media/BOOT/plugins/$NAME.so && sync" < "$SNAP"
    got=$(ssh "root@$HOST" "md5sum /media/BOOT/plugins/$NAME.so" | cut -d' ' -f1)
    rm -f "$SNAP"
    [ "$want" = "$got" ] || { echo "copy to $HOST differs ($want vs $got): run it again"; exit 1; }
    echo "copied to $HOST:/media/BOOT/plugins/$NAME.so ($want)"
elif [ -d /Volumes/BOOT/plugins ]; then
    cp "$SO" "/Volumes/BOOT/plugins/$NAME.so"
    echo "copied to /Volumes/BOOT/plugins/$NAME.so"
else
    echo "no SSP host given and no SD card at /Volumes/BOOT"; exit 1
fi
