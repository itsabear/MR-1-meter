// MR Link tests: slots, staleness, reclaiming, a full table. Uses its own shared-memory name.
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

#include "mr/link.hpp"

static int failures = 0;
static void check(const char* what, bool ok) {
    if (!ok) ++failures;
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
}
static mr_node_t node(const char* name, float s) {
    mr_node_t n{};
    std::strncpy(n.name, name, MR_NODE_NAME_LEN);
    n.lufs_s = s;
    n.peak = -6;
    return n;
}

int main() {
    const std::string shm = "/mr1.test." + std::to_string(getpid());
    {
        mr::Link a(shm.c_str()), b(shm.c_str()), reader(shm.c_str());
        check("shared memory opens", a.ok() && b.ok() && reader.ok());
        mr_node_t out[MR_MAX_NODES];
        check("empty table reads nothing", reader.read(out, 1000) == 0);

        check("first node gets slot 0", a.publish(11, node("KICK", -20), 1000) == 0);
        check("second node gets slot 1", b.publish(22, node("BASS", -18), 1000) == 1);
        check("same node keeps its slot", a.publish(11, node("KICK", -19), 1100) == 0);
        int n = reader.read(out, 1200);
        check("reader sees both", n == 2 && std::strncmp(out[0].name, "KICK", 4) == 0 &&
                                      out[0].lufs_s == -19 && std::strncmp(out[1].name, "BASS", 4) == 0);

        // b stops publishing: after kStaleMs it disappears and its slot can be taken
        a.publish(11, node("KICK", -19), 3500);
        n = reader.read(out, 3500);
        check("stalled node drops out", n == 1 && std::strncmp(out[0].name, "KICK", 4) == 0);
        mr::Link c(shm.c_str());
        check("new node reclaims the stale slot", c.publish(33, node("VOX", -16), 3500) == 1);
        check("stalled node comes back elsewhere", b.publish(22, node("BASS", -18), 3600) == 2);

        a.release(11);
        check("released node is gone", reader.read(out, 3600) == 2);

        mr::Link* more[MR_MAX_NODES];
        int got = 0;
        for (int i = 0; i < MR_MAX_NODES; ++i) {
            more[i] = new mr::Link(shm.c_str());
            if (more[i]->publish(100 + i, node("X", -30), 3600) >= 0) ++got;
        }
        check("table fills to 16 then refuses", got == MR_MAX_NODES - 2 && reader.read(out, 3600) == MR_MAX_NODES);
        for (auto* l : more) delete l;
    }
    shm_unlink(shm.c_str());
    std::printf("%s\n", failures ? "LINK TESTS FAILED" : "all link tests passed");
    return failures ? 1 : 0;
}
