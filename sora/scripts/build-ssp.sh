#!/bin/bash
# Cross-compile the Sora SSP plugin -> build-ssp/sora.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh sora "$@"
