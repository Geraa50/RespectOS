"""Bounded Studio SDK 0.3 smoke test, without WASI or device access."""
import wasmtime as w

from tools.hype import check_module


def validate(code: bytes) -> None:
    if not isinstance(code, bytes) or not 8 <= len(code) < 4096:
        raise ValueError('module size')
    config = w.Config()
    config.consume_fuel = True
    config.wasm_threads = False
    config.wasm_multi_memory = False
    config.wasm_memory64 = False
    engine = w.Engine(config)
    try:
        check_module(code, 64, studio=True)
        module = w.Module(engine, code)
        with w.Store(engine) as store, w.Linker(engine) as linker:
            store.set_limits(memory_size=65536, table_elements=64, tables=1, instances=1, memories=1)
            store.set_fuel(1_000_000)
            frames = calls = 0
            cleared = False

            def display_call():
                nonlocal calls
                calls += 1
                if calls > 256:
                    raise w.Trap('display operation limit')

            def clear(color):
                nonlocal cleared
                display_call()
                if not 0 <= color <= 65535:
                    raise w.Trap('invalid color')
                cleared = True
                return 0

            def present():
                nonlocal frames
                if not cleared:
                    raise w.Trap('present before clear')
                frames += 1
                if frames > 64:
                    raise w.Trap('frame limit')
                return 0

            def text(caller, row, ptr, length):
                display_call()
                if not (0 <= row <= 7 and 1 <= length <= 24 and ptr >= 0):
                    raise w.Trap('invalid text arguments')
                memory = caller.get('memory')
                if not isinstance(memory, w.Memory) or ptr + length > memory.data_len(caller):
                    raise w.Trap('invalid text range')
                if any(not 32 <= byte <= 126 for byte in memory.read(caller, ptr, ptr + length)):
                    raise w.Trap('invalid text bytes')
                return 0

            def number(row, value):
                display_call()
                if not 0 <= row <= 7:
                    raise w.Trap('invalid number row')
                return 0

            i32 = w.ValType.i32
            linker.define_func('respect', 'os_clear', w.FuncType([i32()], [i32()]), clear)
            linker.define_func('respect', 'os_present', w.FuncType([], [i32()]), present)
            linker.define_func('respect', 'os_text', w.FuncType([i32(), i32(), i32()], [i32()]),
                               text, access_caller=True)
            linker.define_func('respect', 'os_number', w.FuncType([i32(), i32()], [i32()]), number)
            exports = linker.instantiate(store, module).exports(store)
            if exports['app_start'](store) != 0:
                raise ValueError('start failed')
            if not frames:
                raise ValueError('no display output in app_start')
            for key in b'+-rx':
                if exports['app_event'](store, 1, key) != 0:
                    raise ValueError('event failed')
            exports['app_stop'](store)
    except (w.WasmtimeError, w.Trap) as exc:
        raise ValueError('invalid wasm or execution limit') from exc
