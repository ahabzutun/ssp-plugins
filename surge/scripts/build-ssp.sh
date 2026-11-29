#!/bin/bash
# Cross-compile the Surge SSP plugin -> build-ssp/surge.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh surge "$@"
