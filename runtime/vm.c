#include "vm.h"
#include "wasm3.h"
#include "m3_env.h"

static unsigned pending_color;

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

const char *vm_event(const uint8_t *code, unsigned length, unsigned type,
                     unsigned value, struct frame_result *frames)
{
    int calculator = type != 1;
    *frames = (struct frame_result){0};
    pending_color = 0;
    IM3Environment env = m3_NewEnvironment();
    if (!env) return "environment";
    IM3Runtime rt = m3_NewRuntime(env, 2048, frames);
    IM3Module mod = 0;
    IM3Function start, event, stop;
    M3Result error = "runtime";
    int32_t result;
    if (!rt) goto done;
    TRY(m3_SetResourceLimit(rt, c_m3Limit_MemoryBytes, 65536));
    TRY(m3_SetResourceLimit(rt, c_m3Limit_GasUnits, 10000000));
    TRY(m3_ParseModule(env, &mod, code, length));
    if (mod->numFuncImports != (calculator ? 0u : 2u) || mod->startFunction >= 0) {
        m3_FreeModule(mod);
        error = "imports/start";
        goto done;
    }
    TRY(m3_LoadModule(rt, mod));
    if (!calculator) {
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
    if (!result) {
        TRY(m3_CallV(event, type, value));
        TRY(m3_GetResultsV(event, &result));
        if (calculator) {
            frames->answer = result;
            result = result == INT32_MIN;
        }
    }
    TRY(m3_CallV(stop));
    if (result || (!calculator && !frames->count)) error = "application";
done:
    if (rt) m3_FreeRuntime(rt);
    m3_FreeEnvironment(env);
    return error;
}
