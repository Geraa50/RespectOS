#ifndef KERNEL_CARDKB2_POLL_H
#define KERNEL_CARDKB2_POLL_H

#include <stdint.h>
#include "shell/input.h"
#ifdef RESPECT_STUDIO_S01
#include "hal/cardkb2.h"
#endif

enum { CARDKB2_POLL_US = 10000, CARDKB2_RETRY_US = 250000 };
#ifdef RESPECT_STUDIO_S01
enum { CARDKB2_RECOVERY_US = 3000 };
#endif
enum { USB_CARDKB2_STATUS = 0x1e };

struct cardkb2_poll {
    uint32_t cycles_per_us, last_poll, interval;
    enum { CARDKB2_NOT_POLLED, CARDKB2_ACK, CARDKB2_ERROR } status;
#ifdef RESPECT_STUDIO_S01
    enum cardkb2_error first_error, last_error;
    int first_tick;
    enum cardkb2_clear_result clear;
    uint32_t attempts, verified;
#else
    int usb_first;
#endif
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
                                  int (*read_card)(void)
#ifdef RESPECT_STUDIO_S01
                                  , const volatile uint32_t *switches,
                                  enum cardkb2_clear_result (*clear_bus)(void)
#endif
                                  )
{
    uint32_t now = cycles();
    if (now - poll->last_poll < poll->interval) return 0;
#ifdef RESPECT_STUDIO_S01
    uint32_t before = *switches;
#endif
    int raw = read_card();
#ifdef RESPECT_STUDIO_S01
    uint32_t after = *switches;
#endif
    if (raw < 0) {
        uint32_t retry_us = CARDKB2_RETRY_US;
#ifdef RESPECT_STUDIO_S01
        if (poll->status != CARDKB2_ERROR) {
            poll->first_error = raw;
            poll->first_tick = before != after;
            /* One quick retry before backing off or confirming SDA is stuck. */
            if (raw == CARDKB2_ERR_RELEASE || raw == CARDKB2_ERR_SDA)
                retry_us = CARDKB2_RECOVERY_US;
        } else if (poll->clear == CARDKB2_CLEAR_DONE) {
            /* The first read after a clear did not verify it. */
            poll->clear = CARDKB2_CLEAR_FAILED;
        } else if (raw == CARDKB2_ERR_SDA && poll->clear == CARDKB2_CLEAR_SKIPPED) {
            poll->clear = clear_bus();
            if (poll->clear != CARDKB2_CLEAR_SKIPPED && poll->attempts != UINT32_MAX)
                ++poll->attempts;
            if (poll->clear == CARDKB2_CLEAR_DONE)
                retry_us = CARDKB2_RECOVERY_US;
        }
        poll->last_error = raw;
#endif
        poll->status = CARDKB2_ERROR;
        poll->last_poll = cycles();
        poll->interval = retry_us * poll->cycles_per_us;
        return 0;
    }
    poll->status = CARDKB2_ACK;
#ifdef RESPECT_STUDIO_S01
    if (poll->clear == CARDKB2_CLEAR_DONE && poll->verified != UINT32_MAX)
        ++poll->verified;
    poll->clear = CARDKB2_CLEAR_SKIPPED;
    poll->first_error = poll->last_error = 0;
    poll->first_tick = 0;
#endif
    poll->last_poll = now;
    poll->interval = CARDKB2_POLL_US * poll->cycles_per_us;
    return cardkb2_key(raw);
}

#ifdef RESPECT_STUDIO_S01
static inline const char *cardkb2_error_name(enum cardkb2_error error)
{
    switch (error) {
    case CARDKB2_ERR_INIT: return "init";
    case CARDKB2_ERR_SCL: return "scl";
    case CARDKB2_ERR_SDA: return "sda";
    case CARDKB2_ERR_NACK: return "nack";
    case CARDKB2_ERR_RELEASE: return "release";
    case CARDKB2_ERR_STOP: return "stop";
    }
    return "init";
}

static inline char *cardkb2_append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    return out;
}

static inline char *cardkb2_append_u32(char *out, uint32_t value)
{
    char digits[10];
    char *end = digits + sizeof digits, *p = end;
    do {
        *--p = '0' + value % 10u;
        value /= 10u;
    } while (value);
    while (p != end) *out++ = *p++;
    return out;
}

static inline int cardkb2_poll_probe(const struct cardkb2_poll *poll, int byte,
                                    void (*write_text)(const char *))
{
    if (byte != USB_CARDKB2_STATUS) return 0;
    if (poll->status == CARDKB2_NOT_POLLED) {
        write_text("CardKB2: 0x5F not polled\r\n");
        return 1;
    }
    char reply[sizeof "CardKB2: 0x5F error release release 1 clear 4294967295 4294967295\r\n"];
    char *out = cardkb2_append(reply, "CardKB2: 0x5F ");
    if (poll->status == CARDKB2_ERROR) {
        out = cardkb2_append(out, "error ");
        out = cardkb2_append(out, cardkb2_error_name(poll->first_error));
        *out++ = ' ';
        out = cardkb2_append(out, cardkb2_error_name(poll->last_error));
        *out++ = ' ';
        *out++ = poll->first_tick ? '1' : '0';
    } else {
        out = cardkb2_append(out, "ACK");
    }
    if (poll->attempts) {
        out = cardkb2_append(out, " clear ");
        out = cardkb2_append_u32(out, poll->attempts);
        *out++ = ' ';
        out = cardkb2_append_u32(out, poll->verified);
    }
    *cardkb2_append(out, "\r\n") = 0;
    write_text(reply);
    return 1;
}
#else
/* Return one input byte, or -1. After a CardKB2 key, give USB first refusal. */
static inline int cardkb2_poll_input_source(struct cardkb2_poll *poll, uint32_t (*cycles)(void),
                                            int (*read_card)(void), int (*read_usb)(void),
                                            void (*write_text)(const char *), int *usb)
{
    *usb = 0;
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
    *usb = 1;
    if (byte == USB_CARDKB2_STATUS) {
        write_text(poll->status == CARDKB2_ACK ? "CardKB2: 0x5F ACK\r\n" :
                   poll->status == CARDKB2_ERROR ? "CardKB2: 0x5F error\r\n" :
                   "CardKB2: 0x5F not polled\r\n");
        return -1;
    }
    return byte;
}

static inline int cardkb2_poll_input(struct cardkb2_poll *poll, uint32_t (*cycles)(void),
                                     int (*read_card)(void), int (*read_usb)(void),
                                     void (*write_text)(const char *))
{
    int usb;
    return cardkb2_poll_input_source(poll, cycles, read_card, read_usb, write_text, &usb);
}
#endif

#endif
