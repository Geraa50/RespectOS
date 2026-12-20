#pragma once
#include "terminal.h"

enum action { NONE, MENU, BACK, LAYOUT };
struct key_state { uint8_t stable, debounce, held; };
struct input_state { unsigned menu, russian; };

enum action key_tick(struct key_state *key, int pressed, enum action tap);
void input_action(struct input_state *state, enum action action);
void input_byte(struct input_state *state, struct terminal *term, uint8_t c);
