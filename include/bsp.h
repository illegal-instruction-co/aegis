#ifndef AEGIS_BSP_H
#define AEGIS_BSP_H

#include "types.h"

void bsp_init(void);

void bsp_gpio_mode(uint8_t pin, uint8_t mode);
void bsp_gpio_write(uint8_t pin, uint8_t value);
uint8_t bsp_gpio_read(uint8_t pin);

void bsp_uart_init(uint32_t baud);
void bsp_uart_write(uint8_t byte);
uint8_t bsp_uart_read(void);
uint8_t bsp_uart_available(void);

void bsp_timer_init(void);
void bsp_timer_set_period(uint16_t ms);

void bsp_adc_init(void);
uint16_t bsp_adc_read(uint8_t channel);

void bsp_spi_init(void);
uint8_t bsp_spi_transfer(uint8_t data);

void bsp_twi_init(void);
uint8_t bsp_twi_start(uint8_t addr);
uint8_t bsp_twi_write(uint8_t data);
uint8_t bsp_twi_read(uint8_t ack);
void bsp_twi_stop(void);

void bsp_pwm_init(void);
void bsp_pwm_set(uint8_t duty);

void bsp_watchdog_reset(void);
void bsp_disable_interrupts(void);
void bsp_enable_interrupts(void);
void __attribute__((noreturn)) bsp_panic_blink(uint8_t code);

void smm_init(void);
void smm_power_check(void);
void smm_watchdog_service(void);

void hypervisor_init(void);
void hypervisor_setup_gates(void);
void hypervisor_register_syscalls(void);
void hypervisor_full_init(void);

void memory_init(void);
uint8_t memory_integrity_check(void);
uint8_t memory_check_bounds(uint16_t addr, ring_level_t ring);
uint8_t memory_check_access(uint16_t addr, ring_level_t accessor_ring);
uint16_t memory_get_free(void);

#endif
