// One slot of shared memory in which the 720p worker leaves the ZeroSR
// motion record of a real pair before it draws. The worker is the only
// writer. The host reads and never waits. README.md, "A slot the host
// can read", has the rules and what is proven where.
#pragma once
#include "../../../../../ideas/neural_upscale/motion_pair.h"
#include <cstdint>
#include <cstring>

namespace zr::adaptive::stack {
namespace mp=motion_pair;
inline constexpr uint32_t slot_magic=0x3150535a; // "ZSP1"
// Mode 60 refuses some pairs. Every later mode exports all of them.
inline constexpr int first_mode=61;

struct Head {
    // The first 32 bytes are the only ones written after the record
    // has been cleaned to memory.
    uint32_t magic;
    uint32_t sequence; // 0 nothing yet, odd being written, even complete
    uint32_t ready;    // worker ticks from the start of the call to here
    uint32_t spent;    // of those, the ticks this slot cost
    uint32_t unused[4];
    // Written and cleaned together with the record.
    uint32_t size;       // sizeof(Publication)
    uint32_t tag;        // the host's word from the call that armed the slot
    uint32_t generation; // pairs with slot 0 since then: a new source sequence
    uint32_t slot;       // pair number inside that sequence
    uint32_t first,second; // the worker's plane numbers of the older and newer real
    uint32_t mode;
    uint32_t count;      // generated pictures asked for
    uint32_t reserved[16];
};
static_assert(sizeof(Head)==128 && offsetof(Head,size)==32);

struct alignas(128) Publication {
    Head head;
    mp::Record data; // index is slot+1, first and second are left zero
    unsigned char guard[32];
};
static_assert(sizeof(Publication)==59*128 && offsetof(Publication,data)==128);

enum class Seen { complete, absent, busy, torn, stale, foreign };
struct Expect {
    uint32_t tag,generation,slot;
    uint32_t first,second;       // plane numbers passed with the request
    uint32_t first_id,second_id; // the host's own names for the two reals
};
// One attempt. The caller first makes the slot's memory current for
// its own processor (on Android DMA_BUF_IOCTL_SYNC, start and read).
// Only `complete` fills `out`. The host's two names go into the record,
// so a consumer can keep using Record::matches.
inline Seen read(const void* shared,const Expect& e,mp::Record& out,Head* seen=nullptr){
    auto* bytes=static_cast<const unsigned char*>(shared);
    auto word=[&]{
        return *reinterpret_cast<const volatile uint32_t*>(bytes+offsetof(Head,sequence));
    };
    const uint32_t before=word();
    alignas(128) unsigned char copy[sizeof(Publication)];
    memcpy(copy,bytes,sizeof copy);
    const uint32_t after=word();
    Head head;
    memcpy(&head,copy,sizeof head);
    if(seen)*seen=head;
    if(head.magic!=slot_magic)return Seen::foreign;
    if(before&1)return Seen::busy;
    if(after!=before || head.sequence!=before)return Seen::torn;
    if(!before)return head.tag==e.tag?Seen::absent:Seen::stale;
    if(head.size!=sizeof(Publication))return Seen::foreign;
    if(head.tag!=e.tag || head.generation!=e.generation || head.slot!=e.slot ||
       head.first!=e.first || head.second!=e.second)return Seen::stale;
    mp::Record record;
    memcpy(&record,copy+offsetof(Publication,data),sizeof record);
    if(!record.matches(e.slot+1,0,0))return Seen::foreign;
    record.first=e.first_id;
    record.second=e.second_id;
    out=record;
    return Seen::complete;
}
} // namespace zr::adaptive::stack
