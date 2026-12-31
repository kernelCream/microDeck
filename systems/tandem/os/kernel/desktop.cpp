// Booting into the desktop: the userland, the network, Core 1, then the windows.
#include "init.h"
#include "core1.h"
#include "net.h"
#include "os.h"
#include "port.h"
#include "users.h"
#include "vfs.h"
#include <stdlib.h>
#include <time.h>

namespace disp { std::string about(); }   // the panel's (cyd/main/panel.cpp)
namespace init {
void boot_desktop(void (*desktop)())
{
    os::init_waits(false);
    vfs::settle_later(true);
    vfs::init();
    users::first_boot();
    std::string tz;
    vfs::read_file("/etc/TZ", &tz);
    while (!tz.empty() && tz.back() == '\n') tz.pop_back();
    setenv("TZ", tz.empty() ? "UTC0" : tz.c_str(), 1);
    tzset();
    c1::start();
    net::start();
    os::dmesg_log(disp::about().c_str());
    os::dmesg_log("tandem: userland started");
    desktop();
}
}
