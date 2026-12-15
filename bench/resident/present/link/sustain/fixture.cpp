// Portable reference bytes for ZeroSR's motion_pair.h. This generates
// known motion for checking a producer. It does not estimate a field.
#include "motion_pair.h"
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

namespace {
using namespace motion_pair;
struct Path { const char* name; int pan; unsigned flags; };
constexpr Path paths[] = {{"scroll",12,local},{"split",8,local},{"uneven",23,local},
                          {"still",0,0},{"cut",0,reset}};

unsigned pixel(int x, int y, unsigned key) {
    unsigned value = unsigned(x) * 0xa2475f7bu + unsigned(y) * 0xaccb77a1u + key;
    value = (value ^ (value >> 16)) * 0xacd509a1u;
    return (value ^ (value >> 13)) | 0xff000000u;
}

std::vector<unsigned char> frame(Path path, bool second) {
    std::vector<unsigned char> bytes(width*height*4);
    const unsigned key = second && path.flags==reset ? 0x314d535au : 57133;
    const int dx = second ? path.pan : 0;
    for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
        const unsigned value = pixel((x-dx+96)/7,y/6,key);
        std::memcpy(bytes.data()+4*(width*y+x), &value, 4);
    }
    return bytes;
}

int emit(const void* data, size_t n) {
    return std::fwrite(data,1,n,stdout)==n && !std::fflush(stdout) ? 0 : 3;
}

int run(Path path, std::string_view part) {
    auto a=frame(path,false), b=frame(path,true);
    if (part=="a") return emit(a.data(),a.size());
    if (part=="b") return emit(b.data(),b.size());
    Record expected{};
    expected.index=1;
    expected.flags=path.flags;
    expected.first=checksum(a.data());
    expected.second=checksum(b.data());
    for (auto& row:expected.grid) for (auto& entry:row)
        entry.dx=static_cast<int16_t>(-16*path.pan);
    if (part=="record") return emit(&expected,sizeof expected);
    if (part!="check") return 2;
    Record got{};
    if (std::fread(&got,1,sizeof got,stdin)!=sizeof got ||
        std::fgetc(stdin)!=EOF || std::ferror(stdin)) {
        std::fprintf(stderr,"expected exactly one 7392-byte record\n");
        return 4;
    }
    if (!got.matches(1,expected.first,expected.second) || got.flags!=expected.flags) {
        std::fprintf(stderr,"wrong endpoints, header or reset decision\n");
        return 5;
    }
    for (int y=0; y<rows; ++y) for (int x=0; x<columns; ++x) {
        if (std::memcmp(&got.grid[y][x],&expected.grid[y][x],sizeof(Sample))) {
            std::fprintf(stderr,"unexpected vector or uncleared field at %d,%d\n",x,y);
            return 6;
        }
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    static_assert(sizeof(unsigned)==4 && sizeof(motion_pair::Record)==7392);
    const unsigned word=1;
    if (*reinterpret_cast<const unsigned char*>(&word)!=1) return 1;
    if (argc==3) for (auto p:paths) if (p.name==std::string_view(argv[1]))
        return run(p,argv[2]);
    std::fprintf(stderr,"fixture {scroll|split|uneven|still|cut} {a|b|record|check}\n");
    return 2;
}
