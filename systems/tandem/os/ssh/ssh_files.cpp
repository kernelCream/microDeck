// ~/.ssh: the config file, the machines known, and keys.
#include "ssh.h"
#include "../kernel/hash.h"
#include "../kernel/port.h"
#include "mbedtls/aes.h"
#include "mbedtls/base64.h"
#include "monocypher-ed25519.h"
#include <string.h>
#include <stdlib.h>
#include <algorithm>

extern "C" int ssh2_bcrypt_pbkdf(const char *pass, size_t passlen, const uint8_t *salt, size_t saltlen, uint8_t *key, size_t keylen, unsigned int rounds);

namespace ssh {

static std::string home()
{
    std::string h = os::self()->getenv("HOME");
    return h.empty() ? "/root" : h;
}
std::string home_file(const std::string &name) { return home() + "/.ssh/" + name; }
int make_dir()
{
    const std::string d = home() + "/.ssh";
    if (vfs::isdir(d)) return 0;
    return vfs::mkdir(d, 0700);
}
std::string expand(const std::string &path)
{
    if (path == "~") return home();
    if (path.compare(0, 2, "~/") == 0) return home() + path.substr(1);
    return path;
}
std::string b64(const std::string &raw)
{
    size_t n = 0;
    std::string o((raw.size() + 2) / 3 * 4 + 1, 0);
    mbedtls_base64_encode((unsigned char *)&o[0], o.size(), &n, (const unsigned char *)raw.data(), raw.size());
    o.resize(n);
    return o;
}
bool unb64(const std::string &text, std::string *raw)
{
    size_t n = 0;
    raw->assign(text.size() / 4 * 3 + 4, 0);
    const bool ok = !mbedtls_base64_decode((unsigned char *)&(*raw)[0], raw->size(), &n, (const unsigned char *)text.data(), text.size());
    raw->resize(ok ? n : 0);
    return ok && n;
}
std::string fingerprint(const std::string &blob)
{
    std::string f = b64(hash::raw(hash::SHA256, blob));
    while (!f.empty() && f.back() == '=') f.pop_back();
    return "SHA256:" + f;
}

namespace {
// what SSH's messages and keys are made of: numbers of 4 bytes, and texts with their length before them
struct In {
    const std::string &d;
    size_t at = 0;
    bool ok = true;
    uint32_t u32()
    {
        if (d.size() - at < 4) { ok = false; return 0; }
        const uint8_t *p = (const uint8_t *)d.data() + at;
        at += 4;
        return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    std::string str()
    {
        const uint32_t n = u32();
        if (!ok || n > d.size() - at) { ok = false; return ""; }
        at += n;
        return d.substr(at - n, n);
    }
};
std::string u32(uint32_t v) { const char b[4] = {(char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v}; return std::string(b, 4); }
std::string str(const std::string &s) { return u32((uint32_t)s.size()) + s; }
}  // namespace

std::string type_of(const std::string &blob) { In i{blob}; return i.str(); }
std::string nice_type(const std::string &t)
{
    if (t == "ssh-ed25519") return "ED25519";
    if (t == "ssh-rsa") return "RSA";
    if (t.compare(0, 6, "ecdsa-") == 0) return "ECDSA";
    return util::upper(t);
}
std::string host_name(const std::string &host, int port) { return port == 22 || !port ? host : "[" + host + "]:" + std::to_string(port); }

// ---------------------------------------------------------------- known_hosts
namespace {
struct Line { int no; std::string text, marker, names, type, key; };
std::vector<Line> known_lines(const std::string &file)
{
    std::vector<Line> v;
    std::string d;
    if (vfs::read_file(file, &d) < 0) return v;
    int no = 0;
    for (auto &l : util::split(d, '\n')) {
        no++;
        Line k{no, l, "", "", "", ""};
        auto w = util::split_ws(l);
        size_t i = 0;
        if (!w.empty() && w[0][0] == '@') k.marker = w[i++];
        if (w.size() >= i + 3 && w[i][0] != '#') k.names = w[i], k.type = w[i + 1], k.key = w[i + 2];
        v.push_back(k);
    }
    if (!v.empty() && v.back().text.empty()) v.pop_back();   // after the last newline
    return v;
}
bool names_have(const std::string &names, const std::string &name)
{
    if (names.compare(0, 3, "|1|") == 0) {   // hashed, so nobody can read where you go
        const size_t p = names.find('|', 3);
        std::string salt, want;
        return p != std::string::npos && unb64(names.substr(3, p - 3), &salt) && unb64(names.substr(p + 1), &want) && hash::hmac(hash::SHA1, salt, name) == want;
    }
    bool yes = false;
    for (auto &n : util::split(names, ',')) {
        const bool no = !n.empty() && n[0] == '!';
        const std::string pat = util::lower(no ? n.substr(1) : n);
        bool m = pat == name;   // [host]:port has a glob's letters in it
        if (!m && pat.find('[') == std::string::npos) m = util::fnmatch(pat.c_str(), name.c_str());
        if (m && no) return false;
        yes = yes || m;
    }
    return yes;
}
}  // namespace

Known known_check(const std::string &file, const std::string &host, const std::string &blob, int *line)
{
    const std::string name = util::lower(host), key = b64(blob), type = type_of(blob);
    Known r = Known::NO;
    for (auto &l : known_lines(file)) {
        if (l.names.empty() || !names_have(l.names, name) || l.marker == "@cert-authority") continue;
        if (l.marker == "@revoked") { if (l.key == key) { *line = l.no; return Known::REVOKED; } continue; }
        if (l.key == key) { if (r != Known::REVOKED) r = Known::YES; *line = l.no; continue; }
        if (r == Known::NO && l.type == type) r = Known::CHANGED, *line = l.no;
        // another kind of key: it was asked for the kind that's known (hello), so a machine that no longer has that one has changed
        if (r == Known::NO) r = Known::CHANGED, *line = l.no;
    }
    return r;
}
std::vector<std::string> known_types(const std::string &file, const std::string &host)
{
    std::vector<std::string> v;
    for (auto &l : known_lines(file))
        if (!l.names.empty() && l.marker.empty() && names_have(l.names, util::lower(host)) && std::find(v.begin(), v.end(), l.type) == v.end()) v.push_back(l.type);
    return v;
}
int known_add(const std::string &file, const std::string &host, const std::string &blob)
{
    if (file == home_file("known_hosts")) make_dir();
    std::string d;
    vfs::read_file(file, &d);
    return vfs::write_file(file, std::string(d.empty() || d.back() == '\n' ? "" : "\n") + util::lower(host) + " " + type_of(blob) + " " + b64(blob) + "\n", true, 0600);
}
int known_remove(const std::string &file, const std::string &host, std::vector<int> *lines, bool find_only)
{
    std::string keep;
    if (!vfs::exists(file)) return -ENOENT;
    for (auto &l : known_lines(file)) {
        if (!l.names.empty() && names_have(l.names, util::lower(host))) lines->push_back(l.no);
        else keep += l.text + "\n";
    }
    if (lines->empty() || find_only) return 0;
    std::string old;
    vfs::read_file(file, &old);
    vfs::write_file(file + ".old", old, false, 0600);
    return vfs::write_file(file, keep, false, 0600);
}

// ---------------------------------------------------------------- the config file
bool parse_forward(const std::string &s, Forward *f)   // [bind:]port:host:hostport
{
    std::vector<std::string> v;
    std::string w;
    bool in = false;
    for (char c : s) {
        if (c == '[') in = true;
        else if (c == ']') in = false;
        else if (c == ':' && !in) v.push_back(w), w.clear();
        else w += c;
    }
    v.push_back(w);
    if (v.size() == 4) { f->bind = v[0].empty() || v[0] == "*" ? "0.0.0.0" : v[0] == "localhost" ? "127.0.0.1" : v[0]; v.erase(v.begin()); }
    if (v.size() != 3) return false;
    f->port = atoi(v[0].c_str()), f->host = v[1], f->hport = atoi(v[2].c_str());
    return f->port > 0 && f->port < 65536 && f->hport > 0 && f->hport < 65536 && !f->host.empty();
}
void parse_target(const std::string &s, Options *o)
{
    std::string t = s;
    const bool url = t.compare(0, 6, "ssh://") == 0;
    if (url) { t = t.substr(6); if (!t.empty() && t.back() == '/') t.pop_back(); }
    const size_t at = t.rfind('@');
    if (at != std::string::npos) { if (o->user.empty()) o->user = t.substr(0, at); t = t.substr(at + 1); }
    const size_t c = t.rfind(':');
    if (url && c != std::string::npos) { if (!o->port) o->port = atoi(t.c_str() + c + 1); t = t.substr(0, c); }
    o->alias = t;
}
bool Options::set(const std::string &line, std::string *err)
{
    size_t p = line.find_first_of(" \t=");
    const std::string k = util::lower(line.substr(0, p));
    std::string v = p == std::string::npos ? "" : util::trim(line.substr(p));
    if (!v.empty() && v[0] == '=') v = util::trim(v.substr(1));
    if (v.size() > 1 && v[0] == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
    if (v.empty()) { *err = "missing argument for " + k; return false; }
    const bool yes = util::lower(v) == "yes" || util::lower(v) == "true";
    auto first = [&](std::string *to) { if (to->empty()) *to = v; };
    if (k == "hostname") first(&host);
    else if (k == "user") first(&user);
    else if (k == "port") { if (!port) port = atoi(v.c_str()); if (port <= 0 || port > 65535) { *err = "Bad port '" + v + "'"; return false; } }
    else if (k == "identityfile") keys.push_back(expand(v));
    else if (k == "identitiesonly") only_keys = only_keys || yes;
    else if (k == "stricthostkeychecking") { v = util::lower(v); if (v == "off") v = "no"; first(&strict); }
    else if (k == "userknownhostsfile") { v = expand(util::split_ws(v)[0]); first(&known); }
    else if (k == "connecttimeout") { if (!timeout) timeout = atoi(v.c_str()); }
    else if (k == "serveraliveinterval") { if (alive < 0) alive = atoi(v.c_str()); }
    else if (k == "serveralivecountmax") { if (!alive_max) alive_max = atoi(v.c_str()); }
    else if (k == "requesttty") { v = util::lower(v); first(&tty); }
    else if (k == "remotecommand") first(&command);
    else if (k == "batchmode") batch = batch || yes;
    else if (k == "preferredauthentications") first(&auths);
    else if (k == "ciphers") { if (!strchr("+-^", v[0])) first(&ciphers); }
    else if (k == "localforward") {
        Forward f;
        auto w = util::split_ws(v);
        if (w.size() == 2) v = w[0] + ":" + w[1];
        if (!parse_forward(v, &f)) { *err = "Bad local forwarding specification '" + v + "'"; return false; }
        forwards.push_back(f);
    } else if (k == "proxyjump" || k == "proxycommand") { if (util::lower(v) != "none") { *err = k + " isn't supported here"; return false; } }
    // the rest of OpenSSH's options are let through: a config copied from a computer should work
    return true;
}
bool Options::read_config(const std::string &file, bool must, std::string *err)
{
    std::string d;
    const int e = vfs::read_file(file, &d);
    if (e < 0) { if (must) *err = "Can't open user config file " + file + ": " + os::errstr(e); return !must; }
    bool on = true;
    int no = 0;
    for (auto &raw : util::split(d, '\n')) {
        no++;
        const std::string l = util::trim(raw);
        if (l.empty() || l[0] == '#') continue;
        const size_t p = l.find_first_of(" \t=");
        const std::string k = util::lower(l.substr(0, p));
        if (k == "host") {
            on = false;
            bool no_ = false;
            for (auto &w : util::split_ws(p == std::string::npos ? "" : l.substr(p + 1))) {
                const bool n = w[0] == '!';
                if (util::fnmatch(w.c_str() + n, alias.c_str())) { if (n) no_ = true; else on = true; }
            }
            if (no_) on = false;
            continue;
        }
        if (k == "match") { on = util::lower(util::trim(l.substr(5))) == "all"; continue; }
        if (on && !set(l, err)) { *err = file + " line " + std::to_string(no) + ": " + *err; return false; }
    }
    return true;
}
void Options::finish()
{
    if (host.empty()) host = alias;
    const size_t p = host.find("%h");
    if (p != std::string::npos) host.replace(p, 2, alias);
    if (user.empty()) user = os::self()->getenv("USER");
    if (user.empty()) user = "deck";
    if (!port) port = 22;
    if (strict.empty()) strict = "ask";
    if (known.empty()) known = home_file("known_hosts");
    if (!timeout) timeout = 20;
    if (alive < 0) alive = 30;      // Wi-Fi goes, and a dead connection would hang there for ever
    if (alive_max <= 0) alive_max = 3;
    if (tty.empty()) tty = "auto";
    if (!only_keys || keys.empty())
        for (const char *n : {"id_ed25519", "id_ecdsa", "id_rsa"}) {
            const std::string f = home_file(n);
            if (std::find(keys.begin(), keys.end(), f) == keys.end() && vfs::exists(f)) keys.push_back(f);
        }
}

// ---------------------------------------------------------------- keys
static const char BEGIN[] = "-----BEGIN OPENSSH PRIVATE KEY-----", END[] = "-----END OPENSSH PRIVATE KEY-----";

bool load_key(const std::string &file, Key *k, std::string *err)
{
    k->file = file;
    const int e = vfs::read_file(file, &k->text, 32 * 1024);
    if (e < 0) { *err = os::errstr(e); return false; }
    std::string t;
    for (char c : k->text) if (c != '\r') t += c;   // from Windows
    if (!t.empty() && t.back() != '\n') t += '\n';
    k->text = t;
    const size_t a = t.find(BEGIN), b = t.find(END);
    if (a != std::string::npos && b != std::string::npos && b > a) {
        std::string body, raw;
        for (char c : t.substr(a + sizeof BEGIN - 1, b - a - sizeof BEGIN + 1)) if ((unsigned char)c > ' ') body += c;
        if (!unb64(body, &raw) || raw.compare(0, 15, std::string("openssh-key-v1\0", 15)) != 0) { *err = "invalid format"; return false; }
        In i{raw, 15};
        const std::string cipher = i.str();
        i.str(), i.str(), i.u32();
        k->pub = i.str();
        if (!i.ok) { *err = "invalid format"; return false; }
        k->encrypted = cipher != "none";
    } else if (t.find("PRIVATE KEY-----") != std::string::npos) {
        k->encrypted = t.find("ENCRYPTED") != std::string::npos;
    } else { *err = "invalid format"; return false; }
    std::string p;
    if (vfs::read_file(file + ".pub", &p) >= 0) {
        auto w = util::split_ws(p);
        if (w.size() >= 2 && k->pub.empty()) unb64(w[1], &k->pub);
        for (size_t i = 2; i < w.size(); i++) k->comment += (i > 2 ? " " : "") + w[i];
    }
    return true;
}

std::string ed25519_new(const std::string &comment, const std::string &pass, std::string *pub_line)
{
    uint8_t seed[32], sec[64], pub[32], salt[16], chk[4];
    port::random_bytes(seed, sizeof seed);
    port::random_bytes(salt, sizeof salt);
    port::random_bytes(chk, sizeof chk);
    crypto_ed25519_key_pair(sec, pub, seed);
    const std::string p((char *)pub, 32), blob = str("ssh-ed25519") + str(p), c((char *)chk, 4);
    std::string in = c + c + str("ssh-ed25519") + str(p) + str(std::string((char *)sec, 64)) + str(comment);
    const size_t block = pass.empty() ? 8 : 16;
    for (int i = 1; in.size() % block; i++) in += (char)i;
    std::string out("openssh-key-v1\0", 15);
    if (pass.empty()) out += str("none") + str("none") + str("");
    else {
        const std::string sa((char *)salt, 16);
        uint8_t k[48];
        if (ssh2_bcrypt_pbkdf(pass.data(), pass.size(), salt, sizeof salt, k, sizeof k, 16)) { crypto_wipe(sec, sizeof sec), crypto_wipe(seed, sizeof seed); return ""; }   // a key locked with rubbish would be lost
        mbedtls_aes_context a;
        mbedtls_aes_init(&a);
        mbedtls_aes_setkey_enc(&a, k, 256);
        size_t off = 0;
        uint8_t ctr[16], sb[16];
        memcpy(ctr, k + 32, 16);
        mbedtls_aes_crypt_ctr(&a, in.size(), &off, ctr, sb, (const uint8_t *)in.data(), (uint8_t *)&in[0]);
        mbedtls_aes_free(&a);
        crypto_wipe(k, sizeof k);
        out += str("aes256-ctr") + str("bcrypt") + str(str(sa) + u32(16));
    }
    out += u32(1) + str(blob) + str(in);
    crypto_wipe(sec, sizeof sec), crypto_wipe(seed, sizeof seed);
    *pub_line = "ssh-ed25519 " + b64(blob) + " " + comment + "\n";
    const std::string t = b64(out);
    std::string file = std::string(BEGIN) + "\n";
    for (size_t i = 0; i < t.size(); i += 70) file += t.substr(i, 70) + "\n";
    return file + END + "\n";
}

}  // namespace ssh
