// Compile against the Android portable host kit, including its MFG ceiling.
#pragma once
#include "../linear.hpp"
#include "xenia/ui/vulkan/zerofg_independent_presenter.h"
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace zr::present {
using Host=xe::ui::vulkan::ZeroFGIndependentPresenter;
using Request=Host::GenerationRequest;
using Result=Host::GenerationResult;
using Stage=Host::GenerationFailureStage;
constexpr auto readable=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto packed=VK_FORMAT_A2B10G10R10_UNORM_PACK32;
constexpr uint32_t capacity=std::min<uint32_t>(Planes::total-Planes::sources,Host::kSyntheticPoolSize);
inline uint64_t now(){
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
inline bool valid(const Request& q,Geometry dims){
    if(!dims.supported())return false;
    auto tight=[&](VkExtent2D v){
        return v.width==uint32_t(dims.width) && v.height==uint32_t(dims.height);
    };
    if(!tight(q.source_physical_extent) || !tight(q.extent) ||
       !q.previous_source_id || !q.current_source_id || q.previous_source_id==q.current_source_id ||
       !q.previous_image || !q.previous_view || !q.current_image || !q.current_view ||
       q.previous_image==q.current_image || q.previous_view==q.current_view ||
       q.previous_layout!=readable || q.current_layout!=readable ||
       q.frame_count<2 || q.frame_count>Host::kZeroFGMfgMaxN ||
       !q.frame_index || q.frame_index>=q.frame_count ||
       q.phase!=float(q.frame_index)/q.frame_count ||
       !q.input_wait_count || q.input_wait_count>2 ||
       (q.input_wait_count==2 && q.input_wait_semaphores[0]==q.input_wait_semaphores[1]))return false;
    for(uint32_t i=0;i<q.input_wait_count;i++)
        if(!q.input_wait_semaphores[i] || !q.input_wait_values[i])return false;
    return true;
}

// Only identity is retained. In particular, queue_commit_allowed captures
// state owned by the presenter and must never escape the submission callback.
struct Identity {
    uint64_t id{};
    VkImage image{};
    VkImageView view{};
    bool operator==(const Identity&) const=default;
};
struct Batch {
    Identity a{},b{};
    uint32_t parts{};
    int sequence{};
    Planes::Order order{};
    uint32_t waits{};
    std::array<VkSemaphore,2> sem{};
    std::array<uint64_t,2> value{};
    explicit operator bool() const {return parts!=0;}
    uint32_t slot(uint32_t phase)const{return order[1+phase]-Planes::sources;}
    bool same_pair(const Request& q)const{
        return a.id==q.previous_source_id && b.id==q.current_source_id;
    }
    bool matches(const Request& q)const{
        if(!(a==previous(q) && b==current(q)) || parts!=q.frame_count || waits!=q.input_wait_count)
            return false;
        for(uint32_t k=0;k<waits;k++)
            if(sem[k]!=q.input_wait_semaphores[k] || value[k]!=q.input_wait_values[k])return false;
        return true;
    }
    static Identity previous(const Request& q){
        return {q.previous_source_id,q.previous_image,q.previous_view};
    }
    static Identity current(const Request& q){
        return {q.current_source_id,q.current_image,q.current_view};
    }
};

// Transactional allocation. Upcoming frames in the current batch, including
// phases the host has yet to request, are reserved until a new pair commits.
// Existing leases from any batch remain pinned through the release callback.
struct Leases {
    struct Slot {
        // A successful DSP call makes the pixels available to the adapter.
        // Queue ownership changes only after submitting the acquire barrier.
        bool held=false,produced=false,readable_now=false,observed=false;
        uint64_t submitted=0;
    };
    Geometry geometry;
    Slot slots[capacity]{};
    uint32_t occupied{},peak{};
    Batch last{};
    Stage plan(const Request& q,bool busy,Batch& next,bool& reuse)const{
        if(!valid(q,geometry))return Stage::kRequestValidation;
        reuse=last.same_pair(q);
        if(reuse){
            if(!last.matches(q) || slots[last.slot(q.frame_index)].held)
                return Stage::kRequestValidation;
            next=last;
        }else{
            if(busy)return Stage::kQueueBusy;
            next.a=Batch::previous(q);
            next.b=Batch::current(q);
            next.parts=q.frame_count;
            next.waits=q.input_wait_count;
            next.sem=q.input_wait_semaphores;
            next.value=q.input_wait_values;
            next.sequence=last && last.b==next.a && last.sequence<0x7ffffffd?last.sequence+1:0;
            next.order=Planes::order(next.sequence);
            uint32_t k=1;
            for(uint32_t s=0;s<capacity && k<next.parts;s++)
                if(!slots[s].held)next.order[1+k++]=int(s)+Planes::sources;
            if(k!=next.parts)return Stage::kSyntheticPool;
        }
        return Stage::kNone;
    }
    void start(const Batch& b){
        last=b;
        for(uint32_t k=1;k<b.parts;k++)slots[b.slot(k)]={};
    }
    void publish(bool acquired=true){
        for(uint32_t k=1;k<last.parts;k++){
            auto& slot=slots[last.slot(k)];
            slot.produced=true;
            slot.readable_now=acquired;
        }
    }
    void claim(uint32_t s,uint64_t t){
        auto& v=slots[s];
        v.held=true;v.observed=false;v.submitted=t;
        peak=std::max(peak,++occupied);
    }
    bool release(uint32_t s){
        if(s>=capacity || !slots[s].held || !slots[s].observed)return false;
        slots[s].held=false;
        --occupied;
        return true;
    }
};
} // namespace zr::present
