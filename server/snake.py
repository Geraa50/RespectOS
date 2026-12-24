from pathlib import Path
import re

import wasmtime as w
from tools.hype import pack
from .calculator import compile_c, load_model


SDK = Path(__file__).resolve().parents[1] / 'sdk'


def build_game(prompt):
    from llama_cpp import LlamaGrammar
    grammar = LlamaGrammar.from_string('root ::= [4-9] | "1" [0-9] | "20"', verbose=False)
    reply = load_model().create_chat_completion(messages=[
        {'role': 'system', 'content': 'Return the requested initial X coordinate of the snake head. '
                                      'Use an integer 4 to 20. Default 8.'},
        {'role': 'user', 'content': prompt}], grammar=grammar, max_tokens=8, temperature=0)
    value = reply['choices'][0]['message']['content']
    if not re.fullmatch(r'[4-9]|1[0-9]|20', value):
        raise ValueError('invalid coordinate')
    header = (SDK / 'respect.h').read_text().removeprefix('#pragma once\n')
    game = (SDK / 'examples/snake.c').read_text().replace('#include "respect.h"', header)
    text = f'#define START_X {value}\n' + game
    code, flags, log = compile_c(text)
    blob = pack((SDK / 'examples/snake.json').read_bytes(), code)
    if len(blob) > 4096:
        raise ValueError('package too large')
    test_game(code, int(value))
    return text, blob, flags, int(value), reply.get('usage'), log + 'validation: snake package and frames passed\n'


def test_game(code, x):
    store = w.Store()
    module = w.Module(store.engine, code)
    frames = []

    def present(caller, offset):
        memory = caller.get('memory')
        if offset < 0 or offset + 480 > memory.data_len(caller):
            return -1
        frames.append(memory.read(caller, offset, offset + 480))
        return 0

    grid = w.Func(store, module.imports[0].type, present, access_caller=True)
    functions = w.Instance(store, module, [grid]).exports(store)
    if functions['app_start'](store) or functions['app_event'](store, 2, 0):
        raise ValueError('snake start failed')
    functions['app_stop'](store)
    if len(frames) != 2 or frames[0][210 + x] != 2 or frames[1][211 + x] != 2:
        raise ValueError('unexpected frames')
