#include "../include/aegis.h"

#include <avr/pgmspace.h>
#include <avr/wdt.h>

system_state_t g_system_state;

extern void user_main(void);

static void boot_print_P(const char *s)
{
    char c;
    while ((c = pgm_read_byte(s++)) != '\0')
        bsp_uart_write((uint8_t)c);
}

static void boot_println_P(const char *s)
{
    boot_print_P(s);
    bsp_uart_write('\r');
    bsp_uart_write('\n');
}

static void boot_check_flash_crc(void)
{
    uint16_t stored_magic = bsp_eeprom_read(AEGIS_CRC_ADDR) |
                            ((uint16_t)bsp_eeprom_read(AEGIS_CRC_ADDR + 1) << 8);
    uint16_t stored_crc = bsp_eeprom_read(AEGIS_CRC_ADDR + 2) |
                          ((uint16_t)bsp_eeprom_read(AEGIS_CRC_ADDR + 3) << 8);

    uint16_t computed = crc16_flash();

    if (stored_magic == AEGIS_CRC_MAGIC) {
        if (stored_crc != computed) {
            boot_println_P(PSTR("[Ring -3] ME: Flash CRC updated (reflash)"));
            bsp_eeprom_write(AEGIS_CRC_ADDR + 2, (uint8_t)(computed & 0xFF));
            bsp_eeprom_write(AEGIS_CRC_ADDR + 3, (uint8_t)(computed >> 8));
        } else {
            boot_println_P(PSTR("[Ring -3] ME: Flash CRC OK"));
        }
    } else {
        bsp_eeprom_write(AEGIS_CRC_ADDR, (uint8_t)(AEGIS_CRC_MAGIC & 0xFF));
        bsp_eeprom_write(AEGIS_CRC_ADDR + 1, (uint8_t)(AEGIS_CRC_MAGIC >> 8));
        bsp_eeprom_write(AEGIS_CRC_ADDR + 2, (uint8_t)(computed & 0xFF));
        bsp_eeprom_write(AEGIS_CRC_ADDR + 3, (uint8_t)(computed >> 8));
        boot_println_P(PSTR("[Ring -3] ME: Flash CRC stored"));
    }
}

static void boot_phase0_me(void)
{
    g_system_state.current_ring = RING_ME;
    g_system_state.current_ipl = IPL_MAX;
    g_system_state.in_exception = 0;
    g_system_state.panic        = 0;

    bsp_init();
    bsp_uart_init(9600);

    boot_println_P(PSTR(""));
    boot_println_P(PSTR("================================"));
    boot_println_P(PSTR("  AEGIS v0.2.0 Boot Sequence"));
    boot_println_P(PSTR("  7-Ring Privilege Separation"));
    boot_println_P(PSTR("  ATmega328P @ 16MHz / 2KB RAM"));
    boot_println_P(PSTR("================================"));
    boot_println_P(PSTR(""));
    boot_println_P(PSTR("[Ring -3] ME: Hardware init OK"));

    boot_check_flash_crc();
}

static void boot_phase1_smm(void)
{
    g_system_state.current_ring = RING_SMM;
    smm_init();
    boot_println_P(PSTR("[Ring -2] SMM: Power mgmt OK"));
}

static void boot_phase2_hypervisor(void)
{
    g_system_state.current_ring = RING_HV;
    hypervisor_full_init();
    boot_println_P(PSTR("[Ring -1] HV: Ring descriptors OK"));
    boot_println_P(PSTR("[Ring -1] HV: Call gates installed"));
    boot_println_P(PSTR("[Ring -1] HV: SCT registered"));
    boot_println_P(PSTR("[Ring -1] HV: EXC chain active"));
}

static void boot_phase3_kernel(void)
{
    g_system_state.current_ring = RING_KERNEL;
    memory_init();
    process_init();
    audit_init();
    bsp_timer_init();
    bsp_adc_init();
    g_system_state.current_ipl = IPL_NONE;
    boot_println_P(PSTR("[Ring  0] Kernel: Memory canaries planted"));
    boot_println_P(PSTR("[Ring  0] Kernel: Process table ready"));
    boot_println_P(PSTR("[Ring  0] Kernel: Audit log initialized"));
    boot_println_P(PSTR("[Ring  0] Kernel: Timer started (10ms tick)"));
    boot_println_P(PSTR("[Ring  0] Kernel: IPL -> IPL_NONE"));
}

static void boot_phase4_drivers(void)
{
    g_system_state.current_ring = RING_DRIVER;
    uint8_t fs_status = fs_mount();
    boot_println_P(PSTR("[Ring  1] Drivers: GPIO ready"));
    boot_println_P(PSTR("[Ring  1] Drivers: UART ready"));
    boot_println_P(PSTR("[Ring  1] Drivers: ADC ready"));
    if (fs_status)
        boot_println_P(PSTR("[Ring  1] Drivers: EEPROM FS formatted"));
    else
        boot_println_P(PSTR("[Ring  1] Drivers: EEPROM FS mounted"));

    /* Create kernel-only secret file Ring 3 shell can't read it */
    if (fs_find("secret") == 0xFF) {
        g_system_state.current_ring = RING_KERNEL;
        uint8_t idx = fs_create("secret", 16, RING_KERNEL);
        if (idx != 0xFF) {
            const uint8_t msg[] = "RING0-ONLY-DATA!";
            fs_write(idx, 0, msg, 16);
            boot_println_P(PSTR("[Ring  0] Kernel: Secret file created"));
        }
        g_system_state.current_ring = RING_DRIVER;
    }

    smm_power_check();
    boot_println_P(PSTR("[Ring -2] SMM: Power check OK"));
}

static void boot_phase5_services(void)
{
    g_system_state.current_ring = RING_SERVICE;

    ring_descriptor_t *svc = ring_get_descriptor(RING_SERVICE);
    if (!svc || !ring_validate_token(svc->token)) {
        boot_println_P(PSTR("[Ring  2] Services: TOKEN INVALID"));
        exception_record_t rec = {
            EXCEPTION_TOKEN_TAMPERED, RING_SERVICE, 0, RING_SERVICE
        };
        exc_panic(&rec);
    }

    smm_watchdog_service();

    boot_println_P(PSTR("[Ring  2] Services: Layer initialized"));
}

static void boot_phase6_user(void)
{
    g_system_state.current_ring = RING_USER;

    boot_println_P(PSTR("[Ring  3] User: Creating process..."));

    pid_t user_pid = process_spawn(user_main, RING_USER, PID_NONE);
    if (user_pid != PID_NONE) {
        boot_println_P(PSTR("[Ring  3] User: Process spawned"));
    } else {
        boot_println_P(PSTR("[Ring  3] User: SPAWN FAILED"));
        exception_record_t rec = {
            EXCEPTION_ACCESS_VIOLATION, RING_USER, 0, 0
        };
        exc_panic(&rec);
    }

    boot_println_P(PSTR(""));
    boot_println_P(PSTR("================================"));
    boot_println_P(PSTR("  Boot complete. 7 rings active."));
    boot_println_P(PSTR("  Launching AEGIS Shell..."));
    boot_println_P(PSTR("================================"));
    boot_println_P(PSTR(""));

    bsp_enable_interrupts();
}

void aegis_boot(void)
{
    boot_phase0_me();
    boot_phase1_smm();
    boot_phase2_hypervisor();
    boot_phase3_kernel();
    boot_phase4_drivers();
    boot_phase5_services();
    boot_phase6_user();

    /* Re-plant canaries: boot hardware stack (at RAMEND) overlaps Ring ME
       area and may have overwritten canaries planted by memory_init */
    ring_plant_canaries();
}

system_state_t *aegis_get_state(void)
{
    return &g_system_state;
}
