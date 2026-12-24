#ifndef HAL_CARDKB2_H
#define HAL_CARDKB2_H

/* cycles_per_us must be the current CPU frequency rounded up, in MHz. */
void cardkb2_init(unsigned cycles_per_us);
/* Returns -1 on bus error, 0 when empty, or a byte in 1..255. */
int cardkb2_read(void);

#endif
