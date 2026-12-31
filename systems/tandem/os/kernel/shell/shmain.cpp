// The shell's entry points: scripts, -c, the interactive loop; and the bash/sh programs.
#include "shell.h"
#include "../vfs.h"
#include "../util.h"
#include "../procfs.h"
#include <string.h>
#include <stdlib.h>

namespace sh {

Shell::Shell()
{
    start_ms = os::millis();
    auto setv = [&](const char *n, const std::string &v) {
        Var x;
        x.v.push_back(v);
        vars[n] = x;
    };
    setv("IFS", " \t\n");
    setv("PS1", "\\s-\\v\\$ ");
    setv("PS2", "> ");
    setv("PS4", "+ ");
    setv("OPTIND", "1");
    setv("BASH_VERSION", "5.2.21(1)-release");
    setv("BASH", "/bin/bash");
    setv("HOSTTYPE", "xtensa");
    setv("OSTYPE", "tandem");
    setv("MACHTYPE", "xtensa-esp32s3-tandem");
    Var a;
    a.array = true;
    a.v = {"5", "2", "21", "1", "release", "xtensa-esp32s3-tandem"};
    vars["BASH_VERSINFO"] = a;
    vars["BASH_VERSINFO"].readonly = true;
    vars["\x01pid"].v = {std::to_string(os::self()->pid)};
    my_pgid = os::self()->pgid;
}

Shell::~Shell() {}

int Shell::run_source_text(const std::string &src, const std::string &name) { return run_string(src, name); }

int Shell::run_string(const std::string &text, const std::string &name)
{
    std::string src = text;
    size_t pos = 0;
    int line = 1;
    int st = 0;
    for (;;) {
        NodeP n;
        std::string err;
        int before = line;
        ParseStatus ps = parse_one(src, pos, &n, &err, &line);
        if (ps == P_EOF) break;
        if (ps == P_INCOMPLETE) {
            os::eprintf("%s: line %d: syntax error: unexpected end of file\n", name.empty() ? arg0.c_str() : name.c_str(), line);
            return status = 2;
        }
        if (ps == P_ERROR) {
            os::eprintf("%s: line %d: %s\n", name.empty() ? arg0.c_str() : name.c_str(), before, err.c_str());
            status = 2;
            if (!interactive_) { exiting = !is_subshell || true; exit_code = 2; }
            return 2;
        }
        if (o_verbose) os::eprintf("%s\n", n->src.c_str());
        st = run(n);
        if (exiting || returning || interrupted || breaking || continuing) break;
    }
    return st;
}

int Shell::run_file(const std::string &path, const std::vector<std::string> &args, bool source)
{
    std::string data;
    int e = vfs::read_file(path, &data, 1024 * 1024);
    if (e) {
        os::eprintf("%s: %s: %s\n", arg0.c_str(), path.c_str(), os::errstr(e));
        return source ? 1 : 127;
    }
    if (source) {
        std::vector<std::string> saved = pos;
        if (!args.empty()) pos = args;
        bool had = vars.count("\x01sourcing");
        vars["\x01sourcing"].v = {"1"};
        int st = run_string(data, path);
        if (!had) vars.erase("\x01sourcing");
        returning = false;
        if (!args.empty()) pos = saved;
        return st;
    }
    arg0 = path;
    pos = args;
    return run_string(data, path);
}

static bool ends_with_word(const std::string &s, const char *w)
{
    std::string t = util::trim(s);
    size_t n = strlen(w);
    return t.size() >= n && !t.compare(t.size() - n, n, w) && (t.size() == n || !isalnum((unsigned char)t[t.size() - n - 1]));
}

int Shell::interactive()
{
    interactive_ = true;
    o_monitor = true;
    os::Proc *me = os::self();
    // the interactive shell survives ^C/^Z/^\ and leads its own process group
    me->sigcatch |= 1u << os::sig::INT;
    me->sigignore |= 1u << os::sig::TSTP | 1u << os::sig::TTOU | 1u << os::sig::TTIN | 1u << os::sig::QUIT | 1u << os::sig::TERM;
    my_pgid = me->pgid;
    os::tty_set_fg(my_pgid);
    if (!editor) editor = std::make_shared<LineEditor>();
    load_history();
    std::string acc;
    bool eof_warned = false;
    for (;;) {
        reap_jobs(true);
        run_traps();
        if (exiting) break;
        interrupted = false;
        me->sigpend &= ~(1u << os::sig::INT);
        os::tty_set_fg(my_pgid);
        int r, c;
        os::tty_winsize(&r, &c);
        std::string ps = acc.empty() ? get("PS1") : get("PS2");
        std::string line;
        const os::TtyP at = os::ctty();   // whoever drew the terminal may want to know that what ran has ended (the Editor does)
        if (acc.empty()) at->status = status, at->prompts++, at->prompting = true;
        const bool got = read_line(prompt(ps), &line);
        at->prompting = false;
        if (!got) {
            if (!acc.empty()) {
                os::eprintf("%s: syntax error: unexpected end of file\n", arg0.c_str());
                acc.clear();
                continue;
            }
            bool stopped = false;
            for (auto &j : jobs) if (j->state == Job::STOPPED) stopped = true;
            if (stopped && !eof_warned) { os::eprintf("There are stopped jobs.\n"); eof_warned = true; continue; }
            if (o_ignoreeof) { os::eprintf("Use \"%s\" to leave the shell.\n", login ? "logout" : "exit"); continue; }
            os::eprintf("%s\n", login ? "logout" : "exit");
            break;
        }
        eof_warned = false;
        if (line == "\x03") { acc.clear(); status = 130; continue; }
        if (!history_expand(line)) { continue; }
        if (!acc.empty()) {
            const char *joins[] = {"do", "then", "else", "{", "in", "|", "&&", "||", "(", nullptr};
            bool space = false;
            for (int k = 0; joins[k]; k++) if (ends_with_word(acc, joins[k])) space = true;
            if (util::trim(acc).empty()) space = true;
            acc += line + "\n";
            (void)space;
        } else acc = line + "\n";
        // complete?
        std::string tmp = acc;
        size_t p = 0;
        int ln = 1;
        bool incomplete = false;
        for (;;) {
            NodeP n;
            std::string err;
            ParseStatus ps2 = parse_one(tmp, p, &n, &err, &ln);
            if (ps2 == P_INCOMPLETE) { incomplete = true; break; }
            if (ps2 != P_OK) break;
        }
        if (incomplete) continue;
        // history: one entry, newlines joined sensibly
        {
            std::string h;
            auto ls = util::split(acc, '\n');
            for (auto &l : ls) {
                if (l.empty()) continue;
                if (h.empty()) { h = l; continue; }
                bool sp = false;
                for (const char *w : {"do", "then", "else", "{", "in", "|", "&&", "||", "("}) if (ends_with_word(h, w)) sp = true;
                h += (sp ? " " : "; ") + l;
            }
            add_history(h);
        }
        std::string text = acc;
        acc.clear();
        run_string(text, arg0);
        breaking = continuing = 0;
        returning = false;
        if (interrupted) { os::write(1, "\n", 1); }
        if (exiting) break;
    }
    run_exit_trap();
    if (login) {
        std::string lo = get("HOME") + "/.bash_logout";
        if (vfs::exists(lo)) run_file(lo, {}, true);
    }
    return exiting ? exit_code : status;
}

int Shell::main(int argc, char **argv)
{
    import_env(os::self()->env);
    arg0 = argv[0];
    if (arg0[0] == '-') { login = true; arg0 = arg0.substr(1); }
    std::string base = vfs::basename(arg0);
    std::string cmd;
    bool have_c = false, force_i = false, norc = false, noprofile = false, read_stdin = false;
    std::string rcfile;
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if (a == "--login") { login = true; continue; }
        if (a == "--norc") { norc = true; continue; }
        if (a == "--noprofile") { noprofile = true; continue; }
        if (a == "--posix") continue;
        if (a == "--rcfile" || a == "--init-file") { if (i + 1 < argc) rcfile = argv[++i]; continue; }
        if (a == "--version") {
            os::printf("GNU bash-compatible dsh, version 5.2.21(1)-release (xtensa-esp32s3-tandem)\n"
                       "This is the Tandem shell. It runs bash scripts; it is not GNU bash.\n");
            return 0;
        }
        if (a == "--help") {
            os::printf("Usage:\t%s [option] ...\n\t%s [option] script-file ...\nShell options:\n\t-ilrsD or -c command or -O shopt_option\n"
                       "\t-e -u -x -v -n -f -C and -o option, as for `set'\n", base.c_str(), base.c_str());
            return 0;
        }
        if ((a[0] == '-' || a[0] == '+') && a.size() > 1) {
            bool on = a[0] == '-';
            for (size_t k = 1; k < a.size(); k++) {
                switch (a[k]) {
                    case 'c': have_c = true; break;
                    case 'i': force_i = true; break;
                    case 'l': login = true; break;
                    case 's': read_stdin = true; break;
                    case 'e': o_errexit = on; break;
                    case 'u': o_nounset = on; break;
                    case 'x': o_xtrace = on; break;
                    case 'v': o_verbose = on; break;
                    case 'n': o_noexec = on; break;
                    case 'f': o_noglob = on; break;
                    case 'C': o_noclobber = on; break;
                    case 'a': o_allexport = on; break;
                    case 'o':
                        if (i + 1 < argc) {
                            std::string o = argv[++i];
                            if (o == "errexit") o_errexit = on;
                            else if (o == "pipefail") o_pipefail = on;
                            else if (o == "nounset") o_nounset = on;
                            else if (o == "xtrace") o_xtrace = on;
                            else if (o == "noglob") o_noglob = on;
                        }
                        break;
                    case 'O': if (i + 1 < argc) { std::string o = argv[++i]; if (o == "nullglob") s_nullglob = on; else if (o == "extglob") s_extglob = on; else if (o == "dotglob") s_dotglob = on; } break;
                    default: os::eprintf("%s: -%c: invalid option\n", base.c_str(), a[k]); return 2;
                }
            }
            continue;
        }
        break;
    }
    // environment the shell maintains
    std::string pwd = get("PWD");
    if (pwd.empty() || vfs::abspath(pwd) != os::self()->cwd) set("PWD", os::self()->cwd);
    export_var("PWD", true);
    long long lvl = 0;
    util::to_long(get("SHLVL"), &lvl);
    set("SHLVL", std::to_string(lvl + 1));
    export_var("SHLVL", true);
    if (!isset("PATH")) { set("PATH", "/usr/local/bin:/usr/bin:/bin"); }
    set("PPID", std::to_string(os::self()->ppid));
    vars["PPID"].readonly = true;

    if (have_c) {
        if (i >= argc) { os::eprintf("%s: -c: option requires an argument\n", base.c_str()); return 2; }
        cmd = argv[i++];
        if (i < argc) arg0 = argv[i++];
        for (; i < argc; i++) pos.push_back(argv[i]);
        int st = run_string(cmd, arg0);
        run_exit_trap();
        return exiting ? exit_code : st;
    }
    if (i < argc && !read_stdin) {
        std::string file = argv[i++];
        std::vector<std::string> args;
        for (; i < argc; i++) args.push_back(argv[i]);
        arg0 = file;
        int st = run_file(file, args);
        run_exit_trap();
        return exiting ? exit_code : st;
    }
    for (; i < argc; i++) pos.push_back(argv[i]);
    bool inter = force_i || (os::isatty(0) && os::isatty(2));
    if (!inter) {
        // a script on stdin, run line by line as it arrives
        interactive_ = false;
        if (!editor) editor = std::make_shared<LineEditor>();
        std::string acc, line;
        while (read_line("", &line)) {
            acc += line + "\n";
            std::string tmp = acc;
            size_t p = 0;
            int ln = 1;
            bool incomplete = false;
            for (;;) {
                NodeP n;
                std::string err;
                ParseStatus ps = parse_one(tmp, p, &n, &err, &ln);
                if (ps == P_INCOMPLETE) { incomplete = true; break; }
                if (ps != P_OK) break;
            }
            if (incomplete) continue;
            std::string t = acc;
            acc.clear();
            run_string(t, arg0);
            if (exiting) break;
        }
        if (!acc.empty() && !exiting) run_string(acc, arg0);
        run_exit_trap();
        return exiting ? exit_code : status;
    }
    interactive_ = true;
    if (arg0 == "sh" || base == "sh") vars["PS1"].v = {"\\$ "};
    // startup files
    if (login && !noprofile) {
        if (vfs::exists("/etc/profile")) run_file("/etc/profile", {}, true);
        std::string h = get("HOME");
        for (const char *f : {"/.bash_profile", "/.bash_login", "/.profile"}) {
            if (vfs::exists(h + f)) { run_file(h + f, {}, true); break; }
        }
    } else if (!norc) {
        if (!rcfile.empty()) run_file(rcfile, {}, true);
        else {
            if (vfs::exists("/etc/bash.bashrc")) run_file("/etc/bash.bashrc", {}, true);
            std::string rc = get("HOME") + "/.bashrc";
            if (vfs::exists(rc)) run_file(rc, {}, true);
        }
    }
    exiting = false;
    return interactive();
}

int shell_main(int argc, char **argv)
{
    Shell sh;
    return sh.main(argc, argv);
}

}  // namespace sh

// the programs
DCMD(bash, 20, "GNU Bourne-Again SHell compatible command interpreter") { return sh::shell_main(argc, argv); }
DCMD_ALIAS(sh_, "sh", cmd_bash, 20, "command interpreter (shell)")
DCMD_ALIAS(dash_, "dash", cmd_bash, 20, "command interpreter (shell)")
DCMD_ALIAS(rbash_, "rbash", cmd_bash, 20, "command interpreter (shell)")
