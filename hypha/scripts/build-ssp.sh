#!/bin/bash
# Cross-compile the Hypha SSP plugin -> build-ssp/hypha.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh hypha "$@"
