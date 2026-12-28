#pragma once
// Disposable QNN contexts in the private SR worker directory. No frames.
// Each slot is independent. Never wait for another worker or require a
// writable cache to run. An interrupted write becomes a normal cache miss.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>

class KnotCache {
    std::string prefix, key;
    // Detect partial or corrupt files. The enclosing app directory and
    // per-UID file checks define the trust boundary, not this checksum.
    static uint64_t checksum(const void *data, size_t n) {
        auto bytes = static_cast<const uint8_t*>(data);
        uint64_t sum = 14695981039346656037ull;
        for (size_t i=0; i<n; ++i) sum = (sum ^ bytes[i])*1099511628211ull;
        return sum;
    }
    static bool transfer(int fd, void *data, size_t n, bool save) {
        auto p = static_cast<uint8_t*>(data);
        while (n) {
            ssize_t r = save ? write(fd, p, n) : read(fd, p, n);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return false;
            p += r;
            n -= r;
        }
        return true;
    }
    struct File {
        int fd;
        ~File() { if (fd >= 0) close(fd); }
    };
    static bool acquire(int fd, int lock, struct stat& st) {
        return fd >= 0 && !flock(fd, lock | LOCK_NB) && !fstat(fd, &st) &&
               S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
               st.st_nlink == 1 && !(st.st_mode & 077);
    }
    // Scan at most eight short labels. A hash collision between two common
    // resolutions must not force both to recompile while slots are empty.
    bool access(std::vector<uint8_t>& payload, bool save) const {
        if (key.empty()) return false;
        constexpr int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
        std::string free_slot, oldest, match;
        struct timespec age{};
        uint64_t sum;
        const off_t header = key.size() + sizeof sum;
        std::string label(key.size(), '\0');
        for (int i = 0; i < 8; ++i) {
            std::string path = prefix + std::to_string(i) + ".bin";
            File file{open(path.c_str(), O_RDONLY | flags)};
            if (file.fd < 0 && errno == ENOENT) {
                if (free_slot.empty()) free_slot = path;
                continue;
            }
            struct stat st{};
            if (!acquire(file.fd, LOCK_SH, st)) {
                if (save) return false;
                continue;
            }
            if (st.st_size > header && st.st_size <= header + limit &&
                transfer(file.fd, label.data(), label.size(), false) && label == key) {
                if (save) { match = path; break; }
                payload.resize(st.st_size - header);
                return transfer(file.fd, &sum, sizeof sum, false) &&
                       transfer(file.fd, payload.data(), payload.size(), false) &&
                       sum == checksum(payload.data(), payload.size());
            }
            const auto stamp = st.st_mtim;
            if (oldest.empty() || stamp.tv_sec < age.tv_sec ||
                (stamp.tv_sec == age.tv_sec && stamp.tv_nsec < age.tv_nsec)) {
                oldest = path;
                age = stamp;
            }
        }
        if (!save) return false;
        // A concurrent writer may have changed the victim. Reopen and check
        // ownership under the exclusive lock before touching any bytes.
        const auto& path = !match.empty() ? match : !free_slot.empty() ? free_slot : oldest;
        File file{open(path.c_str(), O_WRONLY | O_CREAT | flags, 0600)};
        struct stat st{};
        if (!acquire(file.fd, LOCK_EX, st) || ftruncate(file.fd, 0)) return false;
        sum = checksum(payload.data(), payload.size());
        label = key;
        return transfer(file.fd, label.data(), label.size(), true) &&
               transfer(file.fd, &sum, sizeof sum, true) &&
               transfer(file.fd, payload.data(), payload.size(), true);
    }

public:
    static constexpr off_t limit = 2*1024*1024;
    // The Android worker is a packaged executable. Replacement changes
    // its inode or timestamps, including when only the learned table changed.
    void select(const std::string& dir, const char *backend, uint32_t w, uint32_t h,
                uint32_t ow, uint32_t oh, int pct) {
        key.clear();
        struct stat st{};
        if (!backend || !*backend || stat("/proc/self/exe", &st)) return;
        using std::to_string;
        key = "knots-v1 " + to_string(w) + " " + to_string(h) + " " + to_string(ow) +
              " " + to_string(oh) + " " + to_string(pct) + " " + to_string(st.st_dev) +
              " " + to_string(st.st_ino) + " " + to_string(st.st_size) +
              " " + to_string(st.st_ctim.tv_sec) + " " + to_string(st.st_ctim.tv_nsec) +
              " " + backend + "\n";
        prefix = dir + "/knots-";
    }
    bool enabled() const { return !key.empty(); }
    bool read_binary(std::vector<uint8_t>& data) const {
        if (access(data, false)) return true;
        data.clear();
        return false;
    }
    bool write_binary(std::vector<uint8_t>& data) const {
        return !data.empty() && data.size() <= size_t(limit) && access(data, true);
    }
};
