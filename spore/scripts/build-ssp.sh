#!/bin/bash
# Cross-compile the Spore SSP plugin -> build-ssp/spore.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh spore "$@"
