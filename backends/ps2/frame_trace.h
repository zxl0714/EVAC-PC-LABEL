#pragma once
#include "input_trace.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace cave::ps2::frame_trace {
struct Field {
    unsigned playerUpdates=0,overlayBank=0;
    int64_t readyEnqueued=0;
    bool presentedReady=false,repeated=false;
    int64_t deadline=0,vblank=0,enqueued=0,presentStart=0,flushed=0,acquired=0,
        scanned=0,submitted=0,presented=0,gpuWait=0,waitRequested=0,waitElapsed=0,waitLate=0;
};
// One EE writer and one presentation writer own separate fields of each row.
// Configuration precedes their creation; serialization follows their join.
inline std::unique_ptr<std::vector<Field>> rows;
// EE-owner-only slow scopes. Keep them in memory; never write a log while
// generating sound. Enabled only with the explicit frame timing capture.
struct SlowEvent {int64_t start{},elapsed{};const char* kind{};uint64_t detail{};};
inline std::array<SlowEvent,4096> slowEvents{};
inline size_t slowWritten{};
// A normal EE dispatch can take several milliseconds. A FIFO filled with
// those waits lost the stalls at the start of longer sessions. Keep the
// most expensive scopes in a fixed-size min heap, sorting only at shutdown.
inline void RecordSlow(SlowEvent event) {
    constexpr auto longer=[](const SlowEvent& a,const SlowEvent& b){return a.elapsed>b.elapsed;};
    if(slowWritten==slowEvents.size()) {
        if(event.elapsed<=slowEvents.front().elapsed)return;
        std::pop_heap(slowEvents.begin(),slowEvents.end(),longer);
        --slowWritten;
    }
    slowEvents[slowWritten++]=event;
    std::push_heap(slowEvents.begin(),slowEvents.begin()+slowWritten,longer);
}
inline int64_t Stamp(std::chrono::steady_clock::time_point value=std::chrono::steady_clock::now()) {
    return std::chrono::duration_cast<std::chrono::microseconds>(value.time_since_epoch()).count();
}
class SlowScope {
    const char* kind;uint64_t detail;int64_t start;
public:
    SlowScope(const char* name,uint64_t value=0):kind(name),detail(value),start(rows?Stamp():0){}
    ~SlowScope(){if(start){const auto elapsed=Stamp()-start;if(elapsed>=2000)
        RecordSlow({start,elapsed,kind,detail});}}
};
inline Field* Get(uint64_t tick) {
    return rows && tick && tick<=rows->size()?&(*rows)[size_t(tick-1)]:nullptr;
}
inline uint32_t overlayAddress{};
inline void Configure(bool enabled, uint32_t moduleHeader = 0) {
    rows = enabled ? std::make_unique<std::vector<Field>>(36000) : nullptr;
    overlayAddress = moduleHeader;
    slowWritten = 0;
}
inline thread_local int64_t waitRequested=0,waitElapsed=0,waitLate=0;
inline void WaitReturned(std::chrono::steady_clock::time_point started,std::chrono::steady_clock::time_point deadline) {
    if(!rows)return;
    const auto elapsed=Stamp()-Stamp(started);
    if(elapsed>waitElapsed){waitRequested=Stamp(deadline)-Stamp(started);waitElapsed=elapsed;waitLate=Stamp()-Stamp(deadline);}
}
template<class Memory>
inline void Vblank(uint64_t tick, std::chrono::steady_clock::time_point deadline, Memory& memory) {
    input_trace::Tick(tick);
    if (auto* row = Get(tick)) {
        row->deadline = Stamp(deadline);
        row->vblank = Stamp();
        row->waitRequested = waitRequested;
        row->waitElapsed = waitElapsed;
        row->waitLate = waitLate;
        waitElapsed = 0;
        // A field can be produced without a guest sceGsSyncV call.
        // Read the current MWo3 overlay on the EE thread, before scanout.
        if (overlayAddress && memory.read32(overlayAddress) == 0x336f574du &&
            memory.read32(overlayAddress + 8) == overlayAddress)
            row->overlayBank = memory.read32(overlayAddress + 4);
    }
}
inline void Save(const std::filesystem::path& path) {
    if(!rows)return;
    std::ofstream out(path);
    if(!out)throw std::runtime_error("Cannot write frame timing output");
    out<<"frame,present_return_us,interval_us,vblank_late_us,presentation_us,previous_gpu_wait_us,flush_us,acquire_us,scanout_us,submit_us,present_us,queue_us,present_qpc_us,wait_requested_us,wait_elapsed_us,wait_late_us,player_updates,ready,repeated,overlay_bank\n";
    int64_t first=0,previous=0;uint64_t tick=0;
    for(const auto& row:*rows){
        ++tick;if(!row.presented)continue;
        if(!first)first=row.presented;
        out<<tick<<','<<row.presented-first<<','<<(previous?row.presented-previous:0)<<','
           <<row.vblank-row.deadline<<','<<row.presented-row.presentStart<<','<<row.gpuWait<<','
           <<row.flushed-row.presentStart<<','<<row.acquired-row.flushed<<','
           <<row.scanned-row.acquired<<','<<row.submitted-row.scanned<<','
           <<row.presented-row.submitted<<','<<(row.repeated?0:row.presentStart-(row.presentedReady?row.readyEnqueued:row.enqueued))<<','<<row.presented<<','<<row.waitRequested<<','<<row.waitElapsed<<','<<row.waitLate
           <<','<<row.playerUpdates<<','<<row.presentedReady<<','<<row.repeated<<','<<row.overlayBank<<'\n';
        previous=row.presented;
    }
    if(!out)throw std::runtime_error("Frame timing output failed");
    std::ofstream slow(path.string()+".slow.csv");
    slow<<"qpc_us,elapsed_us,kind,detail\n";
    std::sort(slowEvents.begin(),slowEvents.begin()+slowWritten,[](const auto& a,const auto& b){return a.start<b.start;});
    for(size_t i=0;i<slowWritten;++i){const auto& e=slowEvents[i];
        slow<<e.start<<','<<e.elapsed<<','<<e.kind<<','<<e.detail<<'\n';}
    if(!slow)throw std::runtime_error("Slow frame scope output failed");
}
}
