import unittest

from wasmtime import wat2wasm

from server.app_validation import validate


CLEAR = '(drop (call $clear (i32.const 0)))'
PRESENT = '(drop (call $present))'
TEXT = '(import "respect" "os_text" (func $text (param i32 i32 i32) (result i32)))'
NUMBER = '(import "respect" "os_number" (func $number (param i32 i32) (result i32)))'


def module(*, imports='', draw='', start=None, event='', extra='', memory='1 1'):
    return bytes(wat2wasm(f'''(module
      (import "respect" "os_clear" (func $clear (param i32) (result i32)))
      (import "respect" "os_present" (func $present (result i32)))
      {imports}
      (memory (export "memory") {memory})
      (data (i32.const 0) " ")
      (data (i32.const 65512) " !abcdefghijklmnopqrstu~")
      (data (i32.const 100) "\\1f\\7f\\80\\00")
      (func (export "app_start") (result i32)
        {CLEAR + draw + PRESENT if start is None else start} i32.const 0)
      (func (export "app_event") (param i32 i32) (result i32) {event} i32.const 0)
      (func (export "app_stop"))
      {extra})'''))


def text(row, ptr, length):
    return f'(if (call $text (i32.const {row}) (i32.const {ptr}) (i32.const {length})) (then unreachable))'


def number(row, value):
    return f'(if (call $number (i32.const {row}) (i32.const {value})) (then unreachable))'


class ValidationTests(unittest.TestCase):
    def test_optional_display_imports_and_bounds(self):
        validate(module())
        validate(module(imports=TEXT, draw=text(0, 0, 1) + text(7, 65512, 24)))
        validate(module(imports=NUMBER, draw=number(0, -2147483648) + number(7, 2147483647)))
        validate(module(imports=TEXT + NUMBER, draw=text(7, 65512, 24) + number(0, 0)))

    def test_text_traps(self):
        for args in ((8, 65512, 1), (-1, 65512, 1), (0, 65512, 0), (0, 65512, 25),
                     (0, 65512, -1), (0, 65535, 2), (0, 65536, 1), (0, -1, 1),
                     *((0, p, 1) for p in range(100, 104))):
            with self.subTest(args=args), self.assertRaises(ValueError):
                validate(module(imports=TEXT, draw=text(*args)))

    def test_number_traps(self):
        for row in (-1, 8):
            with self.subTest(row=row), self.assertRaises(ValueError):
                validate(module(imports=NUMBER, draw=number(row, 0)))

    def test_present_requires_first_clear(self):
        with self.assertRaises(ValueError) as error:
            validate(module(start=PRESENT + CLEAR + PRESENT))
        self.assertIn('present before clear', str(error.exception.__cause__))
        validate(module(start=CLEAR + PRESENT + PRESENT, event=PRESENT))

    def test_abi_and_execution_restrictions(self):
        for kwargs in (
            dict(imports=TEXT.replace('param i32 i32 i32', 'param i32 i64 i32')),
            dict(imports=TEXT.replace('"respect"', '"wasi_snapshot_preview1"')),
            dict(imports=TEXT + TEXT.replace('$text', '$duplicate')),
            dict(memory='1'), dict(memory='1 2'),
            dict(start=CLEAR, event=PRESENT), dict(start=PRESENT, event=CLEAR), dict(start=PRESENT + CLEAR),
            dict(extra='(func $on_load) (start $on_load)'),
            dict(extra='(func (export "extra"))'),
            dict(event='(loop $forever (br $forever))'),
        ):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                validate(module(**kwargs))

    def test_keyboard_smoke_calls_ascii_keys_but_not_shell_exit(self):
        event = '''(if (i32.ne (local.get 0) (i32.const 1)) (then unreachable))
                   (if (i32.eq (local.get 1) (i32.const 113)) (then unreachable))'''
        validate(module(event=event))
        for key in b'+-rx':
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(module(event=f'(if (i32.eq (local.get 1) (i32.const {key})) '
                                      '(then (return (i32.const -1))))'))
