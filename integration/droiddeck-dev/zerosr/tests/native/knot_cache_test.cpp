// Run twice in an empty temporary directory. The second executable must
// reject the first one's bytes even with identical geometry and runtime.
#include "../../npu_sr/knot_cache.h"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char **argv) {
    assert(argc == 3);
    const std::string dir = argv[1];
    KnotCache cache;
    std::vector<uint8_t> data(80, 7), result;
    auto select = [&] { cache.select(dir, "a", 960, 540, 1920, 1080, 0); };
    assert(!cache.enabled() && !cache.write_binary(data));
    select();
    if (std::string(argv[2]) == "replacement") {
        assert(!cache.read_binary(result));
        return 0;
    }
    assert(cache.enabled() && !cache.read_binary(result));
    assert(cache.write_binary(data) && cache.read_binary(result) && result == data);
    const auto slot = fs::directory_iterator(dir)->path();
    assert(fs::is_regular_file(slot));
    assert((fs::status(slot).permissions() & fs::perms::all) ==
           (fs::perms::owner_read | fs::perms::owner_write));
    auto miss = [&] { assert(!cache.read_binary(result) && result.empty()); };
    cache.select(dir, "b", 960, 540, 1920, 1080, 0); miss();
    cache.select(dir, "a", 961, 540, 1920, 1080, 0); miss();
    cache.select(dir, "a", 960, 541, 1920, 1080, 0); miss();
    cache.select(dir, "a", 960, 540, 1919, 1080, 0); miss();
    cache.select(dir, "a", 960, 540, 1920, 1079, 0); miss();
    cache.select(dir, "a", 960, 540, 1920, 1080, 1); miss();
    select();
    assert(cache.read_binary(result) && result == data);
    int fd = open(slot.c_str(), O_RDWR);
    assert(fd >= 0 && !flock(fd, LOCK_EX));
    miss();
    assert(!cache.write_binary(data));
    assert(pwrite(fd, "X", 1, fs::file_size(slot)-1) == 1 && !close(fd));
    miss();
    assert(cache.write_binary(data));
    fs::resize_file(slot, fs::file_size(slot)-1);
    miss();
    fs::resize_file(slot, 3*KnotCache::limit);
    miss();
    fs::resize_file(slot, 20);
    miss();
    fs::permissions(slot, fs::perms::others_read, fs::perm_options::add);
    assert(!cache.write_binary(data));
    fs::rename(slot, dir+"/other");
    fs::create_symlink("other", slot);
    assert(!cache.write_binary(data));
    miss();
    fs::remove(slot);
    fs::remove(dir+"/other");
    // The four paced sizes, at two sharpening levels, all fit together.
    auto preset = [&](int i) {
        const int w[] = {960,1280,1365,1440}, h[] = {540,720,767,810};
        cache.select(dir, "a", w[i%4], h[i%4], 1920, 1080, i/4*10);
    };
    for (int i=0; i<8; ++i) {
        preset(i);
        data[0] = i;
        assert(cache.write_binary(data));
    }
    preset(4);
    data[0] = 14;
    assert(cache.write_binary(data));
    for (int i=0; i<8; ++i) {
        preset(i);
        assert(cache.read_binary(result) && result[0] == (i==4 ? 14 : i));
    }
    // Make the oldest file unambiguous even on coarse filesystems.
    fs::last_write_time(dir+"/knots-3.bin", fs::file_time_type::clock::now() - std::chrono::hours(1));
    cache.select(dir, "a", 1152, 648, 1920, 1080, 0);
    assert(cache.write_binary(data));
    for (int i=0; i<8; ++i) {
        preset(i);
        assert(cache.read_binary(result) == (i != 3));
    }
    for (int i=0; i<=100; ++i) {
        cache.select(dir, "a", 960, 540, 1920, 1080, i);
        data[0] = i;
        assert(cache.write_binary(data));
    }
    assert(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) <= 8);
    for (int i=0; i<=100; ++i) {
        cache.select(dir, "a", 960, 540, 1920, 1080, i);
        if (cache.read_binary(result)) assert(result[0] == i);
    }
    select();
    assert(cache.write_binary(data));
    data.resize(KnotCache::limit+1);
    assert(!cache.write_binary(data));
}
