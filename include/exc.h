#ifndef AEGIS_EXC_H
#define AEGIS_EXC_H

#include "types.h"

void exc_init(void);
uint8_t exc_add_handler(exc_handler_fn_t handler,
                        ring_level_t min_ring,
                        uint8_t first_handler);
uint8_t exc_remove_handler(uint8_t index);
uint8_t exc_remove_handler_checked(uint8_t index, ring_level_t caller_ring);
exc_action_t exc_dispatch(exception_record_t *record);
exc_action_t exc_raise(exception_code_t code, ring_level_t ring,
                            uint16_t address, uint8_t info);
void __attribute__((noreturn)) exc_panic(exception_record_t *record);

void audit_init(void);
void audit_log(uint8_t code, uint8_t ring, uint8_t info);
uint8_t audit_read(uint8_t index, audit_entry_t *entry);
uint8_t audit_count(void);

#endif
