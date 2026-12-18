/* MR Link wire format: round trip, resync after junk and corruption, split delivery. */
#include <stdio.h>
#include <string.h>
#include "mr/wire.h"

static int failures = 0;
static void check(const char* what, int ok) { if (!ok) ++failures; printf("%s  %s\n", ok ? "PASS" : "FAIL", what); }

static int feed_all(mr_wire_rx_t* rx, const uint8_t* p, size_t n, mr_wire_ui_t* ui, mr_frame_t* f, size_t chunk) {
    int got = 0;
    while (n) {
        size_t k = n < chunk ? n : chunk, left = k;
        const uint8_t* q = p;
        while (mr_wire_feed(rx, &q, &left, ui, f)) ++got;
        p += k; n -= k;
    }
    return got;
}

int main(void) {
    static mr_frame_t a, b;
    static uint8_t pk[MR_WIRE_MAX], stream[4 * MR_WIRE_MAX + 64];
    static mr_wire_rx_t rx;
    mr_wire_ui_t ua = {{0, 3}, 1, 0, 2, 1, 7, 0, 1800000000u}, ub;
    a.seq = 1234; a.lufs_s = -14.2f; a.node_count = 3; a.gonio[100][1] = -77;
    const size_t n = mr_wire_encode(pk, &ua, &a);
    check("packet length", n == MR_WIRE_MAX);

    check("round trip", feed_all(&rx, pk, n, &ub, &b, n) == 1 && memcmp(&a, &b, sizeof a) == 0 && memcmp(&ua, &ub, sizeof ua) == 0);
    memset(&b, 0, sizeof b);
    check("byte by byte", feed_all(&rx, pk, n, &ub, &b, 1) == 1 && b.seq == 1234 && b.gonio[100][1] == -77);

    /* log text, a packet, a corrupted packet, a stray A5, a packet */
    size_t s = 0;
    const char* text = "I (123) mr1: 70.8 fps\n\xA5\xA5";
    memcpy(stream, text, strlen(text)); s += strlen(text);
    memcpy(stream + s, pk, n); s += n;
    memcpy(stream + s, pk, n); stream[s + 500] ^= 0x40; s += n;
    stream[s++] = 0xA5;
    memcpy(stream + s, pk, n); s += n;
    rx.bad = 0;
    check("junk and corruption: 2 of 3 packets", feed_all(&rx, stream, s, &ub, &b, 300) == 2);
    check("the corrupted one is counted", rx.bad >= 1);

    /* two packets in one chunk both come out */
    memcpy(stream, pk, n); memcpy(stream + n, pk, n);
    check("two packets in one read", feed_all(&rx, stream, 2 * n, &ub, &b, 2 * n) == 2);

    printf("%s\n", failures ? "WIRE TESTS FAILED" : "all wire tests passed");
    return failures != 0;
}
