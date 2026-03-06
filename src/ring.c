#include "../include/aegis.h"

#include <avr/pgmspace.h>
#include <avr/interrupt.h>

#include <string.h>

static ring_descriptor_t ring_table[AEGIS_RING_COUNT];

static const uint8_t stack_sizes[AEGIS_RING_COUNT] = {
    STACK_SIZE_RING_ME,
    STACK_SIZE_RING_SMM,
    STACK_SIZE_RING_HV,
    STACK_SIZE_RING_KERNEL,
    STACK_SIZE_RING_DRIVER,
    STACK_SIZE_RING_SERVICE,
    STACK_SIZE_RING_USER
};

extern system_state_t g_system_state;

static const uint32_t token_xtea_key[4] PROGMEM = {
    0xD4A7C1E3UL, 0x8B2F6509UL, 0x3E71DA4CUL, 0xF095B827UL
};

static uint8_t token_compute_checksum(uint8_t upper_byte)
{
    uint8_t sreg_save = SREG;
    cli();

    uint32_t v0 = (uint32_t)upper_byte | ((uint32_t)AEGIS_TOKEN_SECRET << 8);
    uint32_t v1 = (uint32_t)AEGIS_TOKEN_SALT | 0xAE015000UL;
    uint32_t sum = 0;
    for (uint8_t i = 0; i < 16; i++) {
        v0 += (((v1 << 4) ^ (v1 >> 5)) + v1) ^ (sum + pgm_read_dword(&token_xtea_key[sum & 3]));
        sum += AEGIS_XTEA_DELTA;
        v1 += (((v0 << 4) ^ (v0 >> 5)) + v0) ^ (sum + pgm_read_dword(&token_xtea_key[(sum >> 11) & 3]));
    }

    SREG = sreg_save;
    return (uint8_t)(v0 ^ v1);
}

capability_token_t ring_create_token(ring_level_t level, uint16_t perms)
{
    uint16_t token = 0;
    token |= ((uint16_t)level << TOKEN_RING_SHIFT);
    token |= (perms & TOKEN_PERM_ALL);

    uint8_t upper = (uint8_t)(token >> 8);
    uint8_t checksum = token_compute_checksum(upper);
    token = (token & 0xFF00) | checksum;

    return token;
}

uint8_t ring_validate_token(capability_token_t token)
{
    uint8_t upper = (uint8_t)(token >> 8);
    uint8_t stored_checksum = (uint8_t)(token & TOKEN_CHECKSUM_MASK);
    uint8_t expected = token_compute_checksum(upper);

    if (stored_checksum != expected)
        return 0;

    ring_level_t level = TOKEN_GET_RING(token);
    if (level >= AEGIS_RING_COUNT)
        return 0;

    return 1;
}

uint8_t ring_token_has_perm(capability_token_t token, uint16_t perm_mask)
{
    if (!ring_validate_token(token))
        return 0;
    return (TOKEN_GET_PERMS(token) & perm_mask) == perm_mask;
}

void ring_init(void)
{
    uint16_t current_base = AEGIS_MCU_RAMEND;

    for (uint8_t i = 0; i < AEGIS_RING_COUNT; i++) {
        ring_table[i].stack_base = current_base;
        ring_table[i].stack_size = stack_sizes[i];
        ring_table[i].stack_top  = current_base - stack_sizes[i] + 1;


        uint16_t perms;
        if (i <= RING_KERNEL) {
            perms = TOKEN_PERM_ALL;
        } else if (i == RING_DRIVER) {
            perms = TOKEN_PERM_GPIO | TOKEN_PERM_UART | TOKEN_PERM_TIMER | TOKEN_PERM_ADC;
        } else if (i == RING_SERVICE) {
            perms = TOKEN_PERM_GPIO | TOKEN_PERM_UART;
        } else {
            perms = TOKEN_PERM_GPIO | TOKEN_PERM_UART;
        }

        ring_table[i].token  = ring_create_token(i, perms);
        ring_table[i].active = 1;

        current_base -= stack_sizes[i];
    }

    g_system_state.current_ring = RING_ME;
}

ring_descriptor_t *ring_get_descriptor(ring_level_t level)
{
    if (level >= AEGIS_RING_COUNT)
        return (ring_descriptor_t *)0;
    return &ring_table[level];
}

ring_level_t ring_get_current(void)
{
    return g_system_state.current_ring;
}

uint8_t ring_transition(ring_level_t from, ring_level_t to)
{
    if (from >= AEGIS_RING_COUNT || to >= AEGIS_RING_COUNT)
        return SYSCALL_ERR_RING;

    if (!ring_table[from].active || !ring_table[to].active)
        return SYSCALL_ERR_RING;


    if (to < from) {

        return SYSCALL_ERR_GATE;
    }


    g_system_state.current_ring = to;
    return SYSCALL_SUCCESS;
}

uint8_t ring_check_privilege(ring_level_t required)
{
    return (g_system_state.current_ring <= required) ? 1 : 0;
}

void ring_plant_canaries(void)
{
    for (uint8_t i = 0; i < AEGIS_RING_COUNT; i++) {

        volatile uint8_t *canary_addr = (volatile uint8_t *)ring_table[i].stack_top;
        *canary_addr = AEGIS_CANARY_VALUE;
    }
}

uint8_t ring_check_canary(ring_level_t level)
{
    if (level >= AEGIS_RING_COUNT)
        return 1;

    volatile uint8_t *canary_addr = (volatile uint8_t *)ring_table[level].stack_top;
    return (*canary_addr != AEGIS_CANARY_VALUE) ? 1 : 0;
}

uint8_t ring_check_canaries(void)
{
    for (uint8_t i = 0; i < AEGIS_RING_COUNT; i++) {
        if (ring_check_canary(i))
            return 1;
    }
    return 0;
}
