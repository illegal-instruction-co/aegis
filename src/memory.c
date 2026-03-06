#include "../include/aegis.h"

uint8_t memory_check_bounds(uint16_t addr, ring_level_t ring)
{
    ring_descriptor_t *desc = ring_get_descriptor(ring);
    if (!desc)
        return 1;

    if (addr < desc->stack_top || addr > desc->stack_base)
        return 1;

    return 0;
}

uint8_t memory_check_access(uint16_t addr, ring_level_t accessor_ring)
{

    for (uint8_t i = 0; i < AEGIS_RING_COUNT; i++) {
        ring_descriptor_t *desc = ring_get_descriptor(i);
        if (!desc) continue;

        if (addr >= desc->stack_top && addr <= desc->stack_base) {


            if (accessor_ring > i) {
                exc_raise(EXCEPTION_ACCESS_VIOLATION,
                          accessor_ring, addr, i);
                return 1;
            }
            return 0;
        }
    }


    return 0;
}

uint16_t memory_get_free(void)
{
    extern uint8_t __heap_start;
    uint16_t heap_start = (uint16_t)&__heap_start;


    ring_descriptor_t *lowest = ring_get_descriptor(RING_USER);
    if (!lowest)
        return 0;

    uint16_t stack_bottom = lowest->stack_top;
    if (stack_bottom <= heap_start)
        return 0;

    return stack_bottom - heap_start;
}

void memory_init(void)
{
    ring_plant_canaries();
}

uint8_t memory_integrity_check(void)
{
    return ring_check_canaries();
}
