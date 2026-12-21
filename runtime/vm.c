#include "vm.h"
#include "wasm3.h"
#include "m3_env.h"
#include <string.h>

static unsigned pending_color;
static IM3Environment env;
static IM3Runtime rt;
static IM3Module mod;
static IM3Function event, stop;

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

enum profile { CALC, GRID, PROBE };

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
    pending_color = 0;
    env = m3_NewEnvironment();
    if (!env) return "environment";
    rt = m3_NewRuntime(env, 2048, data);
    IM3Function start;
    M3Result error = "runtime";
    int32_t result;
    if (!rt) goto done;
    TRY(m3_SetResourceLimit(rt, c_m3Limit_MemoryBytes, 65536));
    TRY(m3_SetResourceLimit(rt, c_m3Limit_GasUnits, 10000000));
    TRY(m3_ParseModule(env, &mod, code, length));
    unsigned imports = profile == CALC ? 0 : profile == GRID ? 1 : 2;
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
    if (result) error = "start";
done:
    if (error) release();
    return error;
}

int vm_close(void)
{
    int ok = rt && !m3_SetResourceLimit(rt, c_m3Limit_GasUnits, 10000000) && !m3_CallV(stop);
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
    if (!rt || m3_SetResourceLimit(rt, c_m3Limit_GasUnits, 10000000) ||
        m3_CallV(event, type, value) || m3_GetResultsV(event, &result) || result) {
        release();
        return 0;
    }
    return 1;
}
