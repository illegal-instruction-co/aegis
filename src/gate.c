#include "../include/aegis.h"

static gate_descriptor_t gate_table[AEGIS_MAX_GATES];
static uint8_t gate_count = 0;

extern system_state_t g_system_state;

void gate_init(void)
{
    for (uint8_t i = 0; i < AEGIS_MAX_GATES; i++) {
        gate_table[i].active = 0;
        gate_table[i].src_ring = 0;
        gate_table[i].dst_ring = 0;
        gate_table[i].entry_point = (gate_entry_t)0;
        gate_table[i].required_perms = 0;
    }
    gate_count = 0;
}

uint8_t gate_register(ring_level_t src, ring_level_t dst,
                      gate_entry_t entry, uint16_t required_perms)
{
    if (gate_count >= AEGIS_MAX_GATES)
        return 0xFF;

    if (src >= AEGIS_RING_COUNT || dst >= AEGIS_RING_COUNT)
        return 0xFF;


    if (dst > src)
        return 0xFF;

    if (entry == (gate_entry_t)0)
        return 0xFF;

    uint8_t idx = gate_count;
    gate_table[idx].src_ring       = src;
    gate_table[idx].dst_ring       = dst;
    gate_table[idx].entry_point    = entry;
    gate_table[idx].required_perms = required_perms;
    gate_table[idx].active         = 1;
    gate_count++;

    return idx;
}

uint8_t gate_call(uint8_t gate_index, capability_token_t caller_token)
{

    if (gate_index >= AEGIS_MAX_GATES)
        return SYSCALL_ERR_GATE;

    gate_descriptor_t *gate = &gate_table[gate_index];


    if (!gate->active)
        return SYSCALL_ERR_GATE;


    if (!ring_validate_token(caller_token)) {
        exc_raise(EXCEPTION_TOKEN_TAMPERED, g_system_state.current_ring, 0, gate_index);
        return SYSCALL_ERR_PERMISSION;
    }

    ring_level_t caller_ring = TOKEN_GET_RING(caller_token);


    if (caller_ring != gate->src_ring) {
        exc_raise(EXCEPTION_GATE_VIOLATION, caller_ring, 0, gate_index);
        return SYSCALL_ERR_RING;
    }


    if (gate->required_perms != 0) {
        if (!ring_token_has_perm(caller_token, gate->required_perms)) {
            exc_raise(EXCEPTION_PRIVILEGE_VIOLATION, caller_ring, 0, gate_index);
            return SYSCALL_ERR_PERMISSION;
        }
    }


    ipl_t saved_ipl = g_system_state.current_ipl;
    g_system_state.current_ipl = IPL_SCHED;
    ipl_apply_hardware();


    ring_level_t saved_ring = g_system_state.current_ring;
    g_system_state.current_ring = gate->dst_ring;


    g_system_state.current_ipl = saved_ipl;
    ipl_apply_hardware();


    gate->entry_point();


    g_system_state.current_ipl = IPL_SCHED;
    ipl_apply_hardware();


    g_system_state.current_ring = saved_ring;


    g_system_state.current_ipl = saved_ipl;
    ipl_apply_hardware();

    return SYSCALL_SUCCESS;
}

uint8_t gate_find(ring_level_t src, ring_level_t dst)
{
    for (uint8_t i = 0; i < gate_count; i++) {
        if (gate_table[i].active &&
            gate_table[i].src_ring == src &&
            gate_table[i].dst_ring == dst) {
            return i;
        }
    }
    return 0xFF;
}

gate_descriptor_t *gate_get(uint8_t index)
{
    if (index >= AEGIS_MAX_GATES)
        return (gate_descriptor_t *)0;
    return &gate_table[index];
}
