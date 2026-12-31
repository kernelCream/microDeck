// Running the syntax tree: commands as processes, pipelines, redirections, jobs, functions.
#include "shell.h"
#include "../vfs.h"
#include "../util.h"
#include "../users.h"
#include "../procfs.h"
#include <string.h>
#include <stdlib.h>
#include <algorithm>

namespace sh {

bool file_test(char op, const std::string &path, Shell *sh);   // builtins.cpp

static const size_t SHELL_STACK = 20 * 1024;

// ---------------------------------------------------------------- helpers
static std::string strip_quotes_simple(const std::string &w)
{
    std::string r;
    for (size_t i = 0; i < w.size(); i++) {
        char c = w[i];
        if (c == '\'' ) { size_t e = w.find('\'', i + 1); r += w.substr(i + 1, e - i - 1); i = e == std::string::npos ? w.size() : e; continue; }
        if (c == '"') continue;
        if (c == '\\' && i + 1 < w.size()) { r += w[++i]; continue; }
        r += c;
    }
    return r;
}

std::string Shell::describe(const NodeP &n) const { return n ? n->src : ""; }

static int run_applet(const os::Cmd *c, const std::vector<std::string> &argv)
{
    std::vector<std::string> store = argv;
    std::vector<char *> av;
    for (auto &s : store) av.push_back(&s[0]);
    av.push_back(nullptr);
    int r = c->fn((int)store.size(), av.data());
    os::flush();
    return r;
}

// the shell's own Ctrl-C (interactive, no job in the foreground)
static bool sigint_pending()
{
    os::Proc *p = os::self();
    return p->sigpend & (1u << os::sig::INT);
}

void Shell::run_traps()
{
    for (;;) {
        int s = os::take_signal();
        if (!s) break;
        auto it = traps.find(s);
        if (it != traps.end() && !it->second.empty()) {
            int save = status;
            run_string(it->second, "trap");
            status = save;
        } else if (s == os::sig::INT) {
            if (interactive_) interrupted = true;
            else { exiting = true; exit_code = 130; }
        }
    }
}

void Shell::run_exit_trap()
{
    auto it = traps.find(0);
    if (it == traps.end() || it->second.empty()) return;
    std::string t = it->second;
    traps.erase(0);
    int save = status;
    bool ex = exiting;
    exiting = false;
    run_string(t, "trap");
    status = save;
    exiting = ex;
}

bool Shell::errexit_check(int st)
{
    if (st != 0 && o_errexit && !in_cond && !interactive_) {
        exiting = true;
        exit_code = st;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- redirections
static int open_target(const std::string &path, int flags, os::FileP *f, bool noclobber)
{
    if (noclobber && (flags & os::TRUNC)) {
        vfs::Stat st;
        if (vfs::stat(path, &st) == 0 && st.isreg()) return -EEXIST;
    }
    return vfs::open(path, flags, f, 0666);
}

bool Shell::apply_redirs(const std::vector<Redir> &rs, os::FileP saved[16], bool *mask)
{
    auto save = [&](int fd) {
        if (fd < 0 || fd >= 16) return;
        if (!mask[fd]) { saved[fd] = os::get(fd); mask[fd] = true; }
    };
    for (auto &r : rs) {
        int fd = r.fd;
        bool in = r.type == Redir::IN || r.type == Redir::DUPIN || r.type == Redir::HEREDOC || r.type == Redir::HERESTR || r.type == Redir::RDWR;
        if (fd < 0) fd = in ? 0 : 1;
        if (fd >= 16) {
            os::eprintf("%s: %d: Bad file descriptor\n", arg0.c_str(), fd);
            return false;
        }
        os::FileP f;
        if (r.type == Redir::HEREDOC || r.type == Redir::HERESTR) {
            auto mf = std::make_shared<os::MemFile>();
            if (r.type == Redir::HEREDOC) mf->data = r.expand_body ? expand_heredoc(r.body) : r.body;
            else mf->data = expand_str(r.word) + "\n";
            mf->path = "pipe:[heredoc]";
            save(fd);
            os::set(fd, mf);
            continue;
        }
        if (r.type == Redir::DUPIN || r.type == Redir::DUPOUT) {
            std::string w = expand_str(r.word);
            if (w == "-") { save(fd); os::set(fd, nullptr); continue; }
            bool move = !w.empty() && w.back() == '-';
            if (move) w.pop_back();
            long long src;
            if (util::to_long(w, &src)) {
                if (src < 0 || src >= 16 || !os::get((int)src)) {
                    os::eprintf("%s: %s: Bad file descriptor\n", arg0.c_str(), w.c_str());
                    return false;
                }
                save(fd);
                os::FileP sf = os::get((int)src);
                os::set(fd, sf);
                if (move && src != fd) { save((int)src); os::set((int)src, nullptr); }
                continue;
            }
            if (r.type == Redir::DUPOUT && r.fd < 0) {
                // >&file: stdout and stderr to the file
                int e = open_target(w, os::WR | os::CREAT | os::TRUNC, &f, o_noclobber);
                if (e) { os::eprintf("%s: %s: %s\n", arg0.c_str(), w.c_str(), os::errstr(e)); return false; }
                save(1);
                save(2);
                os::set(1, f);
                os::set(2, f);
                continue;
            }
            os::eprintf("%s: %s: ambiguous redirect\n", arg0.c_str(), r.word.c_str());
            return false;
        }
        std::vector<std::string> names = expand_word(r.word, true, true);
        if (expand_error) return false;
        if (names.size() != 1) {
            os::eprintf("%s: %s: ambiguous redirect\n", arg0.c_str(), r.word.c_str());
            return false;
        }
        const std::string &path = names[0];
        int flags = 0;
        switch (r.type) {
            case Redir::IN: flags = os::RD; break;
            case Redir::OUT: case Redir::OUTERR: flags = os::WR | os::CREAT | os::TRUNC; break;
            case Redir::CLOBBER: flags = os::WR | os::CREAT | os::TRUNC; break;
            case Redir::APPEND: case Redir::APPENDERR: flags = os::WR | os::CREAT | os::APPEND; break;
            case Redir::RDWR: flags = os::RDWR | os::CREAT; break;
            default: break;
        }
        int e = open_target(path, flags, &f, o_noclobber && r.type != Redir::CLOBBER);
        if (e) {
            if (e == -EEXIST) os::eprintf("%s: %s: cannot overwrite existing file\n", arg0.c_str(), path.c_str());
            else os::eprintf("%s: %s: %s\n", arg0.c_str(), path.c_str(), os::errstr(e));
            return false;
        }
        if (r.type == Redir::OUTERR || r.type == Redir::APPENDERR) {
            save(1);
            save(2);
            os::set(1, f);
            os::set(2, f);
        } else {
            save(fd);
            os::set(fd, f);
        }
    }
    return true;
}

void Shell::restore_redirs(os::FileP saved[16], bool *mask)
{
    os::flush();
    for (int i = 0; i < 16; i++)
        if (mask[i]) { os::set(i, saved[i]); saved[i].reset(); mask[i] = false; }
}

struct RedirScope {
    Shell &sh;
    os::FileP saved[16];
    bool mask[16] = {false};
    bool ok;
    RedirScope(Shell &s, const std::vector<Redir> &rs) : sh(s) { ok = rs.empty() ? true : sh.apply_redirs(rs, saved, mask); }
    ~RedirScope() { sh.restore_redirs(saved, mask); }
};

// ---------------------------------------------------------------- jobs
std::shared_ptr<Job> Shell::add_job(int pgid, const std::vector<int> &pids, const std::string &cmd)
{
    auto j = std::make_shared<Job>();
    int id = 1;
    for (auto &x : jobs) id = std::max(id, x->id + 1);
    j->id = id;
    j->pgid = pgid;
    j->pids = pids;
    j->status.assign(pids.size(), -1);
    j->cmd = cmd;
    jobs.push_back(j);
    return j;
}

int Shell::wait_job(const std::shared_ptr<Job> &j)
{
    bool fg = interactive_ && o_monitor;
    if (fg) os::tty_set_fg(j->pgid);
    int stopsig = 0;
    for (;;) {
        bool all = true;
        for (size_t k = 0; k < j->pids.size(); k++) {
            if (j->status[k] >= 0) continue;
            os::WaitResult r;
            int w = os::wait(j->pids[k], &r, false, true);
            if (w == -ECHILD) { j->status[k] = 0; continue; }
            if (w < 0) { all = false; break; }
            if (r.stopped) { stopsig = r.sig; all = false; break; }
            j->status[k] = r.status;
            if (r.sig && interactive_ && r.sig != os::sig::INT && r.sig != os::sig::PIPE)
                os::eprintf("%s\n", r.sig == os::sig::KILL ? "Killed" : r.sig == os::sig::TERM ? "Terminated" : r.sig == os::sig::QUIT ? "Quit" : os::sig::name(r.sig));
            if (r.sig == os::sig::INT && interactive_) os::write(2, "\n", 1);
        }
        if (stopsig || all) break;
        if (os::self()->sigpend & (1u << os::sig::KILL)) break;
    }
    if (fg) os::tty_set_fg(my_pgid);
    if (stopsig) {
        j->state = Job::STOPPED;
        if (interactive_) os::eprintf("\n[%d]+  Stopped                 %s\n", j->id, j->cmd.c_str());
        return 128 + stopsig;
    }
    j->state = Job::DONE;
    pipestatus.assign(j->status.begin(), j->status.end());
    int st = j->status.empty() ? 0 : j->status.back();
    if (o_pipefail)
        for (int s : j->status)
            if (s) st = s;
    jobs.erase(std::remove(jobs.begin(), jobs.end(), j), jobs.end());
    return st;
}

void Shell::reap_jobs(bool report)
{
    for (auto it = jobs.begin(); it != jobs.end();) {
        auto &j = *it;
        bool alldone = true;
        for (size_t k = 0; k < j->pids.size(); k++) {
            if (j->status[k] >= 0) continue;
            os::WaitResult r;
            int w = os::wait(j->pids[k], &r, true, true);
            if (w == -ECHILD) { j->status[k] = 0; continue; }
            if (w == 0) { alldone = false; continue; }
            if (w > 0 && r.stopped) { j->state = Job::STOPPED; alldone = false; continue; }
            if (w > 0) { j->status[k] = r.status; j->last_status = r.status; }
        }
        if (alldone && j->state != Job::DONE) {
            j->state = Job::DONE;
        }
        if (j->state == Job::DONE) {
            if (report && interactive_) {
                int st = j->status.empty() ? 0 : j->status.back();
                std::string what = st == 0 ? "Done" : st > 128 ? (st - 128 == os::sig::KILL ? "Killed" : st - 128 == os::sig::TERM ? "Terminated" : "Exit " + std::to_string(st)) : "Exit " + std::to_string(st);
                std::string pad(std::max(0, 24 - (int)what.size()), ' ');
                os::eprintf("[%d]%c  %s%s%s\n", j->id, '+', what.c_str(), pad.c_str(), j->cmd.c_str());
            }
            it = jobs.erase(it);
        } else ++it;
    }
}

std::shared_ptr<Job> Shell::job_spec(const std::string &spec)
{
    if (jobs.empty()) return nullptr;
    if (spec.empty() || spec == "%" || spec == "%%" || spec == "%+") {
        for (auto it = jobs.rbegin(); it != jobs.rend(); ++it)
            if ((*it)->state == Job::STOPPED) return *it;
        return jobs.back();
    }
    if (spec == "%-") return jobs.size() >= 2 ? jobs[jobs.size() - 2] : jobs.back();
    std::string s = spec[0] == '%' ? spec.substr(1) : spec;
    long long n;
    if (util::to_long(s, &n)) {
        for (auto &j : jobs)
            if (j->id == n) return j;
        if (spec[0] != '%')
            for (auto &j : jobs)
                for (int p : j->pids)
                    if (p == n) return j;
        return nullptr;
    }
    bool contains = !s.empty() && s[0] == '?';
    if (contains) s = s.substr(1);
    for (auto &j : jobs)
        if (contains ? j->cmd.find(s) != std::string::npos : util::starts_with(j->cmd, s)) return j;
    return nullptr;
}

// ---------------------------------------------------------------- processes
// Prepare a freshly spawned child: environment, signals as an exec'd program sees them.
static void child_setup(Shell &sh, os::Proc *c, const std::vector<std::string> &extra_env)
{
    c->env = sh.environ();
    for (auto &a : extra_env) {
        size_t eq = a.find('=');
        std::string n = a.substr(0, eq);
        bool found = false;
        for (auto &e : c->env)
            if (!e.compare(0, n.size() + 1, n + "=")) { e = a; found = true; }
        if (!found) c->env.push_back(a);
    }
    c->sigignore = sh.ign_inherit;
    c->sigcatch = 0;
    c->sigpend = 0;
}

int Shell::run_subshell(const NodeP &n, bool wait_it, os::FileP out, int *pid_out)
{
    std::vector<std::string> h;
    h.swap(history);
    auto child = std::make_shared<Shell>(*this);
    h.swap(history);
    child->is_subshell = true;
    child->interactive_ = false;
    child->o_monitor = false;
    child->jobs.clear();
    child->editor.reset();
    for (auto it = child->traps.begin(); it != child->traps.end();) {
        if (it->second.empty()) ++it;   // ignored signals stay ignored
        else it = child->traps.erase(it);
    }
    int pgid = -1;
    int pid = os::spawn("bash", n ? n->src : "bash", SHELL_STACK, pgid, [child, n]() {
        int st = child->run(n);
        child->run_exit_trap();
        return child->exiting ? child->exit_code : st;
    }, [&](os::Proc *c) {
        child_setup(*this, c, {});
        c->sigignore = ign_inherit;
        if (out) c->fd[1] = out;
    });
    if (pid < 0) {
        os::eprintf("%s: fork: %s\n", arg0.c_str(), os::errstr(pid));
        return 1;
    }
    if (pid_out) *pid_out = pid;
    if (!wait_it) return 0;
    auto j = add_job(os::self()->pgid, {pid}, n ? n->src : "");
    bool save = o_monitor;
    o_monitor = false;   // same process group: nothing to hand over
    int st = wait_job(j);
    o_monitor = save;
    return st;
}

std::string Shell::command_subst(const std::string &src)
{
    os::FileP rd, wr;
    os::make_pipe(&rd, &wr, 1024);
    std::vector<std::string> h;
    h.swap(history);
    auto child = std::make_shared<Shell>(*this);
    h.swap(history);
    child->is_subshell = true;
    child->interactive_ = false;
    child->o_monitor = false;
    child->jobs.clear();
    child->editor.reset();
    child->traps.clear();
    int pid = os::spawn("bash", src, SHELL_STACK, -1, [child, src]() {
        int st = child->run_string(src, child->arg0);
        child->run_exit_trap();
        return child->exiting ? child->exit_code : st;
    }, [&](os::Proc *c) {
        child_setup(*this, c, {});
        c->fd[1] = wr;
    });
    wr.reset();
    if (pid < 0) {
        os::eprintf("%s: fork: %s\n", arg0.c_str(), os::errstr(pid));
        cmdsub_status = 1;
        return "";
    }
    std::string out;
    char b[256];
    for (;;) {
        long k = rd->read(b, sizeof b);
        if (k <= 0) break;
        out.append(b, k);
        if (out.size() > 1024 * 1024) break;
    }
    rd.reset();
    os::WaitResult r;
    if (os::wait(pid, &r, false, false) > 0) cmdsub_status = r.status;
    else cmdsub_status = 0;
    // NUL bytes are dropped, as bash does (with a warning we skip)
    out.erase(std::remove(out.begin(), out.end(), '\0'), out.end());
    return out;
}

std::string proc_subst(Shell &sh, const std::string &cmd, bool input)
{
    os::FileP rd, wr;
    os::make_pipe(&rd, &wr, 1024);
    int fd = -1;
    for (int k = 15; k >= 10; k--)
        if (!os::get(k)) { fd = k; break; }
    if (fd < 0) return "/dev/null";
    std::vector<std::string> h;
    h.swap(sh.history);
    auto child = std::make_shared<Shell>(sh);
    h.swap(sh.history);
    child->is_subshell = true;
    child->interactive_ = false;
    child->jobs.clear();
    child->editor.reset();
    int pid = os::spawn("bash", cmd, SHELL_STACK, -1, [child, cmd]() { return child->run_string(cmd, child->arg0); }, [&](os::Proc *c) {
        child_setup(sh, c, {});
        if (input) c->fd[1] = wr;
        else c->fd[0] = rd;
        c->fd[fd] = nullptr;
    });
    if (pid < 0) return "/dev/null";
    os::set(fd, input ? rd : wr);
    sh.psub_fds.push_back(fd);
    sh.add_job(os::self()->pgid, {pid}, cmd)->notified = true;
    return "/dev/fd/" + std::to_string(fd);
}

std::string Shell::find_in_path(const std::string &cmd, bool *is_applet)
{
    if (is_applet) *is_applet = false;
    auto hit = hash.find(cmd);
    if (hit != hash.end()) {
        std::string a;
        if (vfs::is_cmd_path(hit->second, &a)) { if (is_applet) *is_applet = true; return hit->second; }
        vfs::Stat st;
        if (vfs::stat(hit->second, &st) == 0 && st.isreg()) return hit->second;
        hash.erase(hit);
    }
    std::string path = get("PATH");
    if (!isset("PATH")) path = "/usr/local/bin:/usr/bin:/bin";
    for (auto &dir : util::split(path, ':')) {
        std::string d = dir.empty() ? "." : dir;
        std::string cand = d + "/" + cmd;
        std::string a;
        if (vfs::is_cmd_path(cand, &a)) {
            if (is_applet) *is_applet = true;
            if (o_hashall) hash[cmd] = cand;
            return cand;
        }
        vfs::Stat st;
        if (vfs::stat(cand, &st) == 0 && st.isreg() && vfs::access(cand, vfs::X_OK_) == 0) {
            if (o_hashall) hash[cmd] = cand;
            return cand;
        }
    }
    return "";
}

// Work out how to run argv[0]; fills the applet or the interpreter command line. 0 or an exit status.
static int resolve_exec(Shell &sh, std::vector<std::string> &argv, const os::Cmd **applet, std::string *script)
{
    *applet = nullptr;
    script->clear();
    const std::string &name = argv[0];
    std::string path;
    if (name.find('/') == std::string::npos) {
        bool is_app;
        path = sh.find_in_path(name, &is_app);
        if (path.empty()) {
            os::eprintf("%s: command not found\n", name.c_str());
            return 127;
        }
    } else path = name;
    std::string app;
    if (vfs::is_cmd_path(path, &app)) {
        *applet = os::find_cmd(app.c_str());
        return 0;
    }
    if (path == "/usr/bin/tandem" || path == "/bin/tandem") {
        // the multi-call binary: tandem <applet> args
        argv.erase(argv.begin());
        if (argv.empty()) {
            os::eprintf("tandem multi-call binary. Usage: tandem <command> [args]\n");
            return 1;
        }
        *applet = os::find_cmd(argv[0].c_str());
        if (!*applet) { os::eprintf("%s: applet not found\n", argv[0].c_str()); return 127; }
        return 0;
    }
    vfs::Stat st;
    int e = vfs::stat(path, &st);
    if (e) {
        os::eprintf("%s: %s: %s\n", sh.arg0.c_str(), name.c_str(), os::errstr(e));
        return 127;
    }
    if (st.isdir()) {
        os::eprintf("%s: %s: Is a directory\n", sh.arg0.c_str(), name.c_str());
        return 126;
    }
    // execute permission against the effective ids
    {
        os::Proc *p = os::self();
        int save = p->uid;
        p->uid = p->euid;
        int a = vfs::access(path, vfs::X_OK_);
        p->uid = save;
        if (a) {
            os::eprintf("%s: %s: Permission denied\n", sh.arg0.c_str(), name.c_str());
            return 126;
        }
    }
    os::FileP f;
    if (vfs::open(path, os::RD, &f) != 0) {
        os::eprintf("%s: %s: Permission denied\n", sh.arg0.c_str(), name.c_str());
        return 126;
    }
    char head[128];
    long k = f->read(head, sizeof head - 1);
    if (k < 0) k = 0;
    head[k] = 0;
    if (k >= 4 && head[0] == 0x7f && head[1] == 'E' && head[2] == 'L' && head[3] == 'F') {
        os::eprintf("%s: %s: cannot execute binary file: Exec format error\n", sh.arg0.c_str(), name.c_str());
        return 126;
    }
    if (k >= 2 && head[0] == '#' && head[1] == '!') {
        std::string line(head + 2);
        line = line.substr(0, line.find('\n'));
        line = util::trim(line);
        std::string interp = line, opt;
        size_t sp = line.find_first_of(" \t");
        if (sp != std::string::npos) { interp = line.substr(0, sp); opt = util::trim(line.substr(sp)); }
        std::string iapp;
        std::vector<std::string> nargv = {interp};
        if (!opt.empty()) nargv.push_back(opt);
        nargv.push_back(path);
        nargv.insert(nargv.end(), argv.begin() + 1, argv.end());
        if (vfs::is_cmd_path(interp, &iapp)) {
            argv = nargv;
            argv[0] = iapp;
            *applet = os::find_cmd(iapp.c_str());
            return 0;
        }
        os::eprintf("%s: %s: %s: bad interpreter: No such file or directory\n", sh.arg0.c_str(), name.c_str(), interp.c_str());
        return 126;
    }
    // no #!: a shell script run by a new shell
    *script = path;
    return 0;
}

int Shell::exec_external(const std::vector<std::string> &argv_in, const std::vector<std::string> &assigns, bool in_child)
{
    std::vector<std::string> argv = argv_in;
    const os::Cmd *app;
    std::string script;
    int r = resolve_exec(*this, argv, &app, &script);
    if (r) return r;
    std::string cmdline = util::join(argv, " ");
    std::string comm = vfs::basename(argv[0]);
    size_t stack = app ? (size_t)app->stack_kb * 1024 : SHELL_STACK;
    if (stack < 6144) stack = 8192;
    std::function<int()> body;
    if (app) {
        body = [app, argv]() { return run_applet(app, argv); };
    } else {
        std::vector<std::string> args(argv.begin() + 1, argv.end());
        std::string sc = script;
        auto child = std::make_shared<Shell>();
        child->arg0 = sc;
        body = [child, sc, args]() {
            child->import_env(os::self()->env);
            int st = child->run_file(sc, args);
            child->run_exit_trap();
            return child->exiting ? child->exit_code : st;
        };
        stack = SHELL_STACK;
        comm = vfs::basename(sc);
    }
    if (in_child && stack + 2048 <= os::self()->stack) {
        // like exec(): run in this process
        os::Proc *me = os::self();
        const auto env = environ();
        os::proc_lock();   // ps and /proc read these from other threads
        me->comm = comm.substr(0, 15);
        me->cmdline = cmdline;
        me->env = env;
        os::proc_unlock();
        for (auto &a : assigns) {
            size_t eq = a.find('=');
            me->setenv(a.substr(0, eq), a.substr(eq + 1));
        }
        me->sigcatch = 0;
        return body();
    }
    int pgid = (interactive_ && o_monitor && !in_child) ? 0 : -1;
    int pid = os::spawn(comm, cmdline, stack, pgid, body, [&](os::Proc *c) {
        child_setup(*this, c, assigns);
        if (pgid == 0) os::tty_set_fg(c->pid);   // before it runs: reading the terminal from behind would stop it
    });
    if (pid < 0) {
        if (pgid == 0) os::tty_set_fg(my_pgid);
        os::eprintf("%s: fork: %s\n", arg0.c_str(), os::errstr(pid));
        return 126;
    }
    auto j = add_job(pgid == 0 ? pid : os::self()->pgid, {pid}, cmdline);
    bool save = o_monitor;
    if (pgid != 0) o_monitor = false;
    int st = wait_job(j);
    o_monitor = save;
    return st;
}

int Shell::call_function(const NodeP &body, const std::vector<std::string> &argv)
{
    if (func_depth >= 200) {
        os::eprintf("%s: %s: maximum function nesting level exceeded (200)\n", arg0.c_str(), argv[0].c_str());
        return 1;
    }
    std::vector<std::string> saved_pos = pos;
    pos.assign(argv.begin() + 1, argv.end());
    funcname.push_back(argv[0]);
    locals.emplace_back();
    func_depth++;
    int st = run(body);
    func_depth--;
    returning = false;
    // restore the outer values of locals
    for (auto &kv : locals.back()) {
        if (kv.second.first) vars[kv.first] = kv.second.second;
        else vars.erase(kv.first);
        auto it = vars.find(kv.first);
        if (it != vars.end() && it->second.exported && it->second.set) os::self()->setenv(kv.first, it->second.v.empty() ? "" : it->second.v[0]);
        else os::self()->unsetenv(kv.first);
    }
    locals.pop_back();
    funcname.pop_back();
    pos = saved_pos;
    return st;
}

// split the inside of an array literal ( a "b c" [3]=d ) into raw words
static std::vector<std::string> array_words(const std::string &in)
{
    std::vector<std::string> out;
    std::string cur;
    bool have = false;
    for (size_t i = 0; i < in.size(); i++) {
        char c = in[i];
        if ((c == ' ' || c == '\t' || c == '\n') ) {
            if (have) { out.push_back(cur); cur.clear(); have = false; }
            continue;
        }
        if (c == '#' && !have) {
            while (i < in.size() && in[i] != '\n') i++;
            continue;
        }
        have = true;
        if (c == '\\' && i + 1 < in.size()) { cur += c; cur += in[++i]; continue; }
        if (c == '\'' ) { size_t e = in.find('\'', i + 1); if (e == std::string::npos) e = in.size() - 1; cur += in.substr(i, e - i + 1); i = e; continue; }
        if (c == '"') {
            size_t e = i + 1;
            for (; e < in.size() && in[e] != '"'; e++) if (in[e] == '\\') e++;
            cur += in.substr(i, e - i + 1);
            i = e;
            continue;
        }
        if (c == '$' && i + 1 < in.size() && (in[i + 1] == '(' || in[i + 1] == '{')) {
            char open = in[i + 1], close = open == '(' ? ')' : '}';
            int d = 0;
            size_t e = i + 1;
            for (; e < in.size(); e++) {
                if (in[e] == open) d++;
                else if (in[e] == close && --d == 0) break;
            }
            cur += in.substr(i, e - i + 1);
            i = e;
            continue;
        }
        cur += c;
    }
    if (have) out.push_back(cur);
    return out;
}

// NAME=value, NAME+=value, NAME[i]=value, NAME=(...). Returns false on error.
static bool do_assign(Shell &sh, const std::string &a, bool local)
{
    size_t eq = a.find('=');
    std::string lhs = a.substr(0, eq), rhs = a.substr(eq + 1);
    bool append = !lhs.empty() && lhs.back() == '+';
    if (append) lhs.pop_back();
    std::string name = lhs, idx;
    size_t br = lhs.find('[');
    bool has_idx = br != std::string::npos && lhs.back() == ']';
    if (has_idx) {
        name = lhs.substr(0, br);
        idx = lhs.substr(br + 1, lhs.size() - br - 2);
    }
    Var *v = sh.find_var(name);
    if (v && v->readonly) {
        os::eprintf("%s: %s: readonly variable\n", sh.arg0.c_str(), name.c_str());
        return false;
    }
    if (local) sh.declare_local(name);
    if (rhs.size() >= 2 && rhs[0] == '(' && rhs.back() == ')' && !has_idx) {
        std::vector<std::string> raw = array_words(rhs.substr(1, rhs.size() - 2));
        Var &var = sh.vars[name];
        if (var.is_assoc) {
            if (!append) var.assoc.clear();
            for (auto &w : raw) {
                if (w.size() > 2 && w[0] == '[') {
                    size_t e = w.find("]=");
                    if (e != std::string::npos) { var.assoc[sh.expand_str(w.substr(1, e - 1))] = sh.expand_str(w.substr(e + 2)); continue; }
                }
            }
            var.set = true;
            return true;
        }
        std::vector<std::string> vals = append ? var.v : std::vector<std::string>();
        for (auto &w : raw) {
            if (w.size() > 2 && w[0] == '[') {
                size_t e = w.find("]=");
                if (e != std::string::npos) {
                    long long k = sh.arith(sh.expand_str(w.substr(1, e - 1)));
                    if (k >= 0) {
                        if ((size_t)k >= vals.size()) vals.resize(k + 1);
                        vals[k] = sh.expand_str(w.substr(e + 2));
                    }
                    continue;
                }
            }
            auto ex = sh.expand_word(w, true, true);
            vals.insert(vals.end(), ex.begin(), ex.end());
        }
        sh.set_array(name, vals);
        return true;
    }
    // tilde after = and :
    std::string val;
    {
        std::string t = rhs;
        if (!t.empty() && t[0] == '~') {
            size_t e = t.find_first_of("/:");
            val = sh.tilde(t.substr(0, e)) + sh.expand_str(e == std::string::npos ? "" : t.substr(e));
        } else val = sh.expand_str(t);
    }
    if (sh.expand_error) return false;
    if (has_idx) {
        Var &var = sh.vars[name];
        if (var.is_assoc) {
            std::string key = sh.expand_str(idx);
            var.assoc[key] = append ? var.assoc[key] + val : val;
            var.set = true;
            return true;
        }
        bool ok;
        long long k = sh.arith(sh.expand_str(idx), &ok);
        if (!ok) return false;
        if (k < 0) k += (long long)var.v.size();
        if (k < 0) { os::eprintf("%s: %s: bad array subscript\n", sh.arg0.c_str(), lhs.c_str()); return false; }
        if ((size_t)k >= var.v.size()) var.v.resize(k + 1);
        if (var.integer) { bool ok2; val = std::to_string(sh.arith(val, &ok2) + (append ? sh.arith(var.v[k]) : 0)); var.v[k] = val; }
        else var.v[k] = append ? var.v[k] + val : val;
        var.array = var.array || k > 0;
        var.set = true;
        return true;
    }
    if (append) {
        Var *cur = sh.find_var(name);
        if (cur && cur->integer) {
            bool ok;
            long long nv = sh.arith(cur->v.empty() ? "0" : cur->v[0], &ok) + sh.arith(val, &ok);
            sh.set(name, std::to_string(nv));
            return true;
        }
        val = sh.get(name) + val;
    }
    if (sh.set(name, val) < 0) {
        os::eprintf("%s: %s: readonly variable\n", sh.arg0.c_str(), name.c_str());
        return false;
    }
    return true;
}

static void xtrace(Shell &sh, const std::vector<std::string> &assigns, const std::vector<std::string> &argv)
{
    std::string ps4 = sh.isset("PS4") ? sh.get("PS4") : "+ ";
    std::string l = sh.expand_str(ps4);
    for (auto &a : assigns) l += sh.expand_str(a) + " ";
    for (size_t i = 0; i < argv.size(); i++) l += (i ? " " : "") + util::shell_quote(argv[i]);
    os::eprintf("%s\n", l.c_str());
}

int Shell::run_simple(const NodeP &n, bool in_child)
{
    lineno = n->line;
    expand_error = false;
    cmdsub_status = -1;
    std::vector<std::string> argv = expand_words(n->words);
    if (expand_error) {
        expand_error = false;
        if (!interactive_ && (o_errexit || exiting)) { exiting = true; exit_code = 1; }
        return 1;
    }
    struct PsubClean {
        Shell &sh;
        ~PsubClean()
        {
            for (int fd : sh.psub_fds) os::set(fd, nullptr);
            sh.psub_fds.clear();
        }
    } clean{*this};
    if (o_xtrace) xtrace(*this, n->assigns, argv);
    if (argv.empty()) {
        for (auto &a : n->assigns)
            if (!do_assign(*this, a, false)) return 1;
        RedirScope rs(*this, n->redirs);
        if (!rs.ok) return 1;
        return cmdsub_status >= 0 ? cmdsub_status : 0;
    }
    if (!argv.empty()) vars["_"].v = {argv.back()};
    const std::string &name = argv[0];
    // functions, then builtins, then programs
    auto fit = name.find('/') == std::string::npos ? funcs.find(name) : funcs.end();
    if (fit != funcs.end()) {
        RedirScope rs(*this, n->redirs);
        if (!rs.ok) return 1;
        // assignments are visible to the function only
        std::vector<std::pair<std::string, std::pair<bool, Var>>> saved;
        for (auto &a : n->assigns) {
            std::string nm = a.substr(0, a.find_first_of("+=["));
            auto it = vars.find(nm);
            saved.push_back({nm, {it != vars.end(), it != vars.end() ? it->second : Var()}});
            do_assign(*this, a, false);
            export_var(nm, true);
        }
        NodeP body = fit->second;
        int st = call_function(body, argv);
        for (auto &s : saved) {
            if (s.second.first) vars[s.first] = s.second.second;
            else vars.erase(s.first);
        }
        return st;
    }
    Builtin b = builtin(name);
    if (b) {
        bool special = special_builtin(name);
        std::vector<std::pair<std::string, std::pair<bool, Var>>> saved;
        for (auto &a : n->assigns) {
            std::string nm = a.substr(0, a.find_first_of("+=["));
            if (!special) {
                auto it = vars.find(nm);
                saved.push_back({nm, {it != vars.end(), it != vars.end() ? it->second : Var()}});
            }
            if (!do_assign(*this, a, false)) return 1;
            if (!special) export_var(nm, true);
        }
        int st;
        {
            RedirScope rs(*this, name == "exec" && argv.size() == 1 ? std::vector<Redir>() : n->redirs);
            if (!rs.ok) return 1;
            if (name == "exec" && argv.size() == 1) {
                // exec with only redirections: make them permanent
                os::FileP sv[16];
                bool m[16] = {false};
                if (!apply_redirs(n->redirs, sv, m)) return 1;
                return 0;
            }
            st = b(*this, argv);
            os::flush();
        }
        for (auto &s : saved) {
            if (s.second.first) vars[s.first] = s.second.second;
            else { vars.erase(s.first); os::self()->unsetenv(s.first); }
        }
        return st;
    }
    // a program
    std::vector<std::string> env_assigns;
    for (auto &a : n->assigns) {
        size_t eq = a.find('=');
        std::string nm = a.substr(0, eq);
        if (!nm.empty() && nm.back() == '+') nm.pop_back();
        std::string val = expand_str(a.substr(eq + 1));
        if (a[eq - 1] == '+') val = get(nm) + val;
        env_assigns.push_back(nm + "=" + val);
    }
    RedirScope rs(*this, n->redirs);
    if (!rs.ok) return 1;
    return exec_external(argv, env_assigns, in_child);
}

int Shell::run_pipeline(const NodeP &n)
{
    size_t k = n->kids.size();
    std::vector<int> pids;
    os::FileP prev_rd;
    int pgid = -1;
    bool own_group = interactive_ && o_monitor;
    std::string text = n->src;
    for (size_t s = 0; s < k; s++) {
        os::FileP rd, wr;
        if (s + 1 < k) os::make_pipe(&rd, &wr, 2048);
        NodeP stage = n->kids[s];
        bool err_too = s < n->stage_err.size() && n->stage_err[s];
        std::vector<std::string> h;
        h.swap(history);
        auto child = std::make_shared<Shell>(*this);
        h.swap(history);
        child->is_subshell = true;
        child->interactive_ = false;
        child->o_monitor = false;
        child->jobs.clear();
        child->editor.reset();
        child->traps.clear();
        int grp = own_group ? (pgid < 0 ? 0 : pgid) : -1;
        int pid = os::spawn(stage->t == SIMPLE && !stage->words.empty() ? strip_quotes_simple(stage->words[0]) : "bash", stage->src, SHELL_STACK, grp,
                            [child, stage]() {
                                int st = stage->t == SIMPLE ? child->run_simple(stage, true) : child->run(stage);
                                child->run_exit_trap();
                                return child->exiting ? child->exit_code : st;
                            },
                            [&](os::Proc *c) {
                                child_setup(*this, c, {});
                                if (own_group && pgid < 0) os::tty_set_fg(c->pid);
                                if (prev_rd) c->fd[0] = prev_rd;
                                if (wr) {
                                    c->fd[1] = wr;
                                    if (err_too) c->fd[2] = wr;
                                }
                            });
        if (pid < 0) {
            os::eprintf("%s: fork: %s\n", arg0.c_str(), os::errstr(pid));
            break;
        }
        if (pgid < 0) pgid = own_group ? pid : os::self()->pgid;
        pids.push_back(pid);
        prev_rd = rd;
    }
    prev_rd.reset();
    if (pids.empty()) { if (own_group) os::tty_set_fg(my_pgid); return 1; }
    auto j = add_job(pgid, pids, text);
    bool save = o_monitor;
    if (!own_group) o_monitor = false;
    int st = wait_job(j);
    o_monitor = save;
    return st;
}

int Shell::run_async(const NodeP &n)
{
    std::vector<std::string> h;
    h.swap(history);
    auto child = std::make_shared<Shell>(*this);
    h.swap(history);
    child->is_subshell = true;
    child->interactive_ = false;
    child->o_monitor = false;
    child->jobs.clear();
    child->editor.reset();
    child->traps.clear();
    bool own = interactive_ && o_monitor;
    std::string text = n->src;
    int pid = os::spawn(n->t == SIMPLE && !n->words.empty() ? strip_quotes_simple(n->words[0]) : "bash", text, SHELL_STACK, own ? 0 : -1,
                        [child, n]() {
                            int st = n->t == SIMPLE ? child->run_simple(n, true) : child->run(n);
                            child->run_exit_trap();
                            return child->exiting ? child->exit_code : st;
                        },
                        [&](os::Proc *c) {
                            child_setup(*this, c, {});
                            if (!interactive_) {
                                os::FileP nul;
                                if (vfs::open("/dev/null", os::RD, &nul) == 0) c->fd[0] = nul;
                            }
                            // a background job ignores ^C from the terminal (it is not in the foreground group)
                        });
    if (pid < 0) {
        os::eprintf("%s: fork: %s\n", arg0.c_str(), os::errstr(pid));
        return 1;
    }
    last_bg = pid;
    auto j = add_job(own ? pid : os::self()->pgid, {pid}, text);
    if (interactive_) os::eprintf("[%d] %d\n", j->id, pid);
    return 0;
}

// ---------------------------------------------------------------- [[ ]]
namespace {
struct Cond {
    Shell &sh;
    const std::vector<std::string> &t;
    size_t i = 0;
    bool err = false;
    Cond(Shell &s, const std::vector<std::string> &toks) : sh(s), t(toks) {}

    bool at(const char *s) const { return i < t.size() && t[i] == s; }

    bool expr() { return orx(); }
    bool orx()
    {
        bool v = andx();
        while (at("||")) {
            i++;
            bool r = andx();
            v = v || r;
        }
        return v;
    }
    bool andx()
    {
        bool v = notx();
        while (at("&&")) {
            i++;
            bool r = notx();
            v = v && r;
        }
        return v;
    }
    bool notx()
    {
        if (at("!")) { i++; return !notx(); }
        return primary();
    }
    static bool is_unary(const std::string &s)
    {
        return s.size() == 2 && s[0] == '-' && strchr("abcdefghknoprstuvwxzGLNOS", s[1]);
    }
    bool primary()
    {
        if (i >= t.size()) { err = true; return false; }
        if (at("(")) {
            i++;
            bool v = expr();
            if (!at(")")) { err = true; return false; }
            i++;
            return v;
        }
        if (is_unary(t[i]) && i + 1 < t.size() && !(i + 2 < t.size() && is_binary(t[i + 1]))) {
            char op = t[i][1];
            std::string a = sh.expand_str(t[i + 1]);
            i += 2;
            if (op == 'z') return a.empty();
            if (op == 'n') return !a.empty();
            if (op == 'v') {
                size_t br = a.find('[');
                if (br != std::string::npos) {
                    Var *v = sh.find_var(a.substr(0, br));
                    long long k = sh.arith(a.substr(br + 1, a.size() - br - 2));
                    return v && k >= 0 && k < (long long)v->v.size();
                }
                return sh.isset(a);
            }
            if (op == 'o') {
                if (a == "errexit") return sh.o_errexit;
                if (a == "xtrace") return sh.o_xtrace;
                if (a == "nounset") return sh.o_nounset;
                if (a == "noglob") return sh.o_noglob;
                if (a == "pipefail") return sh.o_pipefail;
                return false;
            }
            return file_test(op, a, &sh);
        }
        std::string l = sh.expand_str(t[i]);
        i++;
        if (i < t.size() && is_binary(t[i])) {
            std::string op = t[i++];
            if (i >= t.size()) { err = true; return false; }
            const std::string &rw = t[i++];
            if (op == "==" || op == "=" || op == "!=") {
                std::string pat = sh.expand_pattern(rw);
                bool m = util::fnmatch(pat.c_str(), l.c_str(), sh.s_nocasematch ? util::FNM_CASEFOLD_ : 0);
                return op == "!=" ? !m : m;
            }
            if (op == "=~") {
                std::string re = sh.expand_regex(rw);
                util::Regex rx;
                std::string e;
                if (!rx.compile(re, util::RE_EXTENDED | (sh.s_nocasematch ? util::RE_ICASE : 0), &e)) {
                    sh.status = 2;
                    err = true;
                    return false;
                }
                util::Match m;
                bool hit = rx.search(l, &m);
                std::vector<std::string> caps;
                if (hit)
                    for (int g = 0; g <= rx.groups() && g < 10; g++) caps.push_back(m.so[g] >= 0 ? l.substr(m.so[g], m.eo[g] - m.so[g]) : "");
                sh.set_array("BASH_REMATCH", caps);
                return hit;
            }
            std::string r = sh.expand_str(rw);
            if (op == "<") return l < r;
            if (op == ">") return l > r;
            if (op == "-nt" || op == "-ot" || op == "-ef") {
                vfs::Stat a, b;
                bool ea = vfs::stat(l, &a) == 0, eb = vfs::stat(r, &b) == 0;
                if (op == "-ef") return ea && eb && a.ino == b.ino;
                if (op == "-nt") return ea && (!eb || a.mtime > b.mtime);
                return eb && (!ea || a.mtime < b.mtime);
            }
            long long x = sh.arith(l), y = sh.arith(r);
            if (op == "-eq") return x == y;
            if (op == "-ne") return x != y;
            if (op == "-lt") return x < y;
            if (op == "-le") return x <= y;
            if (op == "-gt") return x > y;
            if (op == "-ge") return x >= y;
            err = true;
            return false;
        }
        return !l.empty();
    }
    static bool is_binary(const std::string &s)
    {
        static const char *const B[] = {"==", "=", "!=", "=~", "<", ">", "-eq", "-ne", "-lt", "-le", "-gt", "-ge", "-nt", "-ot", "-ef", nullptr};
        for (int k = 0; B[k]; k++)
            if (s == B[k]) return true;
        return false;
    }
};
}  // namespace

// ---------------------------------------------------------------- the tree walker
int Shell::run(const NodeP &n)
{
    if (!n) return status;
    if (o_noexec && !interactive_) return 0;
    int st = 0;
    switch (n->t) {
        case LIST:
            for (auto &k : n->kids) {
                st = run(k);
                status = st;
                if (!interactive_ && !is_subshell && os::fatal_pending()) { exiting = true; exit_code = 128 + os::sig::INT; }
                run_traps();
                if (exiting || breaking || continuing || returning || interrupted) break;
            }
            return status;
        case ASYNC: st = run_async(n->kids[0]); break;
        case AND:
        case OR: {
            bool save = in_cond;
            in_cond = true;
            st = run(n->kids[0]);
            in_cond = save;
            if (exiting || interrupted) return status = st;
            if ((n->t == AND) == (st == 0)) st = run(n->kids[1]);
            break;
        }
        case NOT: {
            bool save = in_cond;
            in_cond = true;
            st = run(n->kids[0]) == 0 ? 1 : 0;
            in_cond = save;
            break;
        }
        case PIPE: st = run_pipeline(n); break;
        case SIMPLE: st = run_simple(n); break;
        case SUBSHELL: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            st = run_subshell(n->kids[0]);
            break;
        }
        case GROUP: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            st = run(n->kids[0]);
            break;
        }
        case IF: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            size_t k = 0;
            st = 0;
            bool done = false;
            for (; k + 1 < n->kids.size(); k += 2) {
                bool save = in_cond;
                in_cond = true;
                int c = run(n->kids[k]);
                in_cond = save;
                if (exiting || interrupted) return status;
                if (c == 0) { st = run(n->kids[k + 1]); done = true; break; }
            }
            if (!done && k < n->kids.size()) st = run(n->kids[k]);
            break;
        }
        case WHILE:
        case UNTIL: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            loop_depth++;
            st = 0;
            for (;;) {
                bool save = in_cond;
                in_cond = true;
                int c = run(n->kids[0]);
                in_cond = save;
                if (exiting || returning || interrupted) break;
                if (breaking) { breaking--; break; }
                if ((n->t == WHILE) != (c == 0)) break;
                st = run(n->kids[1]);
                if (sigint_pending() && interactive_) { run_traps(); }
                if (exiting || returning || interrupted) break;
                if (breaking) { breaking--; break; }
                if (continuing) { if (--continuing) break; }
                if (os::fatal_pending()) break;
            }
            loop_depth--;
            break;
        }
        case FOR: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            std::vector<std::string> items = n->has_list ? expand_words(n->words) : pos;
            if (expand_error) { expand_error = false; return status = 1; }
            loop_depth++;
            st = 0;
            for (auto &it : items) {
                if (set(n->name, it) < 0) { os::eprintf("%s: %s: readonly variable\n", arg0.c_str(), n->name.c_str()); st = 1; break; }
                st = run(n->kids[0]);
                if (sigint_pending() && interactive_) run_traps();
                if (exiting || returning || interrupted) break;
                if (breaking) { breaking--; break; }
                if (continuing) { if (--continuing) break; }
                if (os::fatal_pending()) break;
            }
            loop_depth--;
            break;
        }
        case ARITHFOR: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            std::vector<std::string> parts;
            int d = 0;
            std::string cur;
            for (char c : n->text) {
                if (c == '(') d++;
                if (c == ')') d--;
                if (c == ';' && d == 0) { parts.push_back(cur); cur.clear(); continue; }
                cur += c;
            }
            parts.push_back(cur);
            if (parts.size() != 3) { os::eprintf("%s: syntax error: arithmetic expression required\n", arg0.c_str()); return status = 1; }
            bool ok;
            arith(expand_str(parts[0]), &ok);
            if (!ok) return status = 1;
            loop_depth++;
            st = 0;
            for (;;) {
                std::string c = util::trim(parts[1]);
                if (!c.empty() && arith(expand_str(c), &ok) == 0) break;
                if (!ok) { st = 1; break; }
                st = run(n->kids[0]);
                if (sigint_pending() && interactive_) run_traps();
                if (exiting || returning || interrupted) break;
                if (breaking) { breaking--; break; }
                if (continuing) { if (--continuing) break; }
                if (os::fatal_pending()) break;
                arith(expand_str(parts[2]), &ok);
                if (!ok) { st = 1; break; }
            }
            loop_depth--;
            break;
        }
        case CASE: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            std::string subj = expand_str(n->name);
            st = 0;
            bool fall = false;
            for (size_t k = 0; k < n->items.size(); k++) {
                auto &it = n->items[k];
                bool m = fall;
                if (!m)
                    for (auto &p : it.patterns) {
                        std::string pat = expand_pattern(p);
                        if (util::fnmatch(pat.c_str(), subj.c_str(), s_nocasematch ? util::FNM_CASEFOLD_ : 0)) { m = true; break; }
                    }
                if (!m) continue;
                st = run(it.body);
                if (exiting || returning || breaking || continuing || interrupted) break;
                if (it.term == 1) { fall = true; continue; }
                if (it.term == 2) { fall = false; continue; }
                break;
            }
            break;
        }
        case FUNCDEF:
            funcs[n->name] = n->kids[0];
            vars["\x01fsrc_" + n->name].v = {n->text};
            st = 0;
            break;
        case ARITH: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            if (o_xtrace) os::eprintf("+ (( %s ))\n", n->text.c_str());
            bool ok;
            long long v = arith(expand_str(n->text), &ok);
            st = !ok ? 1 : v != 0 ? 0 : 1;
            break;
        }
        case COND: {
            RedirScope rs(*this, n->redirs);
            if (!rs.ok) return status = 1;
            if (o_xtrace) os::eprintf("+ [[ %s ]]\n", util::join(n->words, " ").c_str());
            Cond c(*this, n->words);
            bool v = c.expr();
            if (c.err || c.i != n->words.size()) {
                if (!c.err) os::eprintf("%s: syntax error in conditional expression\n", arg0.c_str());
                st = 2;
            } else st = v ? 0 : 1;
            break;
        }
        case TIMED: {
            uint64_t t0 = os::micros();
            st = run(n->kids[0]);
            uint64_t us = os::micros() - t0;
            os::eprintf("\nreal\t%um%u.%03us\n", (unsigned)(us / 60000000), (unsigned)(us / 1000000 % 60), (unsigned)(us / 1000 % 1000));
            break;
        }
    }
    status = st;
    if (n->t != LIST && n->t != NOT && n->t != AND && n->t != OR && n->t != ASYNC && n->t != FUNCDEF) errexit_check(st);
    return st;
}

int run_program(const std::vector<std::string> &argv, bool in_place)
{
    if (argv.empty()) return 0;
    Shell sh;
    sh.import_env(os::self()->env);
    return sh.exec_external(argv, {}, in_place);
}

int run_shell_command(const std::string &cmdline) { return run_program({"bash", "-c", cmdline}); }

}  // namespace sh
