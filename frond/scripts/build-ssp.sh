#!/bin/bash
# Cross-compile the Frond SSP plugin -> build-ssp/frond.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh frond "$@"
