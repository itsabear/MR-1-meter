#include "mr/wire.h"

#include <string.h>

static uint16_t crc16(const uint8_t* p, size_t n) {   /* CRC-16/CCITT-FALSE */
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= (uint16_t)(*p++ << 8);
        for (int k = 0; k < 8; ++k) c = (uint16_t)(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
    }
    return c;
}

size_t mr_wire_encode(uint8_t* out, const mr_wire_ui_t* ui, const mr_frame_t* f) {
    const size_t len = MR_WIRE_PAYLOAD;
    out[0] = 0xA5; out[1] = 0x5A; out[2] = MR_WIRE_FRAME; out[3] = MR_WIRE_VERSION;
    out[4] = (uint8_t)(len & 0xFF); out[5] = (uint8_t)(len >> 8);
    memcpy(out + 6, ui, sizeof *ui);
    memcpy(out + 6 + sizeof *ui, f, sizeof *f);
    const uint16_t c = crc16(out + 2, 4 + len);
    out[6 + len] = (uint8_t)(c & 0xFF); out[7 + len] = (uint8_t)(c >> 8);
    return 8 + len;
}

int mr_wire_feed(mr_wire_rx_t* rx, const uint8_t** data, size_t* n, mr_wire_ui_t* ui, mr_frame_t* f) {
    while (*n) {
        const uint8_t b = *(*data)++;
        --*n;
        if (rx->got == 0 && b != 0xA5) continue;          /* hunting for a header */
        if (rx->got == 1 && b != 0x5A) { rx->got = b == 0xA5; continue; }
        rx->buf[rx->got++] = b;
        if (rx->got == 6) {
            rx->len = rx->buf[4] | (uint32_t)rx->buf[5] << 8;
            if (rx->buf[2] != MR_WIRE_FRAME || rx->buf[3] != MR_WIRE_VERSION || rx->len != MR_WIRE_PAYLOAD) {
                rx->bad++;
                rx->got = 0;
            }
            continue;
        }
        if (rx->got < 8 + rx->len || rx->got < 8) continue;
        rx->got = 0;
        const uint16_t c = rx->buf[6 + rx->len] | (uint16_t)(rx->buf[7 + rx->len] << 8);
        if (c != crc16(rx->buf + 2, 4 + rx->len)) { rx->bad++; continue; }
        memcpy(ui, rx->buf + 6, sizeof *ui);
        memcpy(f, rx->buf + 6 + sizeof *ui, sizeof *f);
        return 1;
    }
    return 0;
}
