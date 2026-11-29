#!/bin/bash
# Cross-compile the Thrum SSP plugin -> build-ssp/thrum.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh thrum "$@"
