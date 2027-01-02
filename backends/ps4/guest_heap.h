#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

#include <array>
#include <cstddef>
#include <mutex>
#include <unordered_map>

// Storage owned by the game never goes through the host C++ allocator. In
// particular, an invalid guest delete must not be forwarded to the process heap.
class GuestHeap {
public:
    GuestHeap();
    ~GuestHeap();
    GuestHeap(const GuestHeap&) = delete;
    GuestHeap& operator=(const GuestHeap&) = delete;

    void* Allocate(std::size_t size) noexcept;
    void* AllocateZeroed(std::size_t count,std::size_t size) noexcept;
    void* AllocateAligned(std::size_t size, std::size_t alignment) noexcept;
    bool Release(void* pointer) noexcept;

private:
    void* AllocateBlock(std::size_t bytes) noexcept;
    bool FreeBlock(void* block) noexcept;
#ifdef _WIN32
    HANDLE heap_{};
#endif
    std::mutex mutex_;
    struct Allocation { void* base; std::size_t size, alignment; };
    std::unordered_map<void*, Allocation> allocations_;
    // Only recycle host bookkeeping nodes. Guest blocks still go through
    // AllocateBlock/FreeBlock and never remain live in this cache.
    std::array<decltype(allocations_)::node_type, 64> spare_nodes_{};
    std::size_t spare_count_{};
};

bool GuestHeapSelfTest();
