#include "vm.h"
#include "wasm3.h"
#include "m3_env.h"
#include <string.h>

static unsigned pending_color;
static IM3Environment env;
static IM3Runtime rt;
static IM3Module mod;
static IM3Function event, stop;
static struct studio_frame pending;
static int drew_studio, studio_mode;

static M3Result set_gas(void)
{
    return m3_SetResourceLimit(rt, c_m3Limit_GasUnits, studio_mode ? 1000000 : 10000000);
}

static m3ApiRawFunction(studio_clear)
{
    (void)runtime; (void)_ctx; (void)_mem;
    m3ApiReturnType(int32_t)
    m3ApiGetArg(uint32_t, color)
    if (color > UINT16_MAX) m3ApiTrap("invalid RGB565");
    memset(pending.rows, 0, sizeof pending.rows);
    pending.color = color;
    drew_studio = 1;
    m3ApiReturn(0);
}

static m3ApiRawFunction(studio_present)
{
    (void)_ctx; (void)_mem;
    m3ApiReturnType(int32_t)
    struct studio_frame *frame = m3_GetUserData(runtime);
    if (!drew_studio) m3ApiTrap("present before clear");
    pending.serial = frame->serial + 1;
    *frame = pending;
    m3ApiReturn(0);
}

static void write_row(unsigned row, const char *str, unsigned len)
{
    memset(pending.rows[row], 0, sizeof pending.rows[row]);
    memcpy(pending.rows[row], str, len);
}

static m3ApiRawFunction(studio_text)
{
    (void)runtime; (void)_ctx; (void)_mem;
    m3ApiReturnType(int32_t)
    m3ApiGetArg(uint32_t, row)
    m3ApiGetArg(uint32_t, offset)
    m3ApiGetArg(uint32_t, len)
    size_t size;
    const uint8_t *base = m3_GetMemory(mod, &size, 0);
    if (row >= STUDIO_ROWS || !len || len > STUDIO_COLS || !base ||
        offset > size || len > size - offset) m3ApiTrap("invalid text range");
    for (unsigned i = 0; i < len; ++i)
        if (base[offset + i] < 32 || base[offset + i] > 126) m3ApiTrap("invalid ASCII");
    write_row(row, (const char *)base + offset, len);
    m3ApiReturn(0);
}

static m3ApiRawFunction(studio_number)
{
    (void)runtime; (void)_ctx; (void)_mem;
    m3ApiReturnType(int32_t)
    m3ApiGetArg(uint32_t, row)
    m3ApiGetArg(int32_t, value)
    if (row >= STUDIO_ROWS) m3ApiTrap("invalid number row");
    char buf[11], *end = buf + sizeof buf, *p = end;
    uint32_t n = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
    do { *--p = '0' + n % 10; n /= 10; } while (n);
    if (value < 0) *--p = '-';
    write_row(row, p, (unsigned)(end - p));
    m3ApiReturn(0);
}

static m3ApiRawFunction(grid_present)
{
    m3ApiReturnType(int32_t)
    m3ApiGetArg(uint32_t, offset)
    struct grid_frame *grid = m3_GetUserData(runtime);
    size_t size;
    uint8_t *base = m3_GetMemory(mod, &size, 0);
    if (!base || offset > size || size - offset < sizeof grid->cells) m3ApiReturn(-1);
    memcpy(grid->cells, base + offset, sizeof grid->cells);
    ++grid->serial;
    m3ApiReturn(0);
}

static m3ApiRawFunction(clear)
{
    m3ApiReturnType(int32_t)
    m3ApiGetArg(uint32_t, color)
    if (color > 65535) m3ApiReturn(-1);
    pending_color = color;
    m3ApiReturn(0);
}

static m3ApiRawFunction(present)
{
    m3ApiReturnType(int32_t)
    struct frame_result *f = m3_GetUserData(runtime);
    f->color = pending_color;
    ++f->count;
    m3ApiReturn(0);
}

static int abi(IM3Function fn, unsigned args, unsigned results)
{
    if (m3_GetArgCount(fn) != args || m3_GetRetCount(fn) != results) return 0;
    for (unsigned i = 0; i < args; ++i)
        if (m3_GetArgType(fn, i) != c_m3Type_i32) return 0;
    return !results || m3_GetRetType(fn, 0) == c_m3Type_i32;
}

#define TRY(call) do { error = (call); if (error) goto done; } while (0)
const char *vm_run(const uint8_t *code, unsigned length, unsigned value,
                   struct frame_result *frames)
{
    return vm_event(code, length, 1, value, frames);
}

enum profile { CALC, GRID, PROBE, STUDIO };

struct cursor { const uint8_t *p, *end; };

static int read_leb32(struct cursor *s, uint32_t *value)
{
    *value = 0;
    for (unsigned i = 0; i < 5 && s->p != s->end; ++i) {
        unsigned b = *s->p++;
        if (i == 4 && b > 15) return 0;
        *value |= (b & 127u) << (7 * i);
        if (b < 128) return 1;
    }
    return 0;
}

static int name(struct cursor *s, const char *const *names, unsigned n)
{
    uint32_t len;
    if (!read_leb32(s, &len) || len > (size_t)(s->end - s->p)) return -1;
    const uint8_t *p = s->p;
    s->p += len;
    for (unsigned i = 0; i < n; ++i)
        if (len == strlen(names[i]) && !memcmp(p, names[i], len)) return (int)i;
    return -1;
}

static const char *const studio_imports[] = {"os_clear", "os_present", "os_text", "os_number"};

/* Check the profile before instantiation, including unused imports. */
static int studio_sections(const uint8_t *code, unsigned len, unsigned *imports)
{
    static const char *const modules[] = {"respect"};
    static const char *const exports[] = {"app_start", "app_event", "app_stop", "memory"};
    if (len < 8 || len > 4096 || memcmp(code, "\0asm\1\0\0\0", 8)) return 0;
    struct cursor s = {code + 8, code + len};
    unsigned seen = 0, order = 0;
    *imports = 0;
    while (s.p != s.end) {
        unsigned id = *s.p++;
        uint32_t bytes, count, index;
        if (!read_leb32(&s, &bytes) || bytes > (size_t)(s.end - s.p)) return 0;
        struct cursor part = {s.p, s.p + bytes};
        s.p = part.end;
        if (!id) continue;
        if (id > 12 || id == 4 || id == 8 || id == 9) return 0;
        unsigned rank = id == 12 ? 10 : id >= 10 ? id + 1 : id;
        if (rank <= order) return 0;
        order = rank;
        seen |= 1u << id;
        if (id == 5) {
            uint32_t flags, min, max;
            if (!read_leb32(&part, &count) || count != 1 || !read_leb32(&part, &flags) || flags != 1 ||
                !read_leb32(&part, &min) || !read_leb32(&part, &max) || min > max || max != 1 ||
                part.p != part.end) return 0;
        } else if (id == 2 || id == 7) {
            unsigned mask = 0;
            if (!read_leb32(&part, &count) || count > 4) return 0;
            for (unsigned i = 0; i < count; ++i) {
                if (id == 2 && name(&part, modules, 1) < 0) return 0;
                int n = name(&part, id == 2 ? studio_imports : exports, 4);
                if (n < 0 || (mask & (1u << n)) || part.p == part.end ||
                    *part.p++ != (id == 7 && n == 3 ? 2 : 0) || !read_leb32(&part, &index)) return 0;
                if (id == 7 && (n == 3 ? index != 0 : index < *imports)) return 0;
                mask |= 1u << n;
            }
            if (part.p != part.end || (id == 2 ? (mask & 3) != 3 : mask != 15)) return 0;
            if (id == 2) *imports = count;
        }
    }
    return (seen & 0xa4) == 0xa4; /* import, memory, export */
}

static void release(void)
{
    if (rt) m3_FreeRuntime(rt);
    if (env) m3_FreeEnvironment(env);
    rt = NULL;
    env = NULL;
    mod = NULL;
}

static M3Result open_app(const uint8_t *code, unsigned length, enum profile profile, void *data)
{
    if (rt) return "busy";
    unsigned imports = profile == CALC ? 0 : profile == GRID ? 1 : 2;
    if (profile == STUDIO && !studio_sections(code, length, &imports)) return "studio profile";
    studio_mode = profile == STUDIO;
    pending_color = 0;
    env = m3_NewEnvironment();
    if (!env) return "environment";
    rt = m3_NewRuntime(env, 2048, data);
    IM3Function start;
    M3Result error = "runtime";
    int32_t result;
    if (!rt) goto done;
    TRY(m3_SetResourceLimit(rt, c_m3Limit_MemoryBytes, 65536));
    TRY(set_gas());
    TRY(m3_ParseModule(env, &mod, code, length));
    if (mod->numFuncImports != imports || mod->startFunction >= 0) {
        m3_FreeModule(mod);
        error = "imports/start";
        goto done;
    }
    TRY(m3_LoadModule(rt, mod));
    if (profile == GRID) {
        TRY(m3_LinkRawFunction(mod, "respect", "os_grid", "i(i)", grid_present));
    } else if (profile == PROBE) {
        TRY(m3_LinkRawFunction(mod, "respect", "os_clear", "i(i)", clear));
        TRY(m3_LinkRawFunction(mod, "respect", "os_present", "i()", present));
    } else if (profile == STUDIO) {
        static const char *const sig[] = {"i(i)", "i()", "i(iii)", "i(ii)"};
        static const M3RawCall calls[] = {studio_clear, studio_present, studio_text, studio_number};
        for (unsigned i = 0; i < 4; ++i) {
            error = m3_LinkRawFunction(mod, "respect", studio_imports[i], sig[i], calls[i]);
            if (error && (i < 2 || error != m3Err_functionLookupFailed)) goto done;
        }
        TRY(m3_CompileModule(mod));
        pending = (struct studio_frame){0};
        drew_studio = 0;
    }
    TRY(m3_FindFunction(&start, rt, "app_start"));
    TRY(m3_FindFunction(&event, rt, "app_event"));
    TRY(m3_FindFunction(&stop, rt, "app_stop"));
    if (!abi(start, 0, 1) || !abi(event, 2, 1) || !abi(stop, 0, 0)) {
        error = "ABI";
        goto done;
    }
    TRY(m3_CallV(start));
    TRY(m3_GetResultsV(start, &result));
    if (result || (profile == STUDIO && !((struct studio_frame *)data)->serial)) error = "start";
done:
    if (error) release();
    return error;
}

int vm_studio(const uint8_t *code, unsigned length, struct studio_frame *frame)
{
    if (rt) return 0;
    *frame = (struct studio_frame){0};
    return !open_app(code, length, STUDIO, frame);
}

int vm_close(void)
{
    int ok = rt && !set_gas() && !m3_CallV(stop);
    release();
    return ok;
}

const char *vm_event(const uint8_t *code, unsigned length, unsigned type,
                     unsigned value, struct frame_result *frames)
{
    *frames = (struct frame_result){0};
    int calculator = type != 1;
    M3Result error = open_app(code, length, calculator ? CALC : PROBE, frames);
    if (error) return error;
    int32_t result;
    TRY(m3_CallV(event, type, value));
    TRY(m3_GetResultsV(event, &result));
    if (calculator) {
        frames->answer = result;
        result = result == INT32_MIN;
    }
    if (result || (!calculator && !frames->count)) error = "application";
done:
    if (error) release();
    else if (!vm_close()) error = "stop";
    return error;
}

int vm_play(const uint8_t *code, unsigned length, struct grid_frame *grid)
{
    grid->serial = 0;
    if (open_app(code, length, GRID, grid)) return 0;
    if (grid->serial) return 1;
    release();
    return 0;
}

int vm_step(unsigned type, unsigned value)
{
    int32_t result;
    if (!rt || set_gas() ||
        m3_CallV(event, type, value) || m3_GetResultsV(event, &result) || result) {
        release();
        return 0;
    }
    return 1;
}
