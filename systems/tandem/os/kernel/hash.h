// Message digests (mbedTLS on both the device, where SHA is hardware accelerated, and the PC build).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>

namespace hash {

enum Algo { MD5, SHA1, SHA224, SHA256, SHA384, SHA512 };

struct Ctx {
    void *md = nullptr;
    Algo algo;
    explicit Ctx(Algo a);
    ~Ctx();
    void update(const void *d, size_t n);
    void update(const std::string &s) { update(s.data(), s.size()); }
    std::string digest();   // raw bytes; the context is finished afterwards
};

size_t size(Algo a);
const char *name(Algo a);
bool from_name(const char *n, Algo *a);   // "sha256", "SHA-256", "md5"
std::string raw(Algo a, const std::string &data);
std::string hex(const std::string &raw);
std::string hmac(Algo a, const std::string &key, const std::string &data);

// glibc-compatible SHA-512 crypt ("$6$salt$..."), as used by /etc/shadow.
std::string crypt_sha512(const std::string &key, const std::string &setting);
// Verify a password against any /etc/shadow hash this system understands ($6$, $5$).
bool crypt_check(const std::string &key, const std::string &hashed);
std::string crypt_sha256(const std::string &key, const std::string &setting);
std::string random_salt(int n = 16);

}  // namespace hash
