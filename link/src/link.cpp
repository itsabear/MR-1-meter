#include "mr/link.hpp"

#include <chrono>
#include <cstring>
#include <random>

#if defined(__APPLE__) || defined(__unix__)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define MR_LINK_POSIX 1
#endif

namespace mr {

static_assert(std::atomic<uint64_t>::is_always_lock_free && std::atomic<int64_t>::is_always_lock_free,
              "the table lives in shared memory: its atomics must not hide a lock");

Link::Link(const char* name) {
#ifdef MR_LINK_POSIX
    const int fd = shm_open(name, O_RDWR | O_CREAT, 0600);
    if (fd < 0) return;
    struct stat st {};
    // only grow: ftruncate on an existing region of the right size is a no-op anyway
    if (fstat(fd, &st) == 0 && st.st_size < static_cast<off_t>(sizeof(Table)) &&
        ftruncate(fd, sizeof(Table)) != 0) { close(fd); return; }
    void* p = mmap(nullptr, sizeof(Table), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p != MAP_FAILED) t_ = static_cast<Table*>(p);
#else
    (void)name;   // shortcut: no Windows shared memory yet; add CreateFileMapping when Windows matters
#endif
}

Link::~Link() {
#ifdef MR_LINK_POSIX
    if (t_) munmap(t_, sizeof(Table));
#endif
}

int64_t Link::nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

uint64_t Link::newId() {
    std::random_device rd;
    uint64_t id = 0;
    while (id == 0) id = (static_cast<uint64_t>(rd()) << 32) ^ rd();
    return id;
}

int Link::publish(uint64_t id, const mr_node_t& n, int64_t now) {
    if (!t_ || id == 0) return -1;
    if (mine_ < 0 || t_->slots[mine_].owner.load() != id) {
        mine_ = -1;
        for (int i = 0; i < MR_MAX_NODES && mine_ < 0; ++i) {
            Slot& s = t_->slots[i];
            uint64_t o = s.owner.load();
            const bool free = o == 0 || now - s.beatMs.load() > kStaleMs;
            if (o == id || (free && s.owner.compare_exchange_strong(o, id))) {
                s.beatMs.store(now);   // before anyone else can see it as stale
                mine_ = i;
            }
        }
        if (mine_ < 0) return -1;
    }
    Slot& s = t_->slots[mine_];
    s.seq.fetch_add(1, std::memory_order_acq_rel);   // odd: writing
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&s.node, &n, sizeof n);
    s.seq.fetch_add(1, std::memory_order_release);   // even: done
    s.beatMs.store(now);
    return mine_;
}

void Link::release(uint64_t id) {
    if (!t_ || mine_ < 0) return;
    uint64_t o = id;
    t_->slots[mine_].owner.compare_exchange_strong(o, 0);
    mine_ = -1;
}

int Link::read(mr_node_t out[MR_MAX_NODES], int64_t now) const {
    if (!t_) return 0;
    int n = 0;
    for (const Slot& s : t_->slots) {
        if (s.owner.load() == 0 || now - s.beatMs.load() > kStaleMs) continue;
        for (int tries = 0; tries < 4; ++tries) {   // seqlock: retry if a write raced us
            const uint32_t a = s.seq.load(std::memory_order_acquire);
            if (a & 1) continue;
            std::memcpy(&out[n], &s.node, sizeof out[n]);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (s.seq.load(std::memory_order_relaxed) == a) { ++n; break; }
        }
    }
    return n;
}

}  // namespace mr
