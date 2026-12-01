// TinyDeck Aquarium, the Cardputer side: runs instead of UMBRA when TinyDeck Home launches the
// aquarium (they share a slot). Takes over after the hardware is up.
#pragma once
namespace aqapp {
void run();   // never returns (the tasks run on)
}
