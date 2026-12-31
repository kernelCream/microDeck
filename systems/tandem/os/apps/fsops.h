// Copying, moving and deleting whole folders, as a process of its own that can be watched and stopped.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct FileJob {
    enum Kind { COPY, MOVE, DELETE } kind = COPY;
    std::vector<std::string> from;
    std::string to;                    // a folder
    std::atomic<uint64_t> bytes{0}, total{0};
    std::atomic<int> files{0};
    std::atomic<bool> done{false};
    int pid = 0;
    std::string error() { std::lock_guard<std::mutex> lk(mx); return err; }
    std::string current() { std::lock_guard<std::mutex> lk(mx); return now; }
private:
    std::mutex mx;
    std::string err, now;
    friend std::shared_ptr<FileJob> file_job(FileJob::Kind, std::vector<std::string>, std::string);
    bool one(const std::string &a, const std::string &b);
    bool remove(const std::string &p);
    void count(const std::string &p);
    bool fail(const std::string &p, int e);
};
std::shared_ptr<FileJob> file_job(FileJob::Kind k, std::vector<std::string> from, std::string to = "");
std::string free_name(const std::string &dir, const std::string &name);   // "notes 2.txt" when notes.txt is taken
