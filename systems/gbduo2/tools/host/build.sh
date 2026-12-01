#!/bin/bash
# PC tools for GBDuo 2 (no hardware needed). Builds into build/.
set -e
cd "$(dirname "$0")"
S=../../shared
mkdir -p build out
CF="-O2 -g -w -DGL_DEBUG -I$S/gbcores -I$S/gblink -Ishim -DMINIGB_APU_AUDIO_FORMAT_S16SYS=1"
for c in gb_dmg gb_cgb apu minigb_apu; do
    [ build/$c.o -nt $S/gbcores/$c.c ] && [ build/$c.o -nt $S/gbcores/gbcore.inc ] && [ build/$c.o -nt $S/gbcores/gbcore.h ] || gcc $CF -c $S/gbcores/$c.c -o build/$c.o
done
CORES="build/gb_dmg.o build/gb_cgb.o build/apu.o build/minigb_apu.o"
g++ -std=c++17 $CF -I$S/video -o build/cydshot cydshot.cpp $CORES
g++ -std=c++17 $CF -o build/lockstep lockstep.cpp $S/gblink/leader.cpp $S/gblink/follower.cpp $CORES -lpthread
echo built
