#!/bin/bash
# the PC tools: bot (growth per level), shot (the CYD's picture)
set -e
cd "$(dirname "$0")/../.."
S="shared/catalog.cpp shared/world.cpp shared/sim.cpp"
g++ -O2 -std=c++17 -Wall -Wno-unused-function -I shared shared/catalog.cpp tools/host/mkmesh.cpp -o tools/host/mkmesh
./tools/host/mkmesh > shared/meshes.cpp
G="shared/meshes.cpp shared/gfx.cpp shared/scene.cpp shared/ui.cpp shared/code_font.cpp"
g++ -O2 -std=c++17 -Wall -Wno-unused-function -Wno-address-of-packed-member -I shared $S tools/host/bot.cpp -o tools/host/bot
g++ -O2 -std=c++17 -Wall -Wno-unused-function -Wno-address-of-packed-member -I shared $S $G tools/host/shot.cpp -o tools/host/shot
