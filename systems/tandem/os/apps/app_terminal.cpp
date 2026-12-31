// The terminal: a shell (or any command) in a window. All of it is in ui/termview.cpp.
#include "termview.h"

using namespace wm;

namespace {
struct Terminal : App {
    TermView v;
    int period() override { return 530; }
    bool tick() override
    {
        v.blink = !v.blink;
        if (v.ended()) quit();
        return focused();
    }
    void opened(const std::string &arg) override { ui.typing = terminal = true; v.start(arg, "", ui.body(), [this] { poke(); }); }
    bool event(Event &e) override { ui.typing = true; return v.event(e); }
    void view() override
    {
        ui.typing = true;
        if (!ui.drawing) return;
        v.draw(ui.g, ui.body(), focused());
        const std::string t = v.title();
        if (!t.empty()) title(t);
    }
    std::vector<Hint> hints() override
    {
        return {{"Fn arrows", "Move, history"}, {"Tab", "Complete"}, {"Ctrl C", "Stop it"}, {"Fn [ ]", "Scroll"}, {"Opt V", "Paste"}, {"Ctrl - =", "Text size"}};
    }
};
}  // namespace
TANDEM_APP(terminal, "Terminal", I_TERMINAL, 0x3E4A60, Terminal, 16, 1, true, "The command line: a bash shell and 200 commands")
