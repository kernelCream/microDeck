// The PC's Core 1 (tools/host/core1_host.cpp) at the other end of the emulator's second serial port:
//   core1d <port> <folder for the card>
// Commands on stdin: "down N", "up N" (raw key numbers), "low FILE" (its screen as a PNG), "card 0|1", "wire 0|1".
#include "../host/host.h"
#include "core1.h"
#include "os.h"
#include "port.h"
#include <arpa/inet.h>
#include <chrono>
#include <iostream>
#include <netinet/tcp.h>
#include <sstream>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

static c1::Port *s_p;
static std::string s_dir;
static bool s_card = true;
namespace c1 { void attach(Port *p) { s_p = p; } void light(int) {} void blit_frame(const uint16_t *) {} }
namespace os { uint32_t millis() { using namespace std::chrono; static const auto t0 = steady_clock::now(); return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - t0).count(); } }
namespace port { const char *sd_dir() { return s_card ? s_dir.c_str() : nullptr; } bool sd_mount() { return s_card = true; } bool sd_unmount() { s_card = false; return true; } }

int main(int c, char **v)
{
    if (c < 3) return 2;
    s_dir = v[2];
    sockaddr_in a = {};
    a.sin_family = AF_INET, a.sin_port = htons((uint16_t)atoi(v[1])), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int fd = -1;
    for (int i = 0; i < 100; i++) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (!connect(fd, (sockaddr *)&a, sizeof a)) break;
        close(fd), fd = -1, usleep(100000);
    }
    if (fd < 0) { std::cerr << "no emulator\n"; return 1; }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    host::core1_start(0);
    std::thread([fd] { uint8_t b[2048]; for (;;) { const int k = s_p->read(b, sizeof b, 50); if (k > 0 && ::write(fd, b, (size_t)k) != k) exit(0); } }).detach();
    std::thread([fd] { uint8_t b[2048]; for (;;) { const ssize_t k = ::read(fd, b, sizeof b); if (k <= 0) exit(0); s_p->write(b, (size_t)k); } }).detach();
    for (std::string l; std::getline(std::cin, l);) {
        std::istringstream s(l);
        std::string w, f;
        int n = 0;
        s >> w;
        if (w == "low") { s >> f; host::png(f, host::lower(), 240, 135, 2); }
        else { s >> n; if (w == "down") host::key(n, true); else if (w == "up") host::key(n, false); else if (w == "card") s_card = n; else if (w == "wire") host::cut_wire(!n); }
        std::cout << "ok" << std::endl;
    }
}
