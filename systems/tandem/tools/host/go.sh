#!/bin/bash
# Builds, and only if that worked plays the scripts named (shots.sh).
cd "$(dirname "$0")" || exit 1
mkdir -p build
make -j8 build/sim > build/make.log 2>&1 || { grep -E "error|undefined|multiple definition" build/make.log | head -30; echo "build failed"; exit 1; }
grep "warning" build/make.log | grep -v "fread\|g_sink" | head
rm -f out/*.png.old; time ./shots.sh "$@"
