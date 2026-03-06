#include "../include/aegis.h"

#include <avr/wdt.h>
#include <avr/io.h>

extern system_state_t g_system_state;

static exc_action_t kernel_exception_handler(exception_record_t *record)
{
    switch (record->code) {
    case EXCEPTION_CANARY_CORRUPT:
    case EXCEPTION_DOUBLE_FAULT:

        return EXC_HALT;

    case EXCEPTION_STACK_OVERFLOW:

        if (record->ring >= RING_USER) {
            task_kill(record->info);
            return EXC_RESUME;
        }
        return EXC_HALT;

    default:
        return EXC_PASS;
    }
}

static exc_action_t driver_exception_handler(exception_record_t *record)
{

    if (record->ring > RING_DRIVER)
        return EXC_PASS;

    switch (record->code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_PRIVILEGE_VIOLATION:

        return EXC_RESUME;

    default:
        return EXC_PASS;
    }
}

static exc_action_t user_exception_handler(exception_record_t *record)
{

    if (record->ring >= RING_USER) {
        process_control_block_t *proc = process_get_current();
        if (proc && (proc->flags & PROC_FLAG_ALIVE)) {
            process_kill(proc->pid);
            return EXC_RESUME;
        }
    }
    return EXC_PASS;
}

static void gate_generic(void)
{
    ring_level_t dst = g_system_state.current_ring;
    ring_level_t src = dst + 1;
    if (ring_check_canary(src)) {
        exc_raise(EXCEPTION_CANARY_CORRUPT, dst, 0, src);
    }
    ring_descriptor_t *rd = ring_get_descriptor(dst);
    if (rd && !ring_validate_token(rd->token)) {
        exc_raise(EXCEPTION_TOKEN_TAMPERED, dst, 0, dst);
    }
}

void hypervisor_init(void)
{

    ring_init();
    gate_init();
    exc_init();
    ipl_init();
    task_init();
    syscall_init();
}

void hypervisor_setup_gates(void)
{



    gate_register(RING_USER, RING_SERVICE,
                  gate_generic, TOKEN_PERM_GPIO);

    gate_register(RING_SERVICE, RING_DRIVER,
                  gate_generic, TOKEN_PERM_GPIO);

    gate_register(RING_DRIVER, RING_KERNEL,
                  gate_generic, 0);

    gate_register(RING_KERNEL, RING_HV,
                  gate_generic, 0);

    gate_register(RING_HV, RING_SMM,
                  gate_generic, 0);

    gate_register(RING_SMM, RING_ME,
                  gate_generic, 0);
}

void hypervisor_register_syscalls(void)
{

    bsp_watchdog_reset();
}

void smm_init(void)
{
    /* Watchdog armed after interrupts enabled (boot_phase6) */
}

void smm_power_check(void)
{

    uint8_t saved_admux  = ADMUX;
    uint8_t saved_adcsra = ADCSRA;


    ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0);


    ADMUX = (1 << REFS0) | 0x0E;

    /* Dummy read: first conversion after ADMUX change is unreliable */
    ADCSRA |= (1 << ADSC);
    while (ADCSRA & (1 << ADSC))
        ;
    (void)ADC;

    /* Real read */
    ADCSRA |= (1 << ADSC);
    while (ADCSRA & (1 << ADSC))
        ;

    uint16_t adc_val = ADC;


    ADMUX  = saved_admux;
    ADCSRA = saved_adcsra;


    if (adc_val > 341) {
        exc_raise(EXCEPTION_ACCESS_VIOLATION, RING_SMM, 0, (uint8_t)(adc_val >> 2));
    }
}

void smm_watchdog_service(void)
{

    if (ring_check_canaries()) {

        exc_raise(EXCEPTION_CANARY_CORRUPT, RING_SMM, 0, 0xFF);
        return;
    }
    bsp_watchdog_reset();
}

static void hypervisor_install_exc_handlers(void)
{

    exc_add_handler(kernel_exception_handler, RING_KERNEL, 1);
    exc_add_handler(driver_exception_handler, RING_DRIVER, 0);
    exc_add_handler(user_exception_handler,   RING_USER,   0);
}

void hypervisor_full_init(void)
{
    hypervisor_init();
    hypervisor_setup_gates();
    hypervisor_register_syscalls();
    hypervisor_install_exc_handlers();
}
