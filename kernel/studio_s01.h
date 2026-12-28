#pragma once

#include "kernel/rosp.h"
#include "shell/input.h"

enum studio_source { STUDIO_USB = 1, STUDIO_CARD = 2 };
struct studio_packet {
    uint32_t at;
    unsigned length;
    int frame;
    char bytes[ROSP_FRAME_MAX];
};

struct studio_s01 {
    struct rosp rosp;
    struct rosp_io display;
    struct terminal *term;
    struct studio_packet tx[8];
    uint32_t now;
    unsigned head, tail, offset, terminate_frame;
    unsigned origins, previous_source;
};

void studio_init(struct studio_s01 *, struct terminal *, struct rosp_io display);
/* Call studio_tick with the current time before processing input. */
void studio_tick(struct studio_s01 *, uint32_t now_ms);
void studio_text(struct studio_s01 *, const char *);
/* Packet callback must be nonblocking; return number of bytes accepted. */
void studio_pump(struct studio_s01 *, unsigned (*packet)(const char *, unsigned));
void studio_key(struct studio_s01 *, struct input_state *, enum studio_source, uint8_t, int raw);
