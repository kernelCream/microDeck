// The parts of the desktop the kernel calls, for the shell on its own.
#include <stdint.h>
#include <string>
namespace wm { void input_key(int, bool) {} void input_keys_lost() {} void refresh() {} }
namespace disp { std::string about() { return "none"; } }
