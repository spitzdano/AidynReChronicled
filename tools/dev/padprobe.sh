#!/usr/bin/env bash
# padprobe.sh: builds tools/dev/padprobe.cpp against the system's SDL2 and runs it (see the comments there).
#
#   tools/dev/padprobe.sh [--info] [--live] [--device N]
#
# Environment: PADPROBE_OUT=<file> for the report (default build/padprobe-report.txt). To see the pad the way SDL does
# without its own driver for it, run again with SDL_JOYSTICK_HIDAPI=0 in front.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
g++ -std=c++17 -O1 -Wall -Wextra -o build/padprobe tools/dev/padprobe.cpp $(pkg-config --cflags --libs sdl2) -pthread
export PADPROBE_OUT="${PADPROBE_OUT:-$PWD/build/padprobe-report.txt}"
exec build/padprobe "$@"
