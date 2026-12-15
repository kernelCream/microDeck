// TinyDeck Home: the way back, when GBDuo 2 runs as an SD app from Home's "sd" slot (as
// apps/tinydeck-curbside's tdk_return.h, plus a save first). Hold G0 for 2 seconds, or pick
// "TinyDeck Home" in a menu: the game's battery save is written, the CYD is told to go home too, then
// this chip restarts into Home. A reset or power cycle also lands in Home. Flashed on its own (no Home
// on the chip), none of this does anything.
#pragma once

namespace home {
bool present();   // Home is on this chip (we run from one of its slots)
int link_baud();  // the link's speed: 5 Mbaud to a CYD-S3, 2 to the classic CYD (Home says which: NVS "tdk"/"cydkind")
void start();     // the next boot is Home; G0 held for 2 s goes there
void go();        // save, tell the CYD, restart into Home
}
