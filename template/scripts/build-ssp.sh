#!/bin/bash
# Cross-compile the Tmpl SSP plugin -> build-ssp/tmpl.so (common/scripts/build-ssp.sh)
cd "$(dirname "$0")/.." && exec ../common/scripts/build-ssp.sh tmpl "$@"
