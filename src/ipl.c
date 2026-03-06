#include "../include/aegis.h"

#include <avr/interrupt.h>

extern system_state_t g_system_state;

void ipl_init(void)
{
    g_system_state.current_ipl = IPL_NONE;
}

ipl_t ipl_current(void)
{
    return g_system_state.current_ipl;
}

ipl_t ipl_raise(ipl_t new_ipl)
{
    ipl_t old = g_system_state.current_ipl;


    if (new_ipl < old) {
        exc_raise(EXCEPTION_IPL_VIOLATION,
                  g_system_state.current_ring, 0, new_ipl);
        return old;
    }


    if (!ring_check_privilege(RING_KERNEL)) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, new_ipl);
        return old;
    }

    g_system_state.current_ipl = new_ipl;
    ipl_apply_hardware();

    return old;
}

ipl_t ipl_lower(ipl_t new_ipl)
{
    ipl_t old = g_system_state.current_ipl;


    if (new_ipl > old) {
        exc_raise(EXCEPTION_IPL_VIOLATION,
                  g_system_state.current_ring, 0, new_ipl);
        return old;
    }


    if (!ring_check_privilege(RING_KERNEL)) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, new_ipl);
        return old;
    }

    g_system_state.current_ipl = new_ipl;
    ipl_apply_hardware();

    return old;
}

uint8_t ipl_check(ipl_t max_ipl)
{

    return (g_system_state.current_ipl > max_ipl) ? 1 : 0;
}

void ipl_apply_hardware(void)
{

    switch (g_system_state.current_ipl) {
    case IPL_NONE:
    case IPL_SOFT:

        TIMSK0 |= (1 << OCIE0A);
        UCSR0B |= (1 << RXCIE0);
        sei();
        break;

    case IPL_SCHED:

        TIMSK0 &= ~(1 << OCIE0A);
        break;

    case IPL_DEVICE:

        TIMSK0 &= ~(1 << OCIE0A);
        UCSR0B &= ~(1 << RXCIE0);
        ADCSRA &= ~(1 << ADIE);
        break;

    case IPL_CLOCK:

        TIMSK0 = 0;
        TIMSK1 = 0;
        TIMSK2 = 0;
        UCSR0B &= ~(1 << RXCIE0);
        ADCSRA &= ~(1 << ADIE);
        break;

    case IPL_POWER:

        TIMSK0 = 0;
        TIMSK1 = 0;
        TIMSK2 = 0;
        UCSR0B &= ~((1 << RXCIE0) | (1 << TXCIE0));
        ADCSRA &= ~(1 << ADIE);
        EIMSK = 0;
        break;

    case IPL_MAX:
    default:

        cli();
        break;
    }
}
