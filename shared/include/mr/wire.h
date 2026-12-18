/*
 * MR Link over USB: the plugin sends the meter readings and the screen settings to the box,
 * which draws them with the same renderer. Plain C99, shared by the plugin and the firmware.
 *
 * Packet:  A5 5A | type u8 | version u8 | length u16 LE | payload | CRC-16/CCITT u16 LE
 * The CRC covers type .. payload. A receiver that loses sync (a cable glitch, text in the
 * stream) skips bytes until the next header whose CRC checks out.
 * Both ends are little-endian with the same struct layout, so the frame goes as raw bytes;
 * the length check catches a mismatch.
 */
#ifndef MR_WIRE_H
#define MR_WIRE_H

#include <stddef.h>
#include <stdint.h>
#include "mr/frame.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MR_WIRE_VERSION 5
enum { MR_WIRE_FRAME = 1 };

typedef struct {
    uint8_t mode[2], sel, wide;
    uint8_t target;        /* target | tune_ref << 4 */
    uint8_t hold;
    uint8_t reset_count;   /* changes when RESET fired: the box clears its history too */
    uint8_t scope;         /* scope_span | scope_zoom << 4 */
    uint32_t unix_s;       /* the computer's time, UTC seconds: the box has no clock (Pip needs one) */
} mr_wire_ui_t;

#define MR_WIRE_PAYLOAD (sizeof(mr_wire_ui_t) + sizeof(mr_frame_t))
#define MR_WIRE_MAX     (6 + MR_WIRE_PAYLOAD + 2)

/* writes one packet into out (at least MR_WIRE_MAX bytes); returns its length */
size_t mr_wire_encode(uint8_t* out, const mr_wire_ui_t* ui, const mr_frame_t* f);

typedef struct {
    uint32_t got, len;     /* bytes of the current packet so far, its payload length */
    uint32_t bad;          /* packets dropped (bad CRC, wrong length or version) */
    uint8_t  buf[MR_WIRE_MAX];
} mr_wire_rx_t;

/* feed received bytes; returns 1 (and fills ui, f) each time a whole valid packet completes.
   Call again with n = 0 to collect a second packet completed in the same chunk. */
int mr_wire_feed(mr_wire_rx_t* rx, const uint8_t** data, size_t* n, mr_wire_ui_t* ui, mr_frame_t* f);

#ifdef __cplusplus
}
#endif
#endif
