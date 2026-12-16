// One private descriptor, inherited at launch. No listener or named socket.
// Native, single-machine records. A connection handles one pair at a time.
#pragma once
#include "../../adaptive/schedule.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <type_traits>
#include <unistd.h>

namespace zr::link {
constexpr uint32_t version=0x5a520001;
constexpr int buffers=9,capacity=5,stamps=11;

struct Hello {
    uint32_t magic=version;
    int32_t width,height,pitch,workers,corner,flags;
};
struct Ready {
    uint32_t magic=version;
    int32_t width,height,pitch;
    uint64_t ids[buffers];
    int32_t sizes[buffers];
    uint32_t reserved;
};
struct Request {
    uint32_t magic=version,serial;
    int32_t sequence,mode,n,order[capacity]; // n==0 closes after drain
};
// Only an explicitly negotiated connection uses this extension.
// Original peers keep exchanging exactly 40-byte requests.
struct TimedRequest {
    Request batch{};
    uint32_t schedule{};
};
static_assert(sizeof(TimedRequest)==44 && std::is_standard_layout_v<TimedRequest>);
// Duration is between the two real source samples. Display time,
// completion time and interpolation phase cannot supply this value.
struct ClockedRequest {
    TimedRequest timed{};
    uint32_t elapsed_ns{};
};
static_assert(sizeof(ClockedRequest)==48 && std::is_standard_layout_v<ClockedRequest>);
struct Reply {
    uint32_t magic=version,serial;
    int32_t rc,marks[stamps];
    uint64_t work_ns;
};
static_assert(sizeof(Hello)==28 && sizeof(Ready)==128 && sizeof(Request)==40 && sizeof(Reply)==64);
inline uint64_t mono(){
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;
}
inline bool valid(const Request& r,uint32_t serial){
    if(r.magic!=version || r.serial!=serial || !serial)return false;
    if(!r.n)return !r.sequence && !r.mode;
    if(r.n<3 || r.n>capacity || r.sequence<0 || r.sequence>0x7ffffffd || r.mode<10 || r.mode>latest_mode)
        return false;
    unsigned used=0;
    for(int k=0;k<r.n;k++){
        int s=r.order[k];
        if(s<0 || s>=buffers || (k<2)!=(s<3) || (used&(1u<<s)))return false;
        used|=1u<<s;
    }
    return true;
}
inline bool valid(const TimedRequest& t,uint32_t serial){
    const auto& r=t.batch;
    if(!valid(r,serial))return false;
    if(!r.n)return !t.schedule;
    return r.mode>=52 && t.schedule && Schedule::valid(t.schedule,r.n-2);
}
inline bool valid(const ClockedRequest& c,uint32_t serial){
    const auto& r=c.timed.batch;
    if(!valid(c.timed,serial))return false;
    return r.n ? (r.mode>=Schedule::clock_mode && c.elapsed_ns) : !c.elapsed_ns;
}
struct Channel {
    int fd=-1;
    explicit Channel(int f=-1):fd(f){}
    Channel(const Channel&)=delete;
    Channel& operator=(const Channel&)=delete;
    ~Channel(){close();}
    void close(){
        if(fd>=0)::close(fd);
        fd=-1;
    }
    // After the handshake the trusted host can stop publishing for an
    // arbitrary time. Keep replies bounded. EOF still ends the session.
    void allow_idle(){
        timeval t{};
        if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t)))
            throw std::runtime_error("owner idle timeout");
    }
    void limit(int seconds){
        timeval t{seconds,0};
        if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t)) ||
           setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t)))
            throw std::runtime_error("socket timeout");
    }
    template<class T> bool send(const T& m) const noexcept{
        static_assert(std::is_trivially_copyable_v<T>);
        ssize_t n;
        do n=::send(fd,&m,sizeof(m),MSG_NOSIGNAL);while(n<0 && errno==EINTR);
        return n==ssize_t(sizeof(m));
    }
    template<class T> bool receive(T& m) const noexcept{
        static_assert(std::is_trivially_copyable_v<T>);
        iovec one{&m,sizeof(m)};
        msghdr header{};
        header.msg_iov=&one;
        header.msg_iovlen=1;
        ssize_t n;
        do n=recvmsg(fd,&header,0);while(n<0 && errno==EINTR);
        if(n!=ssize_t(sizeof(T)) || (header.msg_flags&(MSG_TRUNC|MSG_CTRUNC)))return false;
        if constexpr(std::is_same_v<T,ClockedRequest>)return m.timed.batch.magic==version;
        else if constexpr(std::is_same_v<T,TimedRequest>)return m.batch.magic==version;
        else return m.magic==version;
    }
    // A negotiated pair can send one irrevocable early release. The
    // second reply still gates every other output and the input planes.
    // A bad or missing tail cannot take that first release back.
    bool completion(uint32_t serial,bool split,uint64_t start,Reply& out,
                    void (*first)(void*),void* ctx) const noexcept{
        if(!serial || !receive(out) || out.rc)return false;
        if(split){
            uint64_t elapsed=out.work_ns;
            if(out.serial!=~serial || elapsed>mono()-start)return false;
            if(first)first(ctx);
            if(!receive(out) || out.rc || out.work_ns<elapsed)return false;
        }
        return out.serial==serial;
    }
};
} // namespace zr::link
