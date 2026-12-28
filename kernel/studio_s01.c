#include "studio_s01.h"
#include <string.h>

enum { USB_CHUNK = 63, QUEUE_SIZE = 8, WIRE_RESERVE = 3 };

static struct studio_packet *slot(struct studio_s01 *s, unsigned index)
{
    return &s->tx[index % QUEUE_SIZE];
}

static struct studio_packet *enqueue(struct studio_s01 *s, int frame)
{
    if (s->head - s->tail >= QUEUE_SIZE - (frame ? 0 : WIRE_RESERVE)) return 0;
    struct studio_packet *p = slot(s, s->head++);
    p->at = s->now;
    p->length = 0;
    p->frame = frame;
    return p;
}

static void wire(void *ctx, const char *frame, unsigned length)
{
    struct studio_packet *p = enqueue(ctx, 1);
    if (!p) return;
    memcpy(p->bytes, frame, length);
    p->length = length;
}

void studio_text(struct studio_s01 *s, const char *text)
{
    while (*text) {
        struct studio_packet *p = 0;
        if (s->head != s->tail) {
            p = slot(s, s->head - 1);
            if (p->frame || p->length == ROSP_FRAME_MAX) p = 0;
        }
        if (!p) p = enqueue(s, 0);
        if (!p) return;
        while (*text && p->length < ROSP_FRAME_MAX) {
            if (*text != ROSP_STX) p->bytes[p->length++] = *text;
            ++text;
        }
    }
}

static void abort_partial(struct studio_s01 *s)
{
    if (s->offset && slot(s, s->tail)->frame) s->terminate_frame = 1;
    s->offset = 0;
}

static void reset_tx(void *ctx)
{
    struct studio_s01 *s = ctx;
    abort_partial(s);
    s->tail = s->head;
}

void studio_pump(struct studio_s01 *s, unsigned (*packet)(const char *, unsigned))
{
    while (s->tail != s->head && s->now - slot(s, s->tail)->at >= ROSP_FRAME_MS) {
        abort_partial(s);
        ++s->tail;
    }
    if (s->terminate_frame) {
        /* A lone LF could make the truncated body look like a valid frame. */
        static const char abort[] = {ROSP_STX, ROSP_LF};
        unsigned off = s->terminate_frame - 1;
        s->terminate_frame += packet(abort + off, sizeof abort - off);
        if (s->terminate_frame > sizeof abort) s->terminate_frame = 0;
        return;
    }
    if (s->tail == s->head) return;
    struct studio_packet *p = slot(s, s->tail);
    unsigned length = p->length - s->offset;
    if (length) s->offset += packet(p->bytes + s->offset, length > USB_CHUNK ? USB_CHUNK : length);
    if (s->offset == p->length) {
        ++s->tail;
        s->offset = 0;
    }
}

static int pairing(void *ctx, const char *code)
{
    struct studio_s01 *s = ctx;
    return s->display.pair(s->display.ctx, code);
}

static int show(void *ctx, const char *text)
{
    struct studio_s01 *s = ctx;
    return s->display.show(s->display.ctx, text);
}

static void notice(void *ctx, const char *text)
{
    struct studio_s01 *s = ctx;
    if (s->display.notice) s->display.notice(s->display.ctx, text);
}

static int command(void *ctx, const char *cmd, const char *args, int slash)
{
    struct studio_s01 *s = ctx;
    while (*args == ' ') ++args;
    if (slash && !strcmp(cmd, "mode")) {
        if (strcmp(args, "local") && strcmp(args, "ai")) s->term->write("ERR mode: local | ai");
        else {
            rosp_mode(&s->rosp, !strcmp(args, "ai"));
            s->term->write(s->rosp.ai ? "mode AI" : "mode LOCAL");
        }
        return 1;
    }
    int explicit = slash && !strcmp(cmd, "ai");
    int card_only = s->origins == STUDIO_CARD;
    if (!explicit && (slash || !*cmd || !card_only || !s->rosp.ai)) return 0;
    if (!card_only) s->term->write("ERR CARDKB2_ONLY");
    else {
        /* execute() split the terminal line at the first space. Restore it. */
        if (!explicit && cmd + strlen(cmd) < s->term->line + s->term->length)
            s->term->line[cmd - s->term->line + strlen(cmd)] = ' ';
        const char *error = rosp_request(&s->rosp, explicit ? args : cmd, s->now);
        s->term->write(error ? "ERR " : "AI pending");
        if (error) s->term->write(error);
    }
    return 1;
}

void studio_init(struct studio_s01 *s, struct terminal *term, struct rosp_io display)
{
    memset(s, 0, sizeof *s);
    s->display = display;
    s->term = term;
    rosp_init(&s->rosp, (struct rosp_io){s, wire, reset_tx, pairing, show, notice});
    term->studio = command;
    term->studio_ctx = s;
}

void studio_tick(struct studio_s01 *s, uint32_t now_ms)
{
    s->now = now_ms;
    rosp_tick(&s->rosp, now_ms);
}

void studio_key(struct studio_s01 *s, struct input_state *input, enum studio_source source,
                uint8_t key, int raw)
{
    if (source == STUDIO_CARD && rosp_card_key(&s->rosp, key, s->now)) return;
    if (!raw && (input->menu || key == 7 || key == 27 || key == 11)) {
        input_byte(input, s->term, key);
        return;
    }
    if (s->previous_source != (unsigned)source) s->term->cr = 0;
    s->previous_source = source;
    s->origins |= source;
    if (raw) terminal_feed(s->term, key);
    else input_byte(input, s->term, key);
    if (key == '\r' || key == '\n') s->origins = 0;
}
