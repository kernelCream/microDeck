// The card in Core 1 as files: open, read, list... each a request over the link (core1.h). The device's /sd is made of
// these (cyd/main/card_vfs.cpp); the PC tests run them over a damaged wire. Paths start at the card's root. All return
// -errno when something is wrong.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace card {
enum { RD = 1, WR = 2, CREAT = 4, TRUNC = 8, EXCL = 16, APPEND = 32 };
struct Stat { uint32_t size = 0, mtime = 0; bool dir = false; };
struct Entry { std::string name; Stat st; };

int open(const std::string &path, int flags);      // a small number, 0 and up
long read(int fd, void *buf, size_t n);
long write(int fd, const void *buf, size_t n);
long seek(int fd, long off, int whence);
int fstat(int fd, Stat *st);
int ftruncate(int fd, uint32_t size);
int sync(int fd);
int close(int fd);

int stat(const std::string &path, Stat *st);
int list(const std::string &dir, std::vector<Entry> *v);
int mkdir(const std::string &path);
int unlink(const std::string &path);
int rmdir(const std::string &path);
int rename(const std::string &from, const std::string &to);
int utime(const std::string &path, uint32_t t);
int truncate(const std::string &path, uint32_t size);
}
