#include "../include/aegis.h"

static exc_entry_t exc_chain[AEGIS_MAX_EXC_HANDLERS];
static uint8_t exc_handler_count = 0;

extern system_state_t g_system_state;

void exc_init(void)
{
    for (uint8_t i = 0; i < AEGIS_MAX_EXC_HANDLERS; i++) {
        exc_chain[i].active   = 0;
        exc_chain[i].handler  = (exc_handler_fn_t)0;
        exc_chain[i].priority = 0xFF;
        exc_chain[i].min_ring = RING_USER;
    }
    exc_handler_count = 0;
}

uint8_t exc_add_handler(exc_handler_fn_t handler,
                        ring_level_t min_ring,
                        uint8_t first_handler)
{
    if (exc_handler_count >= AEGIS_MAX_EXC_HANDLERS)
        return 0xFF;

    uint8_t slot = 0xFF;
    for (uint8_t i = 0; i < AEGIS_MAX_EXC_HANDLERS; i++) {
        if (!exc_chain[i].active) {
            slot = i;
            break;
        }
    }
    if (slot == 0xFF)
        return 0xFF;

    exc_chain[slot].handler  = handler;
    exc_chain[slot].min_ring = min_ring;
    exc_chain[slot].active   = 1;

    if (first_handler) {
        for (uint8_t i = 0; i < AEGIS_MAX_EXC_HANDLERS; i++) {
            if (i != slot && exc_chain[i].active) {
                exc_chain[i].priority++;
            }
        }
        exc_chain[slot].priority = 0;
    } else {
        exc_chain[slot].priority = exc_handler_count;
    }

    exc_handler_count++;
    return slot;
}

uint8_t exc_remove_handler(uint8_t index)
{
    if (index >= AEGIS_MAX_EXC_HANDLERS)
        return 1;
    if (!exc_chain[index].active)
        return 1;

    uint8_t removed_prio = exc_chain[index].priority;
    exc_chain[index].active   = 0;
    exc_chain[index].handler  = (exc_handler_fn_t)0;
    exc_chain[index].priority = 0xFF;
    exc_handler_count--;

    for (uint8_t i = 0; i < AEGIS_MAX_EXC_HANDLERS; i++) {
        if (exc_chain[i].active && exc_chain[i].priority > removed_prio)
            exc_chain[i].priority--;
    }
    return 0;
}

uint8_t exc_remove_handler_checked(uint8_t index, ring_level_t caller_ring)
{
    if (index >= AEGIS_MAX_EXC_HANDLERS)
        return 1;
    if (!exc_chain[index].active)
        return 1;

    if (exc_chain[index].min_ring < caller_ring)
        return 1;

    uint8_t removed_prio = exc_chain[index].priority;
    exc_chain[index].active   = 0;
    exc_chain[index].handler  = (exc_handler_fn_t)0;
    exc_chain[index].priority = 0xFF;
    exc_handler_count--;

    for (uint8_t i = 0; i < AEGIS_MAX_EXC_HANDLERS; i++) {
        if (exc_chain[i].active && exc_chain[i].priority > removed_prio)
            exc_chain[i].priority--;
    }
    return 0;
}

exc_action_t exc_dispatch(exception_record_t *record)
{
    if (g_system_state.in_exception) {
        exception_record_t df;
        df.code    = EXCEPTION_DOUBLE_FAULT;
        df.ring    = record->ring;
        df.address = record->address;
        df.info    = record->code;
        exc_panic(&df);
    }

    g_system_state.in_exception = 1;

    audit_log(record->code, record->ring, record->info);

    for (uint8_t p = 0; p < AEGIS_MAX_EXC_HANDLERS; p++) {
        for (uint8_t i = 0; i < AEGIS_MAX_EXC_HANDLERS; i++) {
            if (!exc_chain[i].active)
                continue;
            if (exc_chain[i].priority != p)
                continue;

            if (record->ring < exc_chain[i].min_ring)
                continue;

            exc_action_t disp = exc_chain[i].handler(record);

            if (disp == EXC_RESUME) {
                g_system_state.in_exception = 0;
                return EXC_RESUME;
            }
            if (disp == EXC_HALT) {
                exc_panic(record);
            }

        }
    }

    g_system_state.in_exception = 0;
    exc_panic(record);

    return EXC_HALT;
}

exc_action_t exc_raise(exception_code_t code, ring_level_t ring,
                            uint16_t address, uint8_t info)
{
    exception_record_t record;
    record.code    = code;
    record.ring    = ring;
    record.address = address;
    record.info    = info;

    return exc_dispatch(&record);
}

void __attribute__((noreturn)) exc_panic(exception_record_t *record)
{
    g_system_state.panic = 1;

    bsp_disable_interrupts();

    bsp_panic_blink(record->code);
}

void audit_init(void)
{
    bsp_eeprom_write(AEGIS_AUDIT_HDR_ADDR, 0);
    bsp_eeprom_write(AEGIS_AUDIT_HDR_ADDR + 1, 0);
}

void audit_log(uint8_t code, uint8_t ring, uint8_t info)
{
    uint8_t head = bsp_eeprom_read(AEGIS_AUDIT_HDR_ADDR);
    uint8_t count = bsp_eeprom_read(AEGIS_AUDIT_HDR_ADDR + 1);

    uint8_t idx;
    if (count < AEGIS_AUDIT_MAX) {
        idx = count;
        count++;
    } else {
        idx = head;
        head = (head + 1) % AEGIS_AUDIT_MAX;
    }

    uint16_t addr = AEGIS_AUDIT_DATA_ADDR + (uint16_t)idx * AEGIS_AUDIT_ENTRY_SIZE;
    bsp_eeprom_write(addr + 0, code);
    bsp_eeprom_write(addr + 1, ring);
    bsp_eeprom_write(addr + 2, info);
    bsp_eeprom_write(addr + 3, (uint8_t)(task_get_ticks() & 0xFF));

    bsp_eeprom_write(AEGIS_AUDIT_HDR_ADDR, head);
    bsp_eeprom_write(AEGIS_AUDIT_HDR_ADDR + 1, count);
}

uint8_t audit_read(uint8_t index, audit_entry_t *entry)
{
    uint8_t head = bsp_eeprom_read(AEGIS_AUDIT_HDR_ADDR);
    uint8_t count = bsp_eeprom_read(AEGIS_AUDIT_HDR_ADDR + 1);
    if (index >= count)
        return 0;

    uint8_t real_idx = (head + index) % AEGIS_AUDIT_MAX;
    uint16_t addr = AEGIS_AUDIT_DATA_ADDR + (uint16_t)real_idx * AEGIS_AUDIT_ENTRY_SIZE;
    entry->code    = bsp_eeprom_read(addr + 0);
    entry->ring    = bsp_eeprom_read(addr + 1);
    entry->info    = bsp_eeprom_read(addr + 2);
    entry->tick_lo = bsp_eeprom_read(addr + 3);
    return 1;
}

uint8_t audit_count(void)
{
    uint8_t count = bsp_eeprom_read(AEGIS_AUDIT_HDR_ADDR + 1);
    if (count > AEGIS_AUDIT_MAX)
        return AEGIS_AUDIT_MAX;
    return count;
}
