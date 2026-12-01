// dsh: the dark116 shell, a bash-compatible interpreter. Parses POSIX sh plus the bash features
// people use every day ([[ ]], (( )), arrays, ${var//a/b}, brace expansion, here-strings, process
// substitution, job control, history, completion) and runs commands as real processes.
#pragma once
#include "../os.h"
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <functional>

namespace sh {

// ---------------------------------------------------------------- syntax tree
struct Node;
using NodeP = std::shared_ptr<Node>;

struct Redir {
    enum Type { IN, OUT, APPEND, CLOBBER, DUPIN, DUPOUT, RDWR, HEREDOC, HERESTR, OUTERR, APPENDERR } type;
    int fd;                // target fd (-1 = default for the type)
    std::string word;      // file name / fd / here-string (raw, expanded at run time)
    std::string body;      // here-document text
    bool expand_body = true;
    bool strip_tabs = false;
};

struct CaseItem {
    std::vector<std::string> patterns;
    NodeP body;
    int term = 0;   // 0 ";;", 1 ";&", 2 ";;&"
};

enum NT { SIMPLE, PIPE, AND, OR, LIST, ASYNC, NOT, SUBSHELL, GROUP, IF, WHILE, UNTIL, FOR, CASE, FUNCDEF, ARITH, COND, ARITHFOR, TIMED };

struct Node {
    NT t;
    int line = 0;
    std::vector<std::string> words;      // SIMPLE argv, COND tokens, FOR list
    std::vector<std::string> assigns;    // SIMPLE: NAME=value
    std::vector<Redir> redirs;
    std::vector<NodeP> kids;             // PIPE stages, LIST items, IF cond/then pairs (+ else), loop cond/body
    std::string name;                    // FOR variable, FUNCDEF name
    std::string text;                    // ARITH expression, ARITHFOR "init;cond;step", source of a function
    bool has_list = false;               // FOR ... in
    bool pipe_stderr = false;            // |& on a PIPE stage boundary (per stage, in words of PIPE? kept per kid)
    std::vector<bool> stage_err;         // PIPE: |& after stage i
    std::vector<CaseItem> items;
    std::string src;                     // the source text (jobs, history of `type`)
    explicit Node(NT tt) : t(tt) {}
};

enum ParseStatus { P_OK, P_INCOMPLETE, P_ERROR, P_EOF };

// ---------------------------------------------------------------- variables
struct Var {
    std::vector<std::string> v;   // index 0 = scalar value; arrays use more (sparse arrays are compacted)
    std::map<std::string, std::string> assoc;
    bool exported = false, readonly = false, integer = false, array = false, is_assoc = false, set = true;
    bool lower = false, upper = false;
};

struct Job {
    int id;
    int pgid;
    std::vector<int> pids;
    std::vector<int> status;   // per pid, -1 while running
    std::string cmd;
    enum { RUNNING, STOPPED, DONE } state = RUNNING;
    bool notified = false;
    int last_status = 0;
};

class Shell;

struct LineEditor {
    std::shared_ptr<os::Reader> rd;   // stdin when it is not a terminal
    std::string kill;                 // the kill ring (one entry)
};

class Shell {
public:
    Shell();
    ~Shell();
    Shell(const Shell &) = default;   // subshells are copies

    // Entry points
    int run_string(const std::string &src, const std::string &name = "");   // parse + run, command by command
    int run_file(const std::string &path, const std::vector<std::string> &args, bool source = false);
    int interactive();    // the prompt loop
    int main(int argc, char **argv);   // `bash [options] [file|-c cmd] [args]`

    // State
    std::map<std::string, Var> vars;
    std::vector<std::map<std::string, std::pair<bool, Var>>> locals;   // saved outer values per function call
    std::map<std::string, NodeP> funcs;
    std::map<std::string, std::string> aliases;
    std::vector<std::string> pos;   // $1..
    std::string arg0 = "bash";
    int status = 0;
    int last_bg = 0;
    std::vector<int> pipestatus;
    bool interactive_ = false, login = false;
    // set -o
    bool o_errexit = false, o_xtrace = false, o_nounset = false, o_noglob = false, o_pipefail = false, o_noclobber = false,
         o_verbose = false, o_monitor = false, o_allexport = false, o_noexec = false, o_hashall = true, o_ignoreeof = false,
         o_notify = false;
    // shopt
    bool s_nullglob = false, s_dotglob = false, s_nocaseglob = false, s_failglob = false, s_extglob = false, s_globstar = false,
         s_expand_aliases = true, s_nocasematch = false, s_lastpipe = false;
    std::map<int, std::string> traps;   // 0 = EXIT
    std::vector<std::shared_ptr<Job>> jobs;
    std::vector<std::string> dirstack;
    std::map<std::string, std::string> hash;   // command -> path
    int func_depth = 0;
    int loop_depth = 0;
    int breaking = 0, continuing = 0;
    bool returning = false, exiting = false;
    int exit_code = 0;
    int lineno = 0;
    bool in_cond = false;     // errexit is ignored inside if/while/&&/|| conditions
    bool is_subshell = false;
    uint32_t start_ms = 0;
    std::vector<std::string> funcname;
    std::vector<std::string> history;
    int hist_base = 1;
    std::string histfile;
    std::shared_ptr<LineEditor> editor;

    // Variables
    std::string get(const std::string &name) const;   // scalar value ($name), specials included
    bool isset(const std::string &name) const;
    int set(const std::string &name, const std::string &val, bool local = false);   // -1 readonly
    int set_array(const std::string &name, const std::vector<std::string> &vals);
    void unset(const std::string &name);
    Var *find_var(const std::string &name);
    void export_var(const std::string &name, bool on = true);
    std::vector<std::string> environ() const;   // exported NAME=value list
    void import_env(const std::vector<std::string> &env);
    void declare_local(const std::string &name);

    // Expansion (expand.cpp)
    std::vector<std::string> expand_words(const std::vector<std::string> &words, bool glob = true);
    std::vector<std::string> expand_word(const std::string &w, bool split = true, bool glob = true);
    std::string expand_str(const std::string &w);            // no splitting/globbing ("$x" semantics)
    std::string expand_pattern(const std::string &w);        // for case/[[ ==: quoted parts escaped
    std::string expand_heredoc(const std::string &body);
    std::string command_subst(const std::string &src);
    long long arith(const std::string &expr, bool *ok = nullptr);
    std::string tilde(const std::string &w);
    std::vector<std::string> glob(const std::string &pattern);
    std::string prompt(const std::string &ps);               // PS1 escapes
    std::string expand_regex(const std::string &w);          // for [[ =~: quoted parts literal
    bool expand_error = false;
    int cmdsub_status = -1;   // status of the last $(...) in the current command
    std::vector<int> psub_fds; // process-substitution fds to close after the command
    uint32_t ign_inherit = 0;  // signals ignored by trap '' (inherited by children)
    bool interrupted = false;  // ^C in the interactive shell: unwind to the prompt
    int my_pgid = 0;

    // Execution (exec.cpp)
    int run(const NodeP &n);
    int run_simple(const NodeP &n, bool fork_last = false);
    int run_pipeline(const NodeP &n);
    int run_async(const NodeP &n);
    int run_subshell(const NodeP &n, bool wait_it = true, os::FileP out = nullptr, int *pid_out = nullptr);
    int exec_external(const std::vector<std::string> &argv, const std::vector<std::string> &assigns, bool in_child);
    int call_function(const NodeP &body, const std::vector<std::string> &argv);
    bool apply_redirs(const std::vector<Redir> &rs, os::FileP saved[16], bool *saved_mask);
    void restore_redirs(os::FileP saved[16], bool *saved_mask);
    std::string find_in_path(const std::string &cmd, bool *is_applet = nullptr);
    int wait_job(const std::shared_ptr<Job> &j);
    std::shared_ptr<Job> add_job(int pgid, const std::vector<int> &pids, const std::string &cmd);
    void reap_jobs(bool report);
    std::shared_ptr<Job> job_spec(const std::string &spec);
    void run_traps();
    void run_exit_trap();
    bool errexit_check(int st);
    std::string describe(const NodeP &n) const;              // the command text, for jobs/ps
    int run_source_text(const std::string &src, const std::string &name);

    // Builtins (builtins.cpp)
    using Builtin = int (*)(Shell &, std::vector<std::string> &);
    static Builtin builtin(const std::string &name);
    static bool special_builtin(const std::string &name);
    static std::vector<std::string> builtin_names();

    // Line editing / history (lineedit.cpp)
    bool read_line(const std::string &prompt, std::string *line);   // false at EOF
    void add_history(const std::string &line);
    void load_history();
    void save_history();
    bool history_expand(std::string &line);
    std::vector<std::string> complete(const std::string &line, size_t cursor, size_t *word_start);

    // Parsing (parse.cpp)
    ParseStatus parse_one(std::string &src, size_t &pos, NodeP *out, std::string *err, int *line);
};

// Shared with the external commands of the same name.
int do_echo(const std::vector<std::string> &args);
int do_printf(const std::vector<std::string> &args, std::string *out = nullptr);
int do_test(std::vector<std::string> args, bool bracket);
bool valid_name(const std::string &s);

// The current process's shell (for applets that call back, like `xargs` running functions: none) and
// the entry used by the bash/sh applets and the login.
int shell_main(int argc, char **argv);
// Run a program by name (PATH lookup, scripts, #!) as a child process and wait for it; in_place runs it
// in the calling process instead, like exec (env, nice, sudo). Returns its exit status (127 not found).
int run_program(const std::vector<std::string> &argv, bool in_place = false);
// Run a shell command line (bash -c) as a child process with output to the given fd table.
int run_shell_command(const std::string &cmdline);

}  // namespace sh
