// Host test driver: runs the tandem kernel + userland in a PC terminal.
//   tdsh                      login prompt (like the device)
//   tdsh -u tandem           a shell as that user, no login
//   tdsh -u tandem -c 'cmd'  run one command line
// Environment: TANDEM_ROOT (default ./rootfs) holds the root filesystem.
#include "os.h"
#include "vfs.h"
#include "users.h"
#include "port.h"
#include "init.h"
#include <signal.h>
#include <thread>
#include <unistd.h>
#include <termios.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/ioctl.h>

static termios g_saved;
static bool g_raw = false;
static void restore() { if (g_raw) tcsetattr(0, TCSANOW, &g_saved); }

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);   // lwIP has no such thing: a closed socket is just an error there
    std::string user, cmd;
    bool have_cmd = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-u") && i + 1 < argc) user = argv[++i];
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) { cmd = argv[++i]; have_cmd = true; }
    }
    os::kernel_init();
    if (isatty(0)) {
        tcgetattr(0, &g_saved);
        termios t = g_saved;
        cfmakeraw(&t);
        t.c_oflag |= OPOST | ONLCR;
        tcsetattr(0, TCSANOW, &t);
        g_raw = true;
        atexit(restore);
        winsize ws;
        if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col) os::tty_set_winsize(ws.ws_row, ws.ws_col);
    }
    // the host terminal already turns \n into \r\n
    os::tty_set_output([](const char *s, size_t n) {
        std::string o;
        for (size_t i = 0; i < n; i++)
            if (!(s[i] == '\r' && i + 1 < n && s[i + 1] == '\n')) o += s[i];
        fwrite(o.data(), 1, o.size(), stdout);
        fflush(stdout);
    });
    std::thread([] {
        char b[256];
        for (;;) {
            ssize_t k = read(0, b, sizeof b);
            if (k <= 0) {
                // EOF on a pipe: a ^D for the reader
                char eot = 4;
                for (int i = 0; i < 50; i++) { os::tty_input(&eot, 1); usleep(20000); }
                return;
            }
            os::tty_input(b, (size_t)k);
        }
    }).detach();
    int st = init::boot(user, have_cmd ? &cmd : nullptr);
    restore();
    _exit(st);
}
