// MR Link: MR Node instances (one per track) publish their loudness; MR-1 reads them all.
// A small POSIX shared-memory table, so it works between separate plugin files and
// between processes (hosts that sandbox plugins). Lock-free: safe on the audio thread.
#pragma once

#include <atomic>
#include <cstdint>

#include "mr/frame.h"

namespace mr {

class Link {
public:
    struct Slot {
        std::atomic<uint64_t> owner;    // 0 = free, else the writer's random id
        std::atomic<int64_t>  beatMs;   // last publish time (steady clock, shared across processes)
        std::atomic<uint32_t> seq;      // odd while the writer is mid-update
        mr_node_t node;
    };
    struct Table { Slot slots[MR_MAX_NODES]; };   // all zeros = empty: a new region needs no setup

    static constexpr int64_t kStaleMs = 2000;   // a slot without a publish for this long is free again

    // name: the shared-memory name; tests pass their own so they never touch a real session
    explicit Link(const char* name = "/mr1.link.1");
    ~Link();
    bool ok() const { return t_ != nullptr; }

    // writer side (MR Node, audio thread): publish one reading. Claims a slot on the first call
    // and again whenever the slot was lost (stalled for kStaleMs). Returns the slot, or -1 if full.
    int publish(uint64_t id, const mr_node_t& n, int64_t nowMs);
    void release(uint64_t id);                     // give the slot back (node removed)

    // reader side (MR-1, any thread): copy the live nodes, in slot order. Returns how many.
    int read(mr_node_t out[MR_MAX_NODES], int64_t nowMs) const;

    static int64_t nowMs();
    static uint64_t newId();

private:
    Table* t_ = nullptr;
    int mine_ = -1;   // writer: the slot this instance holds (cached hint, owner is the truth)
};

}  // namespace mr
