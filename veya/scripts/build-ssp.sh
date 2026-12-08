#!/bin/bash
# Cross-compile the Veya SSP plugin -> build-ssp/veya.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh veya "$@"
