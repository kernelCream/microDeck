#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <functional>
#include <vector>
#include "orders.h"
#include "ship.h"

namespace etsy {

enum class Filter { ToShip, Shipped };

struct FetchResult {
    std::vector<Order> orders;
    int total = 0;  // Etsy's count of all matching receipts (may exceed orders.size())
};

// Fetch receipts, newest first. Refreshes the access token as needed.
bool fetchOrders(Filter f, int maxOrders, FetchResult& out, String& err);

// Stream shipped receipts page by page (newest created first). `query` is
// extra filter params, e.g. "min_last_modified=...". The callback gets each
// parsed order; return false from it to stop early.
bool forEachShipped(const String& query, const std::function<bool(const Order&)>& cb, int& total, String& err);

// IDs of shipped receipts Etsy has not marked delivered (created >= minCreated, 0 = all).
bool fetchUndelivered(time_t minCreated, std::vector<uint64_t>& ids, String& err);

// One receipt by id.
bool fetchReceipt(uint64_t id, Order& o, String& err);

// The newest ledger entry seen in a scan: its running balance is the account balance.
struct LedgerLatest {
    bool found = false;
    int64_t seq = 0;
    int64_t balance = 0;  // minor units
    time_t at = 0;
    String cur;
};

// Payment account ledger entries created in [from, to] that are payouts to the bank.
// If `latest` is given, it is updated with the newest entry in the window.
bool fetchPayouts(time_t from, time_t to, std::vector<Payout>& out, int& scanned, String& err,
                  LedgerLatest* latest = nullptr);

// All-time order counts. -1 where Etsy didn't say.
struct OrderCounts {
    int received = -1;   // every receipt on the shop
    int canceled = -1;
    int itemsSold = -1;  // Etsy's transaction_sold_count
};
bool fetchOrderCounts(OrderCounts& c, String& err);

// A receipt's payment minus card processing fees, in minor units (divisor 100,
// or 1 for JPY). Sales tax and Etsy's transaction fee still come out of it.
bool fetchReceiptNet(uint64_t receiptId, int64_t& net, String& cur, String& err);

// Shop name and creation time (stored into cfg.shopName / returned).
bool fetchShopName(String& err);
bool fetchShopCreated(time_t& created, String& err);

// Debug: GET an API path and return the raw body (truncated).
bool rawGet(const String& path, String& body, String& err);

// Summary row for the shipped list.
ShipRow toRow(const Order& o);

}  // namespace etsy
