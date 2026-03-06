#include "../include/aegis.h"
#include "../include/shell.h"

#include <avr/wdt.h>
#include <avr/io.h>

void wdt_init(void) __attribute__((naked)) __attribute__((section(".init3")));
void wdt_init(void)
{
    MCUSR = 0;
    wdt_disable();
}

static exc_action_t user_exception_handler(exception_record_t *record)
{
    if (record->code == EXCEPTION_PRIVILEGE_VIOLATION) {
        return EXC_RESUME;
    }
    return EXC_PASS;
}

void user_main(void)
{
    uint16_t handler_addr = (uint16_t)user_exception_handler;
    aegis_syscall(SYS_REGISTER_EXC,
                   (uint8_t)(handler_addr >> 8),
                   (uint8_t)(handler_addr & 0xFF));

    aegis_syscall(SYS_GPIO_MODE, 13, 1);

    shell_main();
}

int main(void)
{
    aegis_boot();

    /* First yield to let user task start, then arm watchdog */
    task_yield();
    wdt_enable(WDTO_8S);

    for (;;) {
        wdt_reset();
        task_yield();
    }

    return 0;
}
