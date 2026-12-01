#include "hash.h"
#include "port.h"
#include "mbedtls/md.h"
#include <string.h>
#include <stdlib.h>

namespace hash {

static mbedtls_md_type_t md_type(Algo a)
{
    switch (a) {
        case MD5: return MBEDTLS_MD_MD5;
        case SHA1: return MBEDTLS_MD_SHA1;
        case SHA224: return MBEDTLS_MD_SHA224;
        case SHA256: return MBEDTLS_MD_SHA256;
        case SHA384: return MBEDTLS_MD_SHA384;
        default: return MBEDTLS_MD_SHA512;
    }
}

size_t size(Algo a)
{
    static const size_t s[] = {16, 20, 28, 32, 48, 64};
    return s[a];
}

const char *name(Algo a)
{
    static const char *const n[] = {"MD5", "SHA1", "SHA224", "SHA256", "SHA384", "SHA512"};
    return n[a];
}

bool from_name(const char *n, Algo *a)
{
    std::string s;
    for (const char *p = n; *p; p++)
        if (*p != '-' && *p != '_') s += (char)tolower((unsigned char)*p);
    static const char *const names[] = {"md5", "sha1", "sha224", "sha256", "sha384", "sha512"};
    for (int i = 0; i < 6; i++)
        if (s == names[i]) { *a = (Algo)i; return true; }
    return false;
}

Ctx::Ctx(Algo a) : algo(a)
{
    auto *c = new mbedtls_md_context_t;
    mbedtls_md_init(c);
    mbedtls_md_setup(c, mbedtls_md_info_from_type(md_type(a)), 0);
    mbedtls_md_starts(c);
    md = c;
}
Ctx::~Ctx()
{
    auto *c = (mbedtls_md_context_t *)md;
    mbedtls_md_free(c);
    delete c;
}
void Ctx::update(const void *d, size_t n) { mbedtls_md_update((mbedtls_md_context_t *)md, (const unsigned char *)d, n); }
std::string Ctx::digest()
{
    unsigned char out[64];
    mbedtls_md_finish((mbedtls_md_context_t *)md, out);
    return std::string((char *)out, size(algo));
}

std::string raw(Algo a, const std::string &data)
{
    Ctx c(a);
    c.update(data);
    return c.digest();
}

std::string hex(const std::string &r)
{
    static const char *h = "0123456789abcdef";
    std::string s;
    for (unsigned char c : r) { s += h[c >> 4]; s += h[c & 15]; }
    return s;
}

std::string hmac(Algo a, const std::string &key, const std::string &data)
{
    unsigned char out[64];
    mbedtls_md_hmac(mbedtls_md_info_from_type(md_type(a)), (const unsigned char *)key.data(), key.size(),
                    (const unsigned char *)data.data(), data.size(), out);
    return std::string((char *)out, size(a));
}

// ---------------------------------------------------------------- SHA-crypt (Ulrich Drepper's spec)
static const char B64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static void b64_24(std::string &o, unsigned b2, unsigned b1, unsigned b0, int n)
{
    unsigned w = (b2 << 16) | (b1 << 8) | b0;
    while (n-- > 0) { o += B64[w & 0x3f]; w >>= 6; }
}

static std::string sha_crypt(const std::string &key, const std::string &setting, bool is512)
{
    Algo al = is512 ? SHA512 : SHA256;
    const size_t HL = is512 ? 64 : 32;
    const char *prefix = is512 ? "$6$" : "$5$";
    std::string s = setting;
    if (s.compare(0, 3, prefix) == 0) s = s.substr(3);
    unsigned long rounds = 5000;
    bool custom = false;
    if (s.compare(0, 7, "rounds=") == 0) {
        char *end;
        unsigned long r = strtoul(s.c_str() + 7, &end, 10);
        if (*end == '$') {
            s = end + 1;
            rounds = r < 1000 ? 1000 : r > 999999999 ? 999999999 : r;
            custom = true;
        }
    }
    size_t d = s.find('$');
    std::string salt = s.substr(0, d == std::string::npos ? s.size() : d);
    if (salt.size() > 16) salt.resize(16);

    std::string B = raw(al, key + salt + key);
    Ctx a(al);
    a.update(key);
    a.update(salt);
    size_t cnt;
    for (cnt = key.size(); cnt > HL; cnt -= HL) a.update(B.data(), HL);
    a.update(B.data(), cnt);
    for (cnt = key.size(); cnt > 0; cnt >>= 1) {
        if (cnt & 1) a.update(B.data(), HL);
        else a.update(key);
    }
    std::string A = a.digest();

    Ctx dp(al);
    for (size_t i = 0; i < key.size(); i++) dp.update(key);
    std::string DP = dp.digest();
    std::string P;
    for (cnt = key.size(); cnt >= HL; cnt -= HL) P += DP;
    P += DP.substr(0, cnt);

    Ctx ds(al);
    for (size_t i = 0; i < 16u + (unsigned char)A[0]; i++) ds.update(salt);
    std::string DS = ds.digest();
    std::string S;
    for (cnt = salt.size(); cnt >= HL; cnt -= HL) S += DS;
    S += DS.substr(0, cnt);

    for (unsigned long i = 0; i < rounds; i++) {
        Ctx c(al);
        if (i & 1) c.update(P);
        else c.update(A);
        if (i % 3) c.update(S);
        if (i % 7) c.update(P);
        if (i & 1) c.update(A);
        else c.update(P);
        A = c.digest();
    }

    std::string o = prefix;
    if (custom) o += "rounds=" + std::to_string(rounds) + "$";
    o += salt + "$";
    const unsigned char *h = (const unsigned char *)A.data();
    if (is512) {
        static const int idx[21][3] = {{0, 21, 42}, {22, 43, 1}, {44, 2, 23}, {3, 24, 45}, {25, 46, 4}, {47, 5, 26}, {6, 27, 48},
                                       {28, 49, 7}, {50, 8, 29}, {9, 30, 51}, {31, 52, 10}, {53, 11, 32}, {12, 33, 54}, {34, 55, 13},
                                       {56, 14, 35}, {15, 36, 57}, {37, 58, 16}, {59, 17, 38}, {18, 39, 60}, {40, 61, 19}, {62, 20, 41}};
        for (auto &t : idx) b64_24(o, h[t[0]], h[t[1]], h[t[2]], 4);
        b64_24(o, 0, 0, h[63], 2);
    } else {
        static const int idx[10][3] = {{0, 10, 20}, {21, 1, 11}, {12, 22, 2}, {3, 13, 23}, {24, 4, 14},
                                       {15, 25, 5}, {6, 16, 26}, {27, 7, 17}, {18, 28, 8}, {9, 19, 29}};
        for (auto &t : idx) b64_24(o, h[t[0]], h[t[1]], h[t[2]], 4);
        b64_24(o, 0, h[31], h[30], 3);
    }
    return o;
}

std::string crypt_sha512(const std::string &key, const std::string &setting) { return sha_crypt(key, setting, true); }
std::string crypt_sha256(const std::string &key, const std::string &setting) { return sha_crypt(key, setting, false); }

bool crypt_check(const std::string &key, const std::string &hashed)
{
    std::string h;
    if (!hashed.compare(0, 3, "$6$")) h = crypt_sha512(key, hashed);
    else if (!hashed.compare(0, 3, "$5$")) h = crypt_sha256(key, hashed);
    else return false;
    // constant-time compare
    if (h.size() != hashed.size()) return false;
    unsigned char d = 0;
    for (size_t i = 0; i < h.size(); i++) d |= (unsigned char)(h[i] ^ hashed[i]);
    return d == 0;
}

std::string random_salt(int n)
{
    std::string s;
    unsigned char b[32];
    port::random_bytes(b, sizeof b);
    for (int i = 0; i < n && i < 32; i++) s += B64[b[i] & 63];
    return s;
}

}  // namespace hash
