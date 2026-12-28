#pragma once
#include "vm.h"

#ifdef RESPECT_STORAGE
struct flash;
#endif

void vm_init(void);
struct vm_usage {
    unsigned capacity, live, blocks, peak, available, largest, reclaimed;
};
struct vm_usage vm_usage(void);
enum slot { PROBE_SLOT, CALC_SLOT, SNAKE_SLOT, SLOT_COUNT };
struct installed_app { uint8_t digest[32]; unsigned bytes, revision; };
const struct installed_app *package_info(enum slot slot);
enum { STUDIO_ID_MAX = 48, STUDIO_SLOTS = 2 };
struct studio_app { char id[STUDIO_ID_MAX + 1]; struct installed_app info; };
const struct studio_app *package_studio_info(unsigned index);
int studio_id_valid(const char *id);
int studio_open(const char *id, struct studio_frame *frame);
int studio_key_event(unsigned ascii);
int studio_close(void);
int game_open(struct grid_frame *grid);
int game_close(void);
int calculate(unsigned op, unsigned operands, int32_t *answer);
unsigned vm_cleanup(void);
int package_command(const char *cmd, const char *args, struct frame_result *result);
int package_offer_pending(void);
#ifdef RESPECT_STORAGE
void package_storage(const struct flash *flash);
int package_restore(enum slot slot);
#endif
