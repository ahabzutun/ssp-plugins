#!/bin/bash
# Build and run the engine tests natively, then two renders of the test sound (4 channels, a chord
# per channel that changes every 4 s, plus a short white-noise burst every 2 s - part of the
# input, to hear transients being frozen):
#   build-desktop/render.wav  freezes per channel (FL 2-9 s, FR 4-12 s, RL and RR from 7 s)
#   build-desktop/morph.wav   (no noise bursts) layers A-D captured at 1.5 / 5.5 / 9.5 / 13.5 s on all channels, frozen
#                             from 14 s, then the morph moves A -> B -> C -> D -> A (front + flow)
#   build-desktop/room.wav    the morph render with Room on: spread 0.8, rotating 0.1 turns per second
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/sora-tests
./build-desktop/sora-render --freeze 0:2:9 --freeze 1:4:12 --freeze 2:7 --freeze 3:7.3 - build-desktop/render.wav
./build-desktop/sora-render --seconds 34 --clean --hold --drift 0.15 --glide 1.2 --front 0.3 --flow 1 \
    --grab all:0:1.5 --grab all:1:5.5 --grab all:2:9.5 --grab all:3:13.5 --freeze all:14 \
    --morph 14:0 --morph 16:1 --morph 20:2 --morph 24:3 --morph 28:0 - build-desktop/morph.wav
./build-desktop/sora-render --seconds 34 --clean --hold --drift 0.15 --glide 1.2 --front 0.3 --flow 1 --room 0.8:0.4 \
    --grab all:0:1.5 --grab all:1:5.5 --grab all:2:9.5 --grab all:3:13.5 --freeze all:14 \
    --morph 14:0 --morph 16:1 --morph 20:2 --morph 24:3 --morph 28:0 - build-desktop/room.wav
