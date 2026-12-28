#pragma once
#include "hal/display.h"
#include "runtime/vm.h"

enum { SCREEN_TITLE_H = 15 };

void screen_color(unsigned index);
void screen_start(row_writer send);
void screen_mode(unsigned menu, unsigned russian);
void screen_command(const char *text);
void screen_output(const char *text);
void screen_flush(const char *input, unsigned length);
void screen_restore(void);
void screen_studio(const struct studio_frame *frame);
#ifdef RESPECT_STUDIO_S01
void screen_pair_code(const char *code);
#endif
