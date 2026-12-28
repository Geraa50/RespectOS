#pragma once

#include <stdint.h>
#include "sdk/rosp.h"

struct rosp_io {
    void *ctx;
    /* Copy the entire frame; USB enqueue is not delivery. */
    void (*send)(void *, const char *, unsigned);
    void (*reset_tx)(void *);
    /* NULL clears the pairing prompt. Nonzero means the LCD write finished. */
    int (*pair)(void *, const char *);
    int (*show)(void *, const char *);
    void (*notice)(void *, const char *);
};

enum rosp_job_state { ROSP_EMPTY, ROSP_REQUESTED, ROSP_ACCEPTED, ROSP_DISPLAY,
                      ROSP_SHOWN, ROSP_FAILED };
struct rosp_job {
    uint32_t id;
    enum rosp_job_state state;
    char text[ROSP_BODY_MAX + 1], reply[ROSP_BODY_MAX + 1];
};

struct rosp {
    struct rosp_io io;
    char sid[ROSP_SID_LEN + 1], proposal[ROSP_SID_LEN + 1], code[ROSP_CODE_LEN + 1];
    enum { ROSP_NO_OFFER, ROSP_WAIT_KEY, ROSP_CONFIRMED, ROSP_EXPIRED } pairing;
    unsigned ai, retries;
    uint32_t offered_at, attempt_at, next_odd;
    struct rosp_job active, last[2]; /* last[0] browser, last[1] CardKB2 */
    char rx[ROSP_FRAME_MAX];
    unsigned rx_len;
    enum { ROSP_TEXT, ROSP_FRAME, ROSP_DISCARD } rx_state;
    uint32_t rx_at;
};

void rosp_init(struct rosp *, struct rosp_io);
/* Nonzero means consumed by ROSP, not a byte for the terminal. */
int rosp_usb(struct rosp *, uint8_t byte, uint32_t now_ms);
void rosp_transport_reset(struct rosp *);
void rosp_tick(struct rosp *, uint32_t now_ms);
/* Nonzero means the key was consumed by the pairing screen. */
int rosp_card_key(struct rosp *, uint8_t key, uint32_t now_ms);
/* NULL on success, otherwise a local error token. */
const char *rosp_request(struct rosp *, const char *text, uint32_t now_ms);
void rosp_mode(struct rosp *, int ai);
