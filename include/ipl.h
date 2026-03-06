#ifndef AEGIS_IPL_H
#define AEGIS_IPL_H

#include "types.h"

void ipl_init(void);
ipl_t ipl_current(void);
ipl_t ipl_raise(ipl_t new_ipl);
ipl_t ipl_lower(ipl_t new_ipl);
uint8_t ipl_check(ipl_t max_ipl);
void ipl_apply_hardware(void);

#endif
