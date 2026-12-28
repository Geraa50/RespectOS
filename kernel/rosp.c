#include "rosp.h"
#include <string.h>

static int eq(const char *a, const char *b) { return !strcmp(a, b); }

static const char *after(const char *s, const char *prefix)
{
    while (*prefix) if (*s++ != *prefix++) return 0;
    return s;
}

static void copy(char *dst, const char *src)
{
    while ((*dst++ = *src++)) {}
}

static int body_ok(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    if (strlen(text) > ROSP_BODY_MAX) return 0;
    while (*p) {
        unsigned lead = *p++, cp = lead;
        if (lead >= 128) {
            if (lead < 0xc2 || lead > 0xf4) return 0;
            unsigned n = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
            unsigned min = n == 1 ? 128 : n == 2 ? 2048 : 65536;
            cp &= 0x7f >> (n + 1);
            while (n--) {
                if ((*p & 0xc0) != 0x80) return 0;
                cp = (cp << 6) | (*p++ & 63);
            }
            if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return 0;
        }
        if (cp < 32 || (cp >= 127 && cp <= 159)) return 0;
    }
    return 1;
}

static int digit(char c) { return c >= '0' && c <= '9'; }

static void send(struct rosp *r, const char *sid, uint32_t id, const char *type, const char *body)
{
    char frame[ROSP_FRAME_MAX], digits[11], *p = digits + sizeof digits;
    *--p = 0;
    do { *--p = '0' + id % 10; id /= 10; } while (id);
    frame[0] = ROSP_STX;
    unsigned n = 1;
    const char *fields[] = {ROSP_VERSION, sid, p, type, body};
    for (unsigned i = 0; i < sizeof fields / sizeof *fields; ++i) {
        if (i) frame[n++] = ' ';
        unsigned len = strlen(fields[i]);
        memcpy(frame + n, fields[i], len);
        n += len;
    }
    frame[n++] = ROSP_LF;
    r->io.send(r->io.ctx, frame, n);
}

static void mode(struct rosp *r)
{
    send(r, r->sid, 0, "HELLO", r->ai ? "mode AI" : "mode LOCAL");
}

void rosp_mode(struct rosp *r, int ai)
{
    if (!!ai == r->ai) return;
    r->ai = !!ai;
    if (*r->sid) mode(r);
}

void rosp_init(struct rosp *r, struct rosp_io io)
{
    memset(r, 0, sizeof *r);
    r->io = io;
    r->next_odd = 1;
}

void rosp_transport_reset(struct rosp *r)
{
    r->rx_state = ROSP_TEXT;
    r->rx_len = 0;
    if (r->io.reset_tx) r->io.reset_tx(r->io.ctx);
}

static void retry_status(struct rosp *r)
{
    struct rosp_job *j = &r->active;
    if (j->id & 1) send(r, r->sid, j->id, "AI_REQUEST", j->text);
    else send(r, r->sid, j->id, "AI_STATUS", "accepted");
}

static void finish(struct rosp *r, enum rosp_job_state state)
{
    r->active.state = state;
    r->last[r->active.id & 1] = r->active;
    r->active.state = ROSP_EMPTY;
}

static void try_display(struct rosp *r)
{
    if (r->active.state == ROSP_DISPLAY && r->pairing != ROSP_WAIT_KEY &&
        r->io.show(r->io.ctx, r->active.reply)) {
        send(r, r->sid, r->active.id, "AI_STATUS", "shown");
        finish(r, ROSP_SHOWN);
    }
}

static void expiry(struct rosp *r, uint32_t now)
{
    if (r->rx_state == ROSP_FRAME && now - r->rx_at >= ROSP_FRAME_MS)
        r->rx_state = ROSP_DISCARD;
    if ((r->pairing == ROSP_WAIT_KEY || r->pairing == ROSP_CONFIRMED) &&
        now - r->offered_at >= ROSP_PAIR_MS) {
        if (r->pairing == ROSP_WAIT_KEY) r->io.pair(r->io.ctx, 0);
        r->pairing = ROSP_EXPIRED;
        *r->code = 0;
        send(r, r->proposal, 0, "ERROR", "TIMEOUT");
    }
}

static void advance_job(struct rosp *r, uint32_t now)
{
    if (r->active.state == ROSP_EMPTY || now - r->attempt_at < ROSP_STATUS_MS) return;
    if (r->retries == ROSP_RETRIES) {
        send(r, r->sid, r->active.id, "ERROR", "TIMEOUT");
        finish(r, ROSP_FAILED);
        if (r->io.notice) r->io.notice(r->io.ctx, "TIMEOUT (outcome unknown)");
    } else {
        ++r->retries;
        r->attempt_at = now;
        retry_status(r);
    }
}

void rosp_tick(struct rosp *r, uint32_t now)
{
    expiry(r, now);
    advance_job(r, now);
    try_display(r);
}

int rosp_card_key(struct rosp *r, uint8_t key, uint32_t now)
{
    expiry(r, now);
    if (r->pairing != ROSP_WAIT_KEY) return 0;
    if (key == '\n' || key == '\r') {
        r->pairing = ROSP_CONFIRMED;
        r->io.pair(r->io.ctx, 0);
        send(r, r->proposal, 0, "HELLO", "confirm");
    }
    return 1;
}

const char *rosp_request(struct rosp *r, const char *text, uint32_t now)
{
    if (!*r->sid) return "NOT_PAIRED";
    if (!*text || !body_ok(text)) return "BAD_FRAME";
    if (r->active.state != ROSP_EMPTY) return "BUSY";
    if (!r->next_odd) return "STALE";
    r->active.id = r->next_odd;
    r->next_odd = r->next_odd == UINT32_MAX ? 0 : r->next_odd + 2;
    r->active.state = ROSP_REQUESTED;
    copy(r->active.text, text);
    *r->active.reply = 0;
    r->attempt_at = now;
    r->retries = 0;
    retry_status(r);
    return 0;
}

static const char *hello(struct rosp *r, const char *sid, const char *body, uint32_t now)
{
    int same = eq(sid, r->sid), proposed = eq(sid, r->proposal);
    const char *code = after(body, "offer ");
    if (code) {
        if (strlen(code) != ROSP_CODE_LEN) return "BAD_FRAME";
        for (unsigned i = 0; i < ROSP_CODE_LEN; ++i) if (!digit(code[i])) return "BAD_FRAME";
        if (same || (proposed && r->pairing == ROSP_EXPIRED)) return "STALE";
        if (r->pairing == ROSP_WAIT_KEY || r->pairing == ROSP_CONFIRMED) {
            if (!proposed) return "BUSY";
            if (!eq(code, r->code)) return "ID_CONFLICT";
        } else {
            if (!r->io.pair(r->io.ctx, code)) return "BUSY";
            copy(r->proposal, sid);
            copy(r->code, code);
            r->pairing = ROSP_WAIT_KEY;
            r->offered_at = now;
        }
        send(r, sid, 0, "HELLO", "ready");
        if (r->pairing == ROSP_CONFIRMED) send(r, sid, 0, "HELLO", "confirm");
    } else if (eq(body, "paired")) {
        if (!same) {
            if (!proposed || r->pairing != ROSP_CONFIRMED) return "NOT_PAIRED";
            rosp_transport_reset(r);
            if (r->active.state != ROSP_EMPTY && r->io.notice)
                r->io.notice(r->io.ctx, "New session (previous outcome unknown)");
            memset(&r->active, 0, sizeof r->active);
            memset(r->last, 0, sizeof r->last);
            r->next_odd = 1;
            copy(r->sid, sid);
            r->pairing = ROSP_NO_OFFER;
            *r->proposal = *r->code = 0;
        }
        send(r, sid, 0, "HELLO", "paired");
        mode(r);
    } else if (eq(body, "resume")) {
        if (!same) return "NOT_PAIRED";
        /* STX already restarted RX. Pending writes belong to the old transport. */
        rosp_transport_reset(r);
        send(r, sid, 0, "HELLO", "resumed");
        mode(r);
        if (r->active.state != ROSP_EMPTY && r->retries < ROSP_RETRIES) {
            ++r->retries;
            r->attempt_at = now;
            retry_status(r);
        }
    } else return "BAD_FRAME";
    return 0;
}

static const char *request(struct rosp *r, uint32_t id, const char *body, uint32_t now)
{
    if (!id || (id & 1) || !*body) return "BAD_FRAME";
    struct rosp_job *last = &r->last[0];
    struct rosp_job *j = &r->active;
    if (id == last->id) {
        if (!eq(last->text, body)) return "ID_CONFLICT";
        if (last->state != ROSP_SHOWN) return "STALE";
        send(r, r->sid, id, "AI_STATUS", "shown");
    } else if (id < last->id) return "STALE";
    else if (j->state != ROSP_EMPTY) {
        if (j->id == id) {
            if (!eq(j->text, body)) return "ID_CONFLICT";
            send(r, r->sid, id, "AI_STATUS", "accepted");
        } else if (!(j->id & 1) && id < j->id) return "STALE";
        else return "BUSY";
    } else {
        j->id = id;
        j->state = ROSP_ACCEPTED;
        copy(j->text, body);
        *j->reply = 0;
        r->retries = 0;
        r->attempt_at = now;
        retry_status(r);
    }
    return 0;
}

static const char *status(struct rosp *r, uint32_t id, const char *body, uint32_t now)
{
    const char *done = after(body, "done ");
    int accepted = eq(body, "accepted");
    if (!id || (!accepted && (!done || !*done)) || (accepted && !(id & 1))) return "BAD_FRAME";
    const struct rosp_job *last = &r->last[id & 1];
    if (last->id == id && last->state == ROSP_SHOWN) {
        if (done && !eq(done, last->reply)) return "ID_CONFLICT";
        if (done) send(r, r->sid, id, "AI_STATUS", "shown");
        return 0;
    }
    struct rosp_job *j = &r->active;
    if (j->state == ROSP_EMPTY || j->id != id) return "STALE";
    if (j->state == ROSP_DISPLAY) {
        if (done && !eq(done, j->reply)) return "ID_CONFLICT";
    } else if (done || j->state == ROSP_REQUESTED) {
        if (done) copy(j->reply, done);
        j->state = done ? ROSP_DISPLAY : ROSP_ACCEPTED;
        r->attempt_at = now;
        /* Do not replenish the retry budget as the job advances. */
    }
    try_display(r);
    return 0;
}

static void frame(struct rosp *r, char *line, uint32_t now)
{
    char *version = line, *sid = line;
    if (!after(line, "ROSP/")) return;
    sid += sizeof "ROSP/" - 1;
    if (!digit(*sid)) return;
    while (digit(*sid)) ++sid;
    if (*sid != ' ') return;
    *sid++ = 0;
    for (unsigned i = 0; i < ROSP_SID_LEN; ++i)
        if (!digit(sid[i]) && !(sid[i] >= 'a' && sid[i] <= 'f')) return;
    if (sid[ROSP_SID_LEN] != ' ') return;
    sid[ROSP_SID_LEN] = 0;
    char *num = sid + ROSP_SID_LEN + 1;
    uint32_t id = 0;
    if (!digit(*num) || (*num == '0' && digit(num[1]))) return;
    do {
        unsigned d = *num++ - '0';
        if (id > UINT32_MAX / 10u || (id == UINT32_MAX / 10u && d > UINT32_MAX % 10u)) return;
        id = id * 10u + d;
    } while (digit(*num));
    if (*num++ != ' ') return;
    char *type = num;
    while ((*num >= 'A' && *num <= 'Z') || *num == '_') ++num;
    if (num == type || (*num && *num != ' ')) return;
    char *body = num;
    if (*body) *body++ = 0;

    int same = eq(sid, r->sid);
    const char *error;
    if (eq(type, "ERROR")) {
        static const char *const codes[] = {"BAD_VERSION", "BAD_FRAME", "NOT_PAIRED", "BUSY",
                                           "ID_CONFLICT", "STALE", "TIMEOUT"};
        if (eq(version, ROSP_VERSION) && same && r->active.state != ROSP_EMPTY && r->active.id == id)
            for (unsigned i = 0; i < sizeof codes / sizeof *codes; ++i)
                if (eq(body, codes[i])) {
                    finish(r, ROSP_FAILED);
                    if (r->io.notice) r->io.notice(r->io.ctx, codes[i]);
                    break;
                }
        return;
    }
    if (!eq(version, ROSP_VERSION)) error = "BAD_VERSION";
    else if (!body_ok(body)) error = "BAD_FRAME";
    else if (eq(type, "HELLO")) error = id ? "BAD_FRAME" : hello(r, sid, body, now);
    else if (!same) error = "NOT_PAIRED";
    else if (eq(type, "AI_REQUEST")) error = request(r, id, body, now);
    else if (eq(type, "AI_STATUS")) error = status(r, id, body, now);
    else error = "BAD_FRAME";
    if (error) send(r, sid, id, "ERROR", error);
}

int rosp_usb(struct rosp *r, uint8_t byte, uint32_t now)
{
    expiry(r, now);
    if (byte == ROSP_STX) {
        r->rx_state = ROSP_FRAME;
        r->rx_len = 0;
        r->rx_at = now;
    } else if (r->rx_state == ROSP_TEXT) return 0;
    else if (byte == ROSP_LF) {
        int complete = r->rx_state == ROSP_FRAME;
        r->rx_state = ROSP_TEXT;
        if (complete) {
            r->rx[r->rx_len] = 0;
            frame(r, r->rx, now);
        }
    } else if (r->rx_state == ROSP_FRAME) {
        if (r->rx_len == ROSP_FRAME_MAX - 2) r->rx_state = ROSP_DISCARD;
        else r->rx[r->rx_len++] = byte ? byte : 1; /* Reject NUL without truncating the frame. */
    }
    return 1;
}
