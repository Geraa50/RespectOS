#ifndef HAL_CARDKB2_H
#define HAL_CARDKB2_H

/* cycles_per_us must be the current CPU frequency rounded up, in MHz. */
void cardkb2_init(unsigned cycles_per_us);
#ifdef RESPECT_STUDIO_S01
enum cardkb2_error {
    CARDKB2_ERR_INIT = -1,
    CARDKB2_ERR_SCL = -2,
    CARDKB2_ERR_SDA = -3,
    CARDKB2_ERR_NACK = -4,
    CARDKB2_ERR_RELEASE = -5,
    CARDKB2_ERR_STOP = -6,
};

enum cardkb2_clear_result {
    CARDKB2_CLEAR_SKIPPED,
    CARDKB2_CLEAR_FAILED,
    CARDKB2_CLEAR_DONE,
};

/* For the dedicated Grove bus only, after a repeated pre-START SDA error. */
enum cardkb2_clear_result cardkb2_bus_clear(void);
#endif

/* Returns a negative error (-1 outside S01), 0 when empty, or 1..255. */
int cardkb2_read(void);

#endif
