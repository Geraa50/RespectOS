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
    return 0;
}
