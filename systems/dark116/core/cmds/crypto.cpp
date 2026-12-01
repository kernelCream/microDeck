// Hashes and cryptography: md5sum sha1sum sha224sum sha256sum sha384sum sha512sum cksum uuidgen mkpasswd
// openssl (dgst, enc, rand, passwd, base64, genrsa, rsa, x509, version, list). OpenSSL-compatible formats,
// computed by mbedTLS (hardware SHA/AES on the ESP32-S3).
#include "common.h"
#include "../hash.h"
#include "../port.h"
#include "mbedtls/cipher.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/md.h"
#include "mbedtls/pk.h"
#include "mbedtls/rsa.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/base64.h"
#include <string.h>
#include <stdlib.h>

using namespace cmd;

static int sum_main(int argc, char **argv, hash::Algo algo, const char *name)
{
    bool check = false, tag = false, quiet = false, status = false, zero = false, ignore_missing = false;
    os::Getopt g(argc, argv, "cbtwz", "check=c,binary=b,text=t,tag=#300,quiet=#301,status=#302,warn=w,zero=z,ignore-missing=#303,strict=#304");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'c') check = true;
        else if (c == 300) tag = true;
        else if (c == 301) quiet = true;
        else if (c == 302) status = true;
        else if (c == 303) ignore_missing = true;
        else if (c == 'z') zero = true;
        else if (c == 'b' || c == 't' || c == 'w' || c == 304) {}
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back("-");
    const char *tagname = algo == hash::MD5 ? "MD5" : algo == hash::SHA1 ? "SHA1" : algo == hash::SHA224 ? "SHA224" : algo == hash::SHA256 ? "SHA256" : algo == hash::SHA384 ? "SHA384" : "SHA512";
    auto digest_of = [&](const std::string &p, std::string *hex) -> bool {
        os::FileP f;
        if (!open_in(name, p, &f)) return false;
        hash::Ctx ctx(algo);
        char b[1024];
        long n;
        while ((n = f->read(b, sizeof b)) > 0) {
            ctx.update(b, n);
            if (stop()) return false;
        }
        if (n < 0) { eprintf("%s: %s: %s\n", name, p.c_str(), os::errstr((int)n)); return false; }
        *hex = hash::hex(ctx.digest());
        return true;
    };
    int r = 0;
    if (!check) {
        for (auto &p : ops) {
            std::string h;
            if (!digest_of(p, &h)) { r = 1; continue; }
            if (tag) os::printf("%s (%s) = %s%c", tagname, p.c_str(), h.c_str(), zero ? 0 : '\n');
            else os::printf("%s  %s%c", h.c_str(), p.c_str(), zero ? 0 : '\n');
        }
        return r;
    }
    int bad = 0, missing = 0, badfmt = 0, okc = 0;
    size_t hl = hash::size(algo) * 2;
    for (auto &p : ops) {
        each_line(name, {p}, [&](const std::string &l, bool, const std::string &) {
            std::string h, file;
            if (l.size() > hl + 2 && l[hl] == ' ' && (l[hl + 1] == ' ' || l[hl + 1] == '*')) { h = l.substr(0, hl); file = l.substr(hl + 2); }
            else if (!l.compare(0, strlen(tagname), tagname) && l.find(") = ") != std::string::npos) {
                size_t a = l.find('('), b = l.rfind(") = ");
                file = l.substr(a + 1, b - a - 1);
                h = l.substr(b + 4);
            } else { badfmt++; return true; }
            std::string got;
            vfs::Stat st;
            if (file != "-" && vfs::stat(file, &st)) {
                if (ignore_missing) return true;
                if (!status) eprintf("%s: %s: No such file or directory\n", name, file.c_str());
                if (!status) os::printf("%s: FAILED open or read\n", file.c_str());
                missing++;
                return true;
            }
            if (!digest_of(file, &got)) { missing++; return true; }
            bool ok = util::lower(h) == got;
            if (ok) okc++;
            else bad++;
            if (!status && !(ok && quiet)) os::printf("%s: %s\n", file.c_str(), ok ? "OK" : "FAILED");
            return true;
        });
    }
    if (!status) {
        if (badfmt) eprintf("%s: WARNING: %d line%s improperly formatted\n", name, badfmt, badfmt == 1 ? " is" : "s are");
        if (missing) eprintf("%s: WARNING: %d listed file%s could not be read\n", name, missing, missing == 1 ? "" : "s");
        if (bad) eprintf("%s: WARNING: %d computed checksum%s did NOT match\n", name, bad, bad == 1 ? "" : "s");
    }
    if (!okc && !bad && !missing) { eprintf("%s: %s: no properly formatted checksum lines found\n", name, ops[0].c_str()); return 1; }
    return bad || missing ? 1 : 0;
}
DCMD(md5sum, 8, "compute and check MD5 message digest") { return sum_main(argc, argv, hash::MD5, "md5sum"); }
DCMD(sha1sum, 8, "compute and check SHA1 message digest") { return sum_main(argc, argv, hash::SHA1, "sha1sum"); }
DCMD(sha224sum, 8, "compute and check SHA224 message digest") { return sum_main(argc, argv, hash::SHA224, "sha224sum"); }
DCMD(sha256sum, 8, "compute and check SHA256 message digest") { return sum_main(argc, argv, hash::SHA256, "sha256sum"); }
DCMD(sha384sum, 8, "compute and check SHA384 message digest") { return sum_main(argc, argv, hash::SHA384, "sha384sum"); }
DCMD(sha512sum, 8, "compute and check SHA512 message digest") { return sum_main(argc, argv, hash::SHA512, "sha512sum"); }

static uint32_t crc_table[256];
static void crc_init()
{
    // POSIX cksum: CRC-32 polynomial 0x04C11DB7, MSB first
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 24;
        for (int k = 0; k < 8; k++) c = c & 0x80000000u ? (c << 1) ^ 0x04C11DB7u : c << 1;
        crc_table[i] = c;
    }
}

DCMD(cksum, 8, "checksum and count the bytes in a file")
{
    if (!crc_table[1]) crc_init();
    auto ops = operands(argc, argv, 1);
    bool stdin_only = ops.empty();
    if (ops.empty()) ops.push_back("-");
    int r = 0;
    for (auto &p : ops) {
        os::FileP f;
        if (!open_in("cksum", p, &f)) { r = 1; continue; }
        uint32_t crc = 0;
        uint64_t len = 0;
        unsigned char b[1024];
        long n;
        while ((n = f->read(b, sizeof b)) > 0) {
            for (long i = 0; i < n; i++) crc = (crc << 8) ^ crc_table[((crc >> 24) ^ b[i]) & 0xff];
            len += n;
        }
        for (uint64_t l = len; l; l >>= 8) crc = (crc << 8) ^ crc_table[((crc >> 24) ^ (l & 0xff)) & 0xff];
        crc = ~crc;
        if (stdin_only) os::printf("%u %llu\n", (unsigned)crc, (unsigned long long)len);
        else os::printf("%u %llu %s\n", (unsigned)crc, (unsigned long long)len, p.c_str());
    }
    return r;
}

DCMD(uuidgen, 4, "create a new UUID value")
{
    std::string d;
    vfs::read_file("/proc/sys/kernel/random/uuid", &d);
    out(d);
    return 0;
}

DCMD(mkpasswd, 8, "overfeatured front end to crypt(3)")
{
    std::string method = "sha512crypt", pw, salt;
    int rounds = 0;
    bool stdin_pw = false;
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if ((a == "-m" || a == "--method") && i + 1 < argc) method = argv[++i];
        else if (!a.compare(0, 9, "--method=")) method = a.substr(9);
        else if ((a == "-S" || a == "--salt") && i + 1 < argc) salt = argv[++i];
        else if ((a == "-R" || a == "--rounds") && i + 1 < argc) rounds = atoi(argv[++i]);
        else if (a == "-s" || a == "--stdin") stdin_pw = true;
        else if (a == "-m" ) {}
        else if (pw.empty() && a[0] != '-') pw = a;
        else if (a[0] != '-') salt = a;
    }
    if (method == "help") { os::printf("Available methods:\nsha512crypt     SHA-512\nsha256crypt     SHA-256\n"); return 0; }
    if (pw.empty()) {
        if (stdin_pw || !os::isatty(0)) { os::Reader rd(0); rd.getline(pw); }
        else {
            extern std::string mkpasswd_read();
            os::Termios t = os::tty_getattr(), q = t;
            q.echo = false;
            os::tty_setattr(q);
            eprintf("Password: ");
            os::Reader rd(0);
            rd.getline(pw);
            os::tty_setattr(t);
            eprintf("\n");
        }
    }
    if (salt.empty()) salt = hash::random_salt(16);
    std::string setting = (rounds ? "rounds=" + std::to_string(rounds) + "$" : std::string()) + salt;
    if (method == "sha512crypt" || method == "sha-512" || method == "SHA-512") os::printf("%s\n", hash::crypt_sha512(pw, "$6$" + setting).c_str());
    else if (method == "sha256crypt" || method == "sha-256" || method == "SHA-256") os::printf("%s\n", hash::crypt_sha256(pw, "$5$" + setting).c_str());
    else { eprintf("Invalid method '%s'.\n", method.c_str()); return 1; }
    return 0;
}

// ---------------------------------------------------------------- openssl
static int rng_cb(void *, unsigned char *out, size_t n)
{
    port::random_bytes(out, n);
    return 0;
}

static bool read_input(const std::string &in, std::string *d)
{
    if (in.empty() || in == "-") { *d = os::read_all(0, 4 * 1024 * 1024); return true; }
    int e = vfs::read_file(in, d, 4 * 1024 * 1024);
    if (e) { eprintf("Can't open \"%s\" for reading, %s\n", in.c_str(), os::errstr(e)); return false; }
    return true;
}
static bool write_output(const std::string &outf, const std::string &d)
{
    if (outf.empty() || outf == "-") { os::outn(d.data(), d.size()); return true; }
    int e = vfs::write_file(outf, d);
    if (e) { eprintf("Can't open \"%s\" for writing, %s\n", outf.c_str(), os::errstr(e)); return false; }
    return true;
}
static std::string b64enc(const std::string &d, bool wrap)
{
    size_t olen = 0;
    mbedtls_base64_encode(nullptr, 0, &olen, (const unsigned char *)d.data(), d.size());
    std::string o(olen, 0);
    mbedtls_base64_encode((unsigned char *)&o[0], olen, &olen, (const unsigned char *)d.data(), d.size());
    o.resize(olen);
    if (!wrap) return o;
    std::string w;
    for (size_t i = 0; i < o.size(); i += 64) w += o.substr(i, 64) + "\n";
    return w;
}
static bool b64dec(const std::string &in, std::string *out)
{
    std::string s;
    for (char c : in) if (!isspace((unsigned char)c)) s += c;
    size_t olen = 0;
    mbedtls_base64_decode(nullptr, 0, &olen, (const unsigned char *)s.data(), s.size());
    out->assign(olen, 0);
    if (mbedtls_base64_decode((unsigned char *)&(*out)[0], olen, &olen, (const unsigned char *)s.data(), s.size())) return false;
    out->resize(olen);
    return true;
}
static std::string unhex(const std::string &h)
{
    std::string o;
    for (size_t i = 0; i + 1 < h.size(); i += 2) o += (char)strtol(h.substr(i, 2).c_str(), nullptr, 16);
    return o;
}

static int ossl_dgst(std::vector<std::string> &a, const std::string &forced)
{
    std::string algo = forced.empty() ? "sha256" : forced, hmac_key, outf;
    bool raw = false, rev = false;
    std::vector<std::string> files;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string &x = a[i];
        if (x == "-hmac" && i + 1 < a.size()) hmac_key = a[++i];
        else if (x == "-out" && i + 1 < a.size()) outf = a[++i];
        else if (x == "-binary") raw = true;
        else if (x == "-r") rev = true;
        else if (x == "-hex") {}
        else if (x[0] == '-') {
            hash::Algo t;
            if (!hash::from_name(x.c_str() + 1, &t)) { eprintf("dgst: Unknown option or message digest: %s\n", x.c_str() + 1); return 1; }
            algo = x.substr(1);
        } else files.push_back(x);
    }
    hash::Algo al;
    if (!hash::from_name(algo.c_str(), &al)) { eprintf("dgst: Unknown message digest %s\n", algo.c_str()); return 1; }
    if (files.empty()) files.push_back("");
    std::string o;
    static const char *const pretty[] = {"MD5", "SHA1", "SHA2-224", "SHA2-256", "SHA2-384", "SHA2-512"};
    for (auto &f : files) {
        std::string d;
        if (!read_input(f, &d)) return 1;
        std::string dig = hmac_key.empty() ? hash::raw(al, d) : hash::hmac(al, hmac_key, d);
        if (raw) { o += dig; continue; }
        std::string label = (hmac_key.empty() ? "" : "HMAC-") + std::string(pretty[al]);
        std::string name = f.empty() ? "stdin" : f;
        if (rev) o += hash::hex(dig) + " *" + name + "\n";
        else o += label + "(" + name + ")= " + hash::hex(dig) + "\n";
    }
    return write_output(outf, o) ? 0 : 1;
}

static int ossl_enc(std::vector<std::string> &a, const std::string &forced)
{
    std::string cipher = forced, in, outf, pass, keyhex, ivhex, md = "sha256";
    bool dec = false, b64 = false, pbkdf2 = false, salt = true, printkey = false, nopad = false;
    int iter = 10000;
    bool have_pass = false;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string &x = a[i];
        if (x == "-d") dec = true;
        else if (x == "-e") dec = false;
        else if (x == "-a" || x == "-base64") b64 = true;
        else if (x == "-A") {}
        else if (x == "-in" && i + 1 < a.size()) in = a[++i];
        else if (x == "-out" && i + 1 < a.size()) outf = a[++i];
        else if (x == "-k" && i + 1 < a.size()) { pass = a[++i]; have_pass = true; }
        else if (x == "-pass" && i + 1 < a.size()) {
            std::string p = a[++i];
            if (!p.compare(0, 5, "pass:")) pass = p.substr(5);
            else if (!p.compare(0, 4, "env:")) pass = os::self()->getenv(p.substr(4).c_str());
            else if (!p.compare(0, 5, "file:")) { vfs::read_file(p.substr(5), &pass); pass = pass.substr(0, pass.find('\n')); }
            else { eprintf("Invalid password argument \"%s\"\n", p.c_str()); return 1; }
            have_pass = true;
        } else if (x == "-K" && i + 1 < a.size()) keyhex = a[++i];
        else if (x == "-iv" && i + 1 < a.size()) ivhex = a[++i];
        else if (x == "-pbkdf2") pbkdf2 = true;
        else if (x == "-iter" && i + 1 < a.size()) { iter = atoi(a[++i].c_str()); pbkdf2 = true; }
        else if (x == "-md" && i + 1 < a.size()) md = a[++i];
        else if (x == "-salt") salt = true;
        else if (x == "-nosalt") salt = false;
        else if (x == "-p" || x == "-P") printkey = true;
        else if (x == "-nopad") nopad = true;
        else if (x[0] == '-' && cipher.empty()) cipher = x.substr(1);
        else { eprintf("enc: Unknown option: %s\n", x.c_str()); return 1; }
    }
    if (cipher.empty()) { eprintf("enc: no cipher given (try -aes-256-cbc)\n"); return 1; }
    std::string cname = util::upper(cipher);
    const mbedtls_cipher_info_t *ci = mbedtls_cipher_info_from_string(cname.c_str());
    if (!ci) { eprintf("enc: Unknown cipher: %s\n", cipher.c_str()); return 1; }
    size_t klen = mbedtls_cipher_info_get_key_bitlen(ci) / 8, ivlen = mbedtls_cipher_info_get_iv_size(ci);
    std::string data;
    if (!read_input(in, &data)) return 1;
    if (dec && b64) {
        std::string raw;
        if (!b64dec(data, &raw)) { eprintf("error reading input file\n"); return 1; }
        data = raw;
    }
    std::string key, iv, saltv;
    if (!keyhex.empty()) {
        key = unhex(keyhex);
        key.resize(klen, 0);
        iv = unhex(ivhex);
        iv.resize(ivlen, 0);
    } else {
        if (!have_pass) {
            os::Termios t = os::tty_getattr(), q = t;
            q.echo = false;
            os::tty_setattr(q);
            eprintf("enter %s %s password:", util::lower(cname).c_str(), dec ? "decryption" : "encryption");
            os::Reader rd(os::tty());
            rd.getline(pass);
            eprintf("\n");
            if (!dec) {
                std::string again;
                eprintf("Verifying - enter %s encryption password:", util::lower(cname).c_str());
                rd.getline(again);
                eprintf("\n");
                if (again != pass) { os::tty_setattr(t); eprintf("Verify failure\nbad password read\n"); return 1; }
            }
            os::tty_setattr(t);
        }
        if (salt) {
            if (dec) {
                if (data.size() < 16 || data.compare(0, 8, "Salted__")) { eprintf("bad magic number\n"); return 1; }
                saltv = data.substr(8, 8);
                data = data.substr(16);
            } else {
                saltv.resize(8);
                port::random_bytes(&saltv[0], 8);
            }
        }
        hash::Algo mal;
        if (!hash::from_name(md.c_str(), &mal)) { eprintf("enc: unknown digest %s\n", md.c_str()); return 1; }
        mbedtls_md_type_t mt = mal == hash::MD5 ? MBEDTLS_MD_MD5 : mal == hash::SHA1 ? MBEDTLS_MD_SHA1 : mal == hash::SHA512 ? MBEDTLS_MD_SHA512 : MBEDTLS_MD_SHA256;
        if (pbkdf2) {
            std::string kiv(klen + ivlen, 0);
            if (mbedtls_pkcs5_pbkdf2_hmac_ext(mt, (const unsigned char *)pass.data(), pass.size(), (const unsigned char *)saltv.data(), saltv.size(), iter,
                                               (uint32_t)kiv.size(), (unsigned char *)&kiv[0])) {
                eprintf("enc: key derivation failed\n");
                return 1;
            }
            key = kiv.substr(0, klen);
            iv = kiv.substr(klen, ivlen);
        } else {
            // EVP_BytesToKey with one iteration (OpenSSL's legacy key derivation)
            eprintf("*** WARNING : deprecated key derivation used.\nUsing -iter or -pbkdf2 would be better.\n");
            std::string kiv, prev;
            while (kiv.size() < klen + ivlen) {
                hash::Ctx c(mal);
                c.update(prev);
                c.update(pass);
                c.update(saltv);
                prev = c.digest();
                kiv += prev;
            }
            key = kiv.substr(0, klen);
            iv = kiv.substr(klen, ivlen);
        }
    }
    if (printkey) {
        if (!saltv.empty()) eprintf("salt=%s\n", util::upper(hash::hex(saltv)).c_str());
        eprintf("key=%s\n", util::upper(hash::hex(key)).c_str());
        if (ivlen) eprintf("iv =%s\n", util::upper(hash::hex(iv)).c_str());
    }
    mbedtls_cipher_context_t ctx;
    mbedtls_cipher_init(&ctx);
    mbedtls_cipher_setup(&ctx, ci);
    mbedtls_cipher_setkey(&ctx, (const unsigned char *)key.data(), (int)klen * 8, dec ? MBEDTLS_DECRYPT : MBEDTLS_ENCRYPT);
    if (mbedtls_cipher_info_get_mode(ci) == MBEDTLS_MODE_CBC) mbedtls_cipher_set_padding_mode(&ctx, nopad ? MBEDTLS_PADDING_NONE : MBEDTLS_PADDING_PKCS7);
    std::string outd(data.size() + 32, 0);
    size_t olen = 0;
    int e = mbedtls_cipher_crypt(&ctx, ivlen ? (const unsigned char *)iv.data() : nullptr, ivlen, (const unsigned char *)data.data(), data.size(),
                                 (unsigned char *)&outd[0], &olen);
    mbedtls_cipher_free(&ctx);
    if (e) { eprintf(dec ? "bad decrypt (-0x%04x)\n" : "enc: encryption failed (-0x%04x)\n", -e); return 1; }
    outd.resize(olen);
    if (!dec) {
        if (salt && keyhex.empty()) outd = "Salted__" + saltv + outd;
        if (b64) outd = b64enc(outd, true);
    }
    return write_output(outf, outd) ? 0 : 1;
}

static int ossl_rand(std::vector<std::string> &a)
{
    bool hex = false, b64 = false;
    std::string outf;
    long n = -1;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-hex") hex = true;
        else if (a[i] == "-base64") b64 = true;
        else if (a[i] == "-out" && i + 1 < a.size()) outf = a[++i];
        else n = atol(a[i].c_str());
    }
    if (n < 0) { eprintf("Usage: rand [options] num\n"); return 1; }
    if (n > 1 << 20) n = 1 << 20;
    std::string d(n, 0);
    port::random_bytes(&d[0], n);
    if (hex) d = hash::hex(d) + "\n";
    else if (b64) d = b64enc(d, true);
    return write_output(outf, d) ? 0 : 1;
}

static int ossl_passwd(std::vector<std::string> &a)
{
    std::string salt, pw, alg = "6";
    bool stdin_pw = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-6" || a[i] == "-5") alg = a[i].substr(1);
        else if (a[i] == "-1" || a[i] == "-apr1" || a[i] == "-crypt" || a[i] == "-aixmd5") { eprintf("passwd: only -5 (SHA-256) and -6 (SHA-512) are supported here\n"); return 1; }
        else if (a[i] == "-salt" && i + 1 < a.size()) salt = a[++i];
        else if (a[i] == "-stdin") stdin_pw = true;
        else pw = a[i];
    }
    if (pw.empty() || stdin_pw) {
        os::Reader rd(0);
        if (!stdin_pw && os::isatty(0)) {
            os::Termios t = os::tty_getattr(), q = t;
            q.echo = false;
            os::tty_setattr(q);
            eprintf("Password: ");
            rd.getline(pw);
            os::tty_setattr(t);
            eprintf("\n");
        } else rd.getline(pw);
    }
    if (salt.empty()) salt = hash::random_salt(16);
    os::printf("%s\n", (alg == "6" ? hash::crypt_sha512(pw, "$6$" + salt) : hash::crypt_sha256(pw, "$5$" + salt)).c_str());
    return 0;
}

static int ossl_genrsa(std::vector<std::string> &a)
{
    std::string outf;
    int bits = 2048;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-out" && i + 1 < a.size()) outf = a[++i];
        else if (isdigit((unsigned char)a[i][0])) bits = atoi(a[i].c_str());
    }
    if (bits < 512 || bits > 4096) { eprintf("genrsa: key size %d out of range\n", bits); return 1; }
    eprintf("Generating RSA private key, %d bit long modulus (this takes a while on a microcontroller)\n", bits);
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA));
    int e = mbedtls_rsa_gen_key(mbedtls_pk_rsa(pk), rng_cb, nullptr, bits, 65537);
    if (e) { mbedtls_pk_free(&pk); eprintf("genrsa: key generation failed (-0x%04x)\n", -e); return 1; }
    eprintf("e is 65537 (0x010001)\n");
    std::string pem(16000, 0);
    e = mbedtls_pk_write_key_pem(&pk, (unsigned char *)&pem[0], pem.size());
    mbedtls_pk_free(&pk);
    if (e) { eprintf("genrsa: write failed\n"); return 1; }
    pem.resize(strlen(pem.c_str()));
    if (!outf.empty()) { vfs::write_file(outf, pem, false, 0600); vfs::chmod(outf, 0600); return 0; }
    out(pem);
    return 0;
}

static int ossl_rsa(std::vector<std::string> &a)
{
    std::string in, outf;
    bool pubout = false, text = false, noout = false, pubin = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-in" && i + 1 < a.size()) in = a[++i];
        else if (a[i] == "-out" && i + 1 < a.size()) outf = a[++i];
        else if (a[i] == "-pubout") pubout = true;
        else if (a[i] == "-pubin") pubin = true;
        else if (a[i] == "-text") text = true;
        else if (a[i] == "-noout") noout = true;
    }
    std::string d;
    if (!read_input(in, &d)) return 1;
    d.push_back('\0');
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    int e = pubin ? mbedtls_pk_parse_public_key(&pk, (const unsigned char *)d.data(), d.size())
                  : mbedtls_pk_parse_key(&pk, (const unsigned char *)d.data(), d.size(), nullptr, 0, rng_cb, nullptr);
    if (e) { mbedtls_pk_free(&pk); eprintf("Could not read %s key from %s\n", pubin ? "public" : "private", in.empty() ? "stdin" : in.c_str()); return 1; }
    std::string o;
    if (text && mbedtls_pk_get_type(&pk) == MBEDTLS_PK_RSA) {
        mbedtls_rsa_context *rsa = mbedtls_pk_rsa(pk);
        mbedtls_mpi N, E;
        mbedtls_mpi_init(&N);
        mbedtls_mpi_init(&E);
        mbedtls_rsa_export(rsa, &N, nullptr, nullptr, nullptr, &E);
        char buf[2048];
        size_t olen;
        o += os::format("%s-Key: (%d bit, 2 primes)\nModulus:\n", pubin ? "Public" : "Private", (int)mbedtls_pk_get_bitlen(&pk));
        mbedtls_mpi_write_string(&N, 16, buf, sizeof buf, &olen);
        std::string hx = util::lower(buf);
        if (hx.size() % 2) hx = "0" + hx;
        if (hx[0] >= '8') hx = "00" + hx;
        for (size_t i = 0; i < hx.size(); i += 30) {
            std::string l = "    ";
            for (size_t k = i; k < i + 30 && k < hx.size(); k += 2) l += hx.substr(k, 2) + (k + 2 < hx.size() ? ":" : "");
            o += l + "\n";
        }
        mbedtls_mpi_write_string(&E, 10, buf, sizeof buf, &olen);
        o += std::string("Exponent: ") + buf + " (0x" + os::format("%lx", strtol(buf, nullptr, 10)) + ")\n";
        mbedtls_mpi_free(&N);
        mbedtls_mpi_free(&E);
    }
    if (!noout) {
        std::string pem(16000, 0);
        e = (pubout || pubin) ? mbedtls_pk_write_pubkey_pem(&pk, (unsigned char *)&pem[0], pem.size()) : mbedtls_pk_write_key_pem(&pk, (unsigned char *)&pem[0], pem.size());
        pem.resize(strlen(pem.c_str()));
        if (!e) {
            if (pubout) eprintf("writing RSA key\n");
            o += pem;
        }
    }
    mbedtls_pk_free(&pk);
    return write_output(outf, o) ? 0 : 1;
}

static int ossl_x509(std::vector<std::string> &a)
{
    std::string in;
    bool text = false, noout = false, subject = false, issuer = false, dates = false, fp = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-in" && i + 1 < a.size()) in = a[++i];
        else if (a[i] == "-text") text = true;
        else if (a[i] == "-noout") noout = true;
        else if (a[i] == "-subject") subject = true;
        else if (a[i] == "-issuer") issuer = true;
        else if (a[i] == "-dates") dates = true;
        else if (a[i] == "-fingerprint") fp = true;
    }
    std::string d;
    if (!read_input(in, &d)) return 1;
    d.push_back('\0');
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    if (mbedtls_x509_crt_parse(&crt, (const unsigned char *)d.data(), d.size()) < 0) {
        mbedtls_x509_crt_free(&crt);
        eprintf("Could not read certificate from %s\nUnable to load certificate\n", in.empty() ? "<stdin>" : in.c_str());
        return 1;
    }
    char buf[4096];
    if (subject) { mbedtls_x509_dn_gets(buf, sizeof buf, &crt.subject); os::printf("subject=%s\n", buf); }
    if (issuer) { mbedtls_x509_dn_gets(buf, sizeof buf, &crt.issuer); os::printf("issuer=%s\n", buf); }
    if (dates) {
        auto t = [](const mbedtls_x509_time &x) { return os::format("%04d-%02d-%02d %02d:%02d:%02d GMT", x.year, x.mon, x.day, x.hour, x.min, x.sec); };
        os::printf("notBefore=%s\nnotAfter=%s\n", t(crt.valid_from).c_str(), t(crt.valid_to).c_str());
    }
    if (fp) {
        std::string der((const char *)crt.raw.p, crt.raw.len);
        std::string h = util::upper(hash::hex(hash::raw(hash::SHA1, der)));
        std::string o;
        for (size_t i = 0; i < h.size(); i += 2) o += h.substr(i, 2) + (i + 2 < h.size() ? ":" : "");
        os::printf("SHA1 Fingerprint=%s\n", o.c_str());
    }
    if (text) {
#if !defined(MBEDTLS_X509_REMOVE_INFO)
        mbedtls_x509_crt_info(buf, sizeof buf, "    ", &crt);
        os::printf("Certificate:\n%s", buf);
#endif
    }
    if (!noout) {
        std::string der((const char *)crt.raw.p, crt.raw.len);
        out("-----BEGIN CERTIFICATE-----\n" + b64enc(der, true) + "-----END CERTIFICATE-----\n");
    }
    mbedtls_x509_crt_free(&crt);
    return 0;
}

int openssl_s_client(std::vector<std::string> &a);   // net.cpp

DCMD(openssl, 24, "OpenSSL-compatible command line cryptographic toolkit (mbedTLS)")
{
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.empty()) {
        os::printf("Usage: openssl command [options]\nCommands: dgst enc rand passwd base64 genrsa rsa x509 s_client version list\n"
                   "Shortcuts: md5 sha1 sha256 sha512 aes-128-cbc aes-256-cbc aes-256-ctr ...\n");
        return 0;
    }
    std::string c = a[0];
    if (c == "version") { os::printf("OpenSSL-compatible command line (dark116), crypto by Mbed TLS 3.6.5\n"); return 0; }
    if (c == "dgst") return ossl_dgst(a, "");
    hash::Algo al;
    if (hash::from_name(c.c_str(), &al)) return ossl_dgst(a, c);
    if (c == "enc") return ossl_enc(a, "");
    if (c == "base64") { a.push_back("-a"); return ossl_enc(a, "") ; }
    if (mbedtls_cipher_info_from_string(util::upper(c).c_str())) return ossl_enc(a, c);
    if (c == "rand") return ossl_rand(a);
    if (c == "passwd") return ossl_passwd(a);
    if (c == "genrsa") return ossl_genrsa(a);
    if (c == "rsa" || c == "pkey") return ossl_rsa(a);
    if (c == "x509") return ossl_x509(a);
    if (c == "s_client") return openssl_s_client(a);
    if (c == "list") {
        if (a.size() > 1 && a[1] == "-digest-algorithms") { os::printf("MD5\nSHA1\nSHA2-224\nSHA2-256\nSHA2-384\nSHA2-512\n"); return 0; }
        const int *types = mbedtls_cipher_list();
        for (; types && *types; types++) {
            const mbedtls_cipher_info_t *ci = mbedtls_cipher_info_from_type((mbedtls_cipher_type_t)*types);
            if (ci) os::printf("%s\n", util::lower(mbedtls_cipher_info_get_name(ci)).c_str());
        }
        return 0;
    }
    eprintf("Invalid command '%s'; type \"openssl\" for a list.\n", c.c_str());
    return 1;
}
