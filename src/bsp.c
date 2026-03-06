#include "../include/aegis.h"

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>

#include <util/delay.h>

void bsp_init(void)
{
    wdt_disable();

    DDRB |= (1 << PB5);
    PORTB &= ~(1 << PB5);
}

static volatile uint8_t *bsp_gpio_resolve(uint8_t pin, uint8_t *bit)
{
    if (pin <= 7)       { *bit = pin;      return &PIND; }
    else if (pin <= 13) { *bit = pin - 8;  return &PINB; }
    else if (pin <= 19) { *bit = pin - 14; return &PINC; }
    return (volatile uint8_t *)0;
}

void bsp_gpio_mode(uint8_t pin, uint8_t mode)
{
    uint8_t bit;
    volatile uint8_t *base = bsp_gpio_resolve(pin, &bit);
    if (!base) return;
    volatile uint8_t *ddr = base + 1;
    if (mode) *ddr |= (1 << bit);
    else      *ddr &= ~(1 << bit);
}

void bsp_gpio_write(uint8_t pin, uint8_t value)
{
    uint8_t bit;
    volatile uint8_t *base = bsp_gpio_resolve(pin, &bit);
    if (!base) return;
    volatile uint8_t *port = base + 2;
    if (value) *port |= (1 << bit);
    else       *port &= ~(1 << bit);
}

uint8_t bsp_gpio_read(uint8_t pin)
{
    uint8_t bit;
    volatile uint8_t *base = bsp_gpio_resolve(pin, &bit);
    if (!base) return 0;
    return (*base & (1 << bit)) ? 1 : 0;
}

#define UART_RX_BUF_SIZE 32
static volatile uint8_t rx_buf[UART_RX_BUF_SIZE];
static volatile uint8_t rx_head = 0;
static volatile uint8_t rx_tail = 0;

ISR(USART_RX_vect)
{
    uint8_t data = UDR0;
    uint8_t next = (rx_head + 1) & (UART_RX_BUF_SIZE - 1);
    if (next != rx_tail) {
        rx_buf[rx_head] = data;
        rx_head = next;
    }
}

void bsp_uart_init(uint32_t baud)
{
    uint16_t ubrr = (uint16_t)((F_CPU / (16UL * baud)) - 1);
    UBRR0H = (uint8_t)(ubrr >> 8);
    UBRR0L = (uint8_t)(ubrr & 0xFF);

    UCSR0B = (1 << TXEN0) | (1 << RXEN0) | (1 << RXCIE0);

    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
}

void bsp_uart_write(uint8_t byte)
{
    while (!(UCSR0A & (1 << UDRE0)))
        ;
    UDR0 = byte;
}

uint8_t bsp_uart_read(void)
{
    while (rx_head == rx_tail)
        ;
    uint8_t data = rx_buf[rx_tail];
    rx_tail = (rx_tail + 1) & (UART_RX_BUF_SIZE - 1);
    return data;
}

uint8_t bsp_uart_available(void)
{
    return (rx_head != rx_tail) ? 1 : 0;
}

void bsp_timer_init(void)
{
    TCCR0A = (1 << WGM01);
    TCCR0B = (1 << CS02) | (1 << CS00);
    OCR0A  = 155;
    TIMSK0 = (1 << OCIE0A);
}

void bsp_timer_set_period(uint16_t ms)
{
    uint16_t ticks = (uint16_t)((15625UL * ms) / 1000UL);
    if (ticks > 255) ticks = 255;
    OCR0A = (uint8_t)ticks;
}

void bsp_adc_init(void)
{
    ADMUX = (1 << REFS0);

    ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0);
}

uint16_t bsp_adc_read(uint8_t channel)
{
    if (channel > 7) channel = 7;

    ADMUX = (ADMUX & 0xF0) | (channel & 0x0F);

    ADCSRA |= (1 << ADSC);

    while (ADCSRA & (1 << ADSC))
        ;

    return ADC;
}

void bsp_spi_init(void)
{
    DDRB |= (1 << PB2) | (1 << PB3) | (1 << PB5);
    DDRB &= ~(1 << PB4);
    PORTB |= (1 << PB2);
    SPCR = (1 << SPE) | (1 << MSTR) | (1 << SPR0);
}

uint8_t bsp_spi_transfer(uint8_t data)
{
    SPDR = data;
    uint16_t timeout = 0xFFFF;
    while (!(SPSR & (1 << SPIF)) && --timeout)
        ;
    return SPDR;
}

void bsp_twi_init(void)
{
    TWSR = 0;
    TWBR = 72;
    TWCR = (1 << TWEN);
}

uint8_t bsp_twi_start(uint8_t addr)
{
    TWCR = (1 << TWINT) | (1 << TWSTA) | (1 << TWEN);
    uint16_t timeout = 0xFFFF;
    while (!(TWCR & (1 << TWINT)) && --timeout)
        ;
    if (!timeout) return 1;
    uint8_t status = TWSR & 0xF8;
    if (status != 0x08 && status != 0x10)
        return 1;

    TWDR = addr;
    TWCR = (1 << TWINT) | (1 << TWEN);
    timeout = 0xFFFF;
    while (!(TWCR & (1 << TWINT)) && --timeout)
        ;
    if (!timeout) return 1;
    status = TWSR & 0xF8;
    if (status != 0x18 && status != 0x40)
        return 1;
    return 0;
}

uint8_t bsp_twi_write(uint8_t data)
{
    TWDR = data;
    TWCR = (1 << TWINT) | (1 << TWEN);
    uint16_t timeout = 0xFFFF;
    while (!(TWCR & (1 << TWINT)) && --timeout)
        ;
    if (!timeout) return 1;
    return (TWSR & 0xF8) != 0x28;
}

uint8_t bsp_twi_read(uint8_t ack)
{
    TWCR = (1 << TWINT) | (1 << TWEN) | (ack ? (1 << TWEA) : 0);
    uint16_t timeout = 0xFFFF;
    while (!(TWCR & (1 << TWINT)) && --timeout)
        ;
    return TWDR;
}

void bsp_twi_stop(void)
{
    TWCR = (1 << TWINT) | (1 << TWEN) | (1 << TWSTO);
}

void bsp_pwm_init(void)
{
    DDRD |= (1 << PD3);
    TCCR2A = (1 << COM2B1) | (1 << WGM21) | (1 << WGM20);
    TCCR2B = (1 << CS21);
}

void bsp_pwm_set(uint8_t duty)
{
    OCR2B = duty;
}

void bsp_watchdog_reset(void)
{
    wdt_reset();
}

void bsp_disable_interrupts(void)
{
    cli();
}

void bsp_enable_interrupts(void)
{
    sei();
}

void __attribute__((noreturn)) bsp_panic_blink(uint8_t code)
{
    cli();
    TIMSK0 = 0;
    TIMSK1 = 0;
    TIMSK2 = 0;

    DDRB |= (1 << PB5);

    if (code == 0) code = 1;

    for (;;) {
        for (uint8_t i = 0; i < code; i++) {
            PORTB |= (1 << PB5);
            _delay_ms(150);
            PORTB &= ~(1 << PB5);
            _delay_ms(150);
        }
        _delay_ms(1500);
    }
}

/* Timer ISR moved to task.c for preemptive scheduling */
