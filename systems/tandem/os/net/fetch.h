// A web request for an app: the way out that curl takes (kernel/cmds/net.cpp), with the certificate checked.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace net {
struct Request {
    std::string url, method = "GET", body;
    std::vector<std::string> headers;      // "Name: value"
    int quiet_ms = 30000;                  // how long the other side may say nothing
};
struct Reply { int code = 0; std::string type; };   // code 0: it never answered
// The body goes to sink as it comes (Reply::code is known by then); false from it ends the request. Returns 0, or what curl would:
// 6 no such name, 7 and 28 can't be reached, 35 and 60 TLS and its certificate, 52 no answer in time, 130 the process was told to stop.
// Give it a process of its own with 28 KB of stack: killing that is how it's stopped early.
int fetch(const Request &q, Reply *r, const std::function<bool(const char *, size_t)> &sink);
}  // namespace net
