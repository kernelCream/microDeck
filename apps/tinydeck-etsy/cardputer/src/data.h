#pragma once
#include <Arduino.h>
#include "orders.h"

// Shipped-order history, delivery tracking and payouts, kept on the SD card.
namespace data {

void begin();  // open this shop's tables (call after store::begin and config load)

// Bring the shipped list up to date (full rebuild the first time, then only
// changes). Also refreshes Etsy's delivered / not delivered flags.
bool syncShipped(String& err);
void forceFullResync();  // next syncShipped rebuilds everything

// One slice of background work: a USPS lookup or a page of the payout ledger.
// Returns true if something on screen may have changed.
bool backgroundStep();
void rescanPayouts();
void refreshAccount();  // re-read balance, pending payments and order counts now
void checkPayoutsNow();  // look for new payouts on the next background step (not in 30 minutes)
void updatePending();   // recompute pending after the open-order list changes

// Full order for a row of the shipped list (SD cache, else fetched from Etsy).
bool loadShipped(int idx, Order& o, String& err);

}  // namespace data
