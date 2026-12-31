// pid 1: boot the userland, run getty/login on the console, restart it when the session ends.
#pragma once
#include <string>

namespace init {
// user: start a shell for that user directly (tests); cmd: run it with bash -c and return its status.
int boot(const std::string &user, const std::string *cmd);
// The desktop instead of a login; desktop() starts it (wm::start).
void boot_desktop(void (*desktop)());
// The login dialogue on the current tty. Returns the user's shell exit status.
int login_session(bool show_issue);
// Start a login shell for user on this tty and wait for it.
int run_session(const std::string &user, bool login_shell, const std::string *cmd);
std::string read_secret(const char *prompt);   // no echo
}
