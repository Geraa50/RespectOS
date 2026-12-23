#pragma once
#include "hal/display.h"
#include "runtime/vm.h"

void grid_render(row_writer send, const struct grid_frame *frame, int first_frame);
