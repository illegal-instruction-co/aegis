#ifndef AEGIS_GATE_H
#define AEGIS_GATE_H

#include "types.h"

void gate_init(void);
uint8_t gate_register(ring_level_t src, ring_level_t dst,
                      gate_entry_t entry, uint16_t required_perms);
uint8_t gate_call(uint8_t gate_index, capability_token_t caller_token);
uint8_t gate_find(ring_level_t src, ring_level_t dst);
gate_descriptor_t *gate_get(uint8_t index);

#endif
