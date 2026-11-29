#!/bin/bash
# Cross-compile the Trip SSP plugin -> build-ssp/trip.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh trip "$@"
