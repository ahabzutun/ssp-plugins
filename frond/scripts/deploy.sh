#!/bin/bash
# Copy frond.so to the SSP (common/scripts/deploy.sh), then restart the SSP.
#   scripts/deploy.sh <ssp-host-or-ip>   over the network (as root), checksum compared
#   scripts/deploy.sh                    to a mounted SD card (/Volumes/BOOT)
cd "$(dirname "$0")/.." && exec ../common/scripts/deploy.sh frond "$@"
