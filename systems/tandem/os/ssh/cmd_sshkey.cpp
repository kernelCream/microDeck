// ssh-keygen: a key of one's own, and the list of known machines. ssh-copy-id: puts the key on another computer.
#include "ssh.h"
#include <stdlib.h>
#include <string.h>

int ssh_option(char c, const char *v, ssh::Options *o, std::string *cfg, const char *cmd);
bool ssh_settle(ssh::Options *o, const std::string &cfg);
using os::eprintf;
using namespace ssh;

static const char KEYGEN_USAGE[] =
    "usage: ssh-keygen [-q] [-t ed25519] [-f file] [-N passphrase] [-C comment]\n"
    "       ssh-keygen -l [-f file]       the key's fingerprint\n"
    "       ssh-keygen -y [-f file]       the public half\n"
    "       ssh-keygen -F host | -R host  look for a known machine, or forget it\n";

static std::string host_word()
{
    std::string h;
    vfs::read_file("/etc/hostname", &h);
    h = util::trim(h);
    return h.empty() ? "microdeck" : h;
}
static bool make_key(const std::string &file, const std::string &pass, const std::string &comment, bool quiet)
{
    std::string pub;
    const std::string sec = ed25519_new(comment, pass, &pub);
    if (sec.empty()) { eprintf("ssh-keygen: the key couldn't be made (out of memory?)\n"); return false; }
    int e = vfs::write_file(file, sec, false, 0600);
    if (e >= 0) { vfs::chmod(file, 0600); e = vfs::write_file(file + ".pub", pub, false, 0644); }
    if (e < 0) { eprintf("Saving key \"%s\" failed: %s\n", file.c_str(), os::errstr(e)); return false; }
    std::string blob;
    unb64(util::split_ws(pub)[1], &blob);
    if (!quiet) os::printf("Your identification has been saved in %s\nYour public key has been saved in %s.pub\nThe key fingerprint is:\n%s %s\n", file.c_str(), file.c_str(), fingerprint(blob).c_str(), comment.c_str());
    return true;
}

static int cmd_keygen(int argc, char **argv)
{
    std::string file, pass, comment = os::self()->getenv("USER") + "@" + host_word(), type = "ed25519", host;
    char what = 0;
    bool have_pass = false, quiet = false;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") { os::printf("%s", KEYGEN_USAGE); return 0; }
        if (a.size() < 2 || a[0] != '-') { eprintf("Too many arguments.\n%s", KEYGEN_USAGE); return 1; }
        const char c = a[1];
        const char *v = nullptr;
        if (strchr("tfNCFRbaPHmOZI", c)) {
            v = a.size() > 2 ? argv[i] + 2 : i + 1 < argc ? argv[++i] : nullptr;
            if (!v) { eprintf("option requires an argument -- %c\n%s", c, KEYGEN_USAGE); return 1; }
        }
        if (c == 't') type = util::lower(v);
        else if (c == 'f') file = expand(v);
        else if (c == 'N') pass = v, have_pass = true;
        else if (c == 'C') comment = v;
        else if (c == 'F' || c == 'R') what = c, host = v;
        else if (c == 'l' || c == 'y') what = c;
        else if (c == 'q') quiet = true;
        else if (c != 'b' && c != 'a') { eprintf("ssh-keygen: -%c isn't supported here\n%s", c, KEYGEN_USAGE); return 1; }
    }
    if (what == 'F' || what == 'R') {
        const std::string k = file.empty() ? home_file("known_hosts") : file;
        std::vector<int> lines;
        const int e = known_remove(k, host, &lines, what == 'F');
        if (e < 0) { eprintf("Cannot stat %s: %s\n", k.c_str(), os::errstr(e)); return 255; }
        if (lines.empty()) { if (what == 'R') os::printf("Host %s not found in %s\n", host.c_str(), k.c_str()); return what == 'R' ? 0 : 1; }
        for (int n : lines) os::printf("# Host %s found: line %d\n", host.c_str(), n);
        if (what == 'F') {
            std::string d;
            vfs::read_file(k, &d);
            auto v = util::split(d, '\n');
            for (int n : lines) os::printf("%s\n", v[n - 1].c_str());
        } else os::printf("%s updated.\nOriginal contents retained as %s.old\n", k.c_str(), k.c_str());
        return 0;
    }
    if (what) {
        if (file.empty()) file = home_file("id_ed25519");
        std::string d;
        Key k;
        std::string err;
        const int e = vfs::read_file(file, &d);
        if (e < 0) { eprintf("%s: %s\n", file.c_str(), os::errstr(e)); return 255; }
        auto w = util::split_ws(d);
        if (d.find("PRIVATE KEY") != std::string::npos) { if (!load_key(file, &k, &err)) { eprintf("%s: %s\n", file.c_str(), err.c_str()); return 255; } }
        else if (w.size() > 1) { unb64(w[1], &k.pub); if (w.size() > 2) k.comment = w[2]; }
        if (k.pub.empty()) { eprintf("%s is not a public key file.\n", file.c_str()); return 255; }
        if (what == 'y') os::printf("%s %s%s\n", type_of(k.pub).c_str(), b64(k.pub).c_str(), k.comment.empty() ? "" : (" " + k.comment).c_str());
        else {
            const std::string t = nice_type(type_of(k.pub));
            int bits = 256;
            if (t == "RSA") { const std::string n = k.pub.substr(4 + 7); const size_t el = (uint8_t)n[3]; if (n.size() > 8 + el) bits = (((uint8_t)n[4 + el + 2] << 8 | (uint8_t)n[4 + el + 3]) - 1) * 8; }
            else if (type_of(k.pub).find("384") != std::string::npos) bits = 384;
            else if (type_of(k.pub).find("521") != std::string::npos) bits = 521;
            os::printf("%d %s %s (%s)\n", bits, fingerprint(k.pub).c_str(), k.comment.empty() ? "no comment" : k.comment.c_str(), t.c_str());
        }
        return 0;
    }
    if (type != "ed25519") { eprintf("ssh-keygen: only ed25519 keys are made here: the shortest, and what every SSH server since 2014 knows\n(rsa and ecdsa keys made elsewhere can be used.)\n"); return 1; }
    if (!quiet) os::printf("Generating public/private ed25519 key pair.\n");
    const std::string def = home_file("id_ed25519");
    if (file.empty()) {
        bool ok;
        file = ask("Enter file in which to save the key (" + def + "): ", true, &ok);
        if (!ok) return 1;
        file = file.empty() ? def : expand(file);
    }
    if (file == def) make_dir();
    if (vfs::exists(file)) {
        eprintf("%s already exists.\n", file.c_str());
        const std::string y = util::lower(ask("Overwrite (y/n)? ", true));
        if (y != "y" && y != "yes") return 1;
    }
    while (!have_pass) {
        bool ok, ok2;
        pass = ask("Enter passphrase (empty for no passphrase): ", false, &ok);
        if (!ok) return 1;
        if (pass != ask("Enter same passphrase again: ", false, &ok2)) { eprintf("Passphrases do not match.  Try again.\n"); if (!ok2) return 1; continue; }
        have_pass = true;
    }
    return make_key(file, pass, comment, quiet) ? 0 : 1;
}
DCMD_ALIAS(ssh_keygen, "ssh-keygen", cmd_keygen, 32, "OpenSSH-style authentication key utility")

static const char COPY_USAGE[] =
    "usage: ssh-copy-id [-i file] [-p port] [-o ssh_option] [name@]host\n"
    "  Puts your key on another computer, so signing in there needs no password. Makes one first if you have none.\n";

static int cmd_copy_id(int argc, char **argv)
{
    Conn c;
    std::string cfg, key, target;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { os::printf("%s", COPY_USAGE); return 0; }
        if (a[0] != '-') { target = a; continue; }
        const char *v = nullptr;
        if (a[1] && strchr("ipoF", a[1])) { v = a[2] ? a + 2 : i + 1 < argc ? argv[++i] : nullptr; if (!v) { eprintf("%s", COPY_USAGE); return 1; } }
        if (a[1] == 'i') { key = expand(v); if (util::ends_with(key, ".pub")) key.resize(key.size() - 4); }
        else if (a[1] == 'p') c.o.port = atoi(v);
        else if (a[1] == 'f' || a[1] == 'n') {}
        else if (ssh_option(a[1], v, &c.o, &cfg, "ssh-copy-id") <= 0) { eprintf("%s", COPY_USAGE); return 1; }
    }
    if (target.empty()) { eprintf("%s", COPY_USAGE); return 1; }
    parse_target(target, &c.o);
    if (!ssh_settle(&c.o, cfg)) return 1;
    if (key.empty()) {
        for (const char *n : {"id_ed25519", "id_ecdsa", "id_rsa"}) if (key.empty() && vfs::exists(home_file(n))) key = home_file(n);
        if (key.empty()) {
            os::printf("You have no key yet: making one.\n");
            os::flush();
            make_dir();
            key = home_file("id_ed25519");
            if (!make_key(key, "", os::self()->getenv("USER") + "@" + host_word(), true)) return 1;
        }
    }
    Key k;
    std::string err;
    if (!load_key(key, &k, &err) || k.pub.empty()) { eprintf("ssh-copy-id: %s: %s\n", key.c_str(), err.empty() ? "its public half is missing" : err.c_str()); return 1; }
    const std::string line = type_of(k.pub) + " " + b64(k.pub) + " " + (k.comment.empty() ? "tandem" : k.comment);
    c.o.command.clear();
    if (!c.open()) return stop() ? 130 : 1;
    std::string out, cmd;
    const std::string b = b64(k.pub);
    if (c.windows()) {
        // Windows keeps an administrator's keys in one file for all of them, which only they and the system may touch.
        // Typed in through stdin, so nothing in it can be taken for a command.
        cmd = "powershell -NoProfile -NonInteractive -Command \"$k=[Console]::In.ReadLine();"
              "$adm=([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator);"
              "if($adm){$f=Join-Path $env:ProgramData 'ssh\\administrators_authorized_keys'}else{$d=Join-Path $env:USERPROFILE '.ssh';New-Item -Force -ItemType Directory $d|Out-Null;$f=Join-Path $d 'authorized_keys'};"
              "if((Test-Path $f) -and (Select-String -Quiet -SimpleMatch -Path $f -Pattern ($k -split ' ')[1])){'tandem-had'}else{Add-Content -Encoding ascii -Path $f -Value $k;"
              "if($adm){icacls $f /inheritance:r /grant '*S-1-5-32-544:F' /grant '*S-1-5-18:F'|Out-Null};'tandem-added'}\"";
    } else {
        cmd = "exec sh -c 'cd; umask 077; mkdir -p .ssh; f=.ssh/authorized_keys; read -r k; b=${k#* }; b=${b%% *}; if grep -qF \"$b\" \"$f\" 2>/dev/null; then echo tandem-had; "
              "else [ -s \"$f\" ] && [ -n \"$(tail -c 1 \"$f\")\" ] && echo >> \"$f\"; printf \"%s\\n\" \"$k\" >> \"$f\" && echo tandem-added; fi'";
    }
    const int st = c.exec(cmd, line + "\n", &out);
    const std::string as = c.o.user + "@" + c.o.alias;
    const std::string port = c.o.port == 22 ? "" : "-p " + std::to_string(c.o.port) + " ";
    if (out.find("tandem-added") != std::string::npos) os::printf("Your key is on %s now. Try: ssh %s%s\n", c.o.host.c_str(), port.c_str(), as.c_str());
    else if (out.find("tandem-had") != std::string::npos) os::printf("%s has your key already.\n", c.o.host.c_str());
    else { eprintf("ssh-copy-id: %s didn't take it (%d)%s%s\n", c.o.host.c_str(), st, out.empty() ? "" : ": ", util::trim(out).c_str()); return 1; }
    return 0;
}
DCMD_ALIAS(ssh_copy_id, "ssh-copy-id", cmd_copy_id, 40, "install your public key on a remote machine")
