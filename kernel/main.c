#include "hal/early.h"

void kernel_main(early_marker report_entry)
{
    report_entry();
    for (;;) {}
}
