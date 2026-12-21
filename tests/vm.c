#include <stdio.h>
#include "runtime/vm.h"

int main(int argc, char **argv)
{
    uint8_t data[4096];
    FILE *f = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 1;
    unsigned n = fread(data, 1, sizeof data, f);
    fclose(f);
    struct frame_result frames;
    if (!vm_run(data, 7, 0, &frames)) return 2;
    for (unsigned i = 1; i <= 10; ++i) {
        const char *error = vm_run(data, n, i * 1234, &frames);
        if (error) { puts(error); return 3; }
        if (frames.count != 2 || frames.color != i * 1234) return 4;
    }
    f = fopen("build/snake.wasm", "rb");
    if (!f) return 5;
    n = fread(data, 1, sizeof data, f);
    fclose(f);
    struct grid_frame grid;
    if (!vm_play(data, n, &grid) || grid.cells[7][8] != 2) return 6;
    for (unsigned i = 0; i < 4; ++i) if (!vm_step(2, 0)) return 7;
    if (grid.cells[7][12] != 2 || grid.cells[15][0] != 5) return 8;
    if (!vm_step(3, 'a') || !vm_step(2, 0) || grid.cells[6][12] != 2) return 9;
    if (!vm_step(3, 'r') || grid.cells[7][8] != 2 || !vm_close()) return 10;
    return 0;
}
