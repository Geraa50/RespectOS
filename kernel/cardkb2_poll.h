#ifndef KERNEL_CARDKB2_POLL_H
#define KERNEL_CARDKB2_POLL_H

#include <stdint.h>
#include "shell/input.h"

enum { CARDKB2_POLL_US = 10000, CARDKB2_RETRY_US = 250000 };
enum { USB_CARDKB2_STATUS = 0x1e };

struct cardkb2_poll {
    uint32_t cycles_per_us, last_poll, interval;
    enum { CARDKB2_NOT_POLLED, CARDKB2_ACK, CARDKB2_ERROR } status;
    int usb_first;
};

static inline void cardkb2_poll_init(struct cardkb2_poll *poll, uint32_t now,
                                    uint32_t cycles_per_us)
{
    *poll = (struct cardkb2_poll){
        .cycles_per_us = cycles_per_us,
        .last_poll = now,
        .interval = CARDKB2_POLL_US * cycles_per_us,
    };
}

static inline int cardkb2_poll_key(struct cardkb2_poll *poll, uint32_t (*cycles)(void),
                                  int (*read_card)(void))
{
    uint32_t now = cycles();
    if (now - poll->last_poll < poll->interval) return 0;
    int raw = read_card();
    if (raw < 0) {
        poll->status = CARDKB2_ERROR;
        poll->last_poll = cycles();
        poll->interval = CARDKB2_RETRY_US * poll->cycles_per_us;
        return 0;
    }
    poll->status = CARDKB2_ACK;
    poll->last_poll = now;
    poll->interval = CARDKB2_POLL_US * poll->cycles_per_us;
    return cardkb2_key(raw);
}

/* Return one input byte, or -1. After a CardKB2 key, give USB first refusal. */
static inline int cardkb2_poll_input(struct cardkb2_poll *poll, uint32_t (*cycles)(void),
                                    int (*read_card)(void), int (*read_usb)(void),
                                    void (*write_text)(const char *))
{
    if (!poll->usb_first) {
        int key = cardkb2_poll_key(poll, cycles, read_card);
        if (key) {
            poll->usb_first = 1;
            return key;
        }
    }

    int byte = read_usb();
    if (byte < 0 && poll->usb_first) {
        int key = cardkb2_poll_key(poll, cycles, read_card);
        return key ? key : -1;
    }
    poll->usb_first = 0;
    if (byte == USB_CARDKB2_STATUS) {
        write_text(poll->status == CARDKB2_ACK ? "CardKB2: 0x5F ACK\r\n" :
                   poll->status == CARDKB2_ERROR ? "CardKB2: 0x5F error\r\n" :
                   "CardKB2: 0x5F not polled\r\n");
        return -1;
    }
    return byte;
}

#endif
