#ifndef AEGIS_RING_H
#define AEGIS_RING_H

#include "types.h"

void ring_init(void);
ring_descriptor_t *ring_get_descriptor(ring_level_t level);
ring_level_t ring_get_current(void);
uint8_t ring_transition(ring_level_t from, ring_level_t to);
uint8_t ring_check_privilege(ring_level_t required);

capability_token_t ring_create_token(ring_level_t level, uint16_t perms);
uint8_t ring_validate_token(capability_token_t token);
uint8_t ring_token_has_perm(capability_token_t token, uint16_t perm_mask);

void ring_plant_canaries(void);
uint8_t ring_check_canaries(void);
uint8_t ring_check_canary(ring_level_t level);

#endif
