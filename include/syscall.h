#ifndef AEGIS_SYSCALL_H
#define AEGIS_SYSCALL_H

#include "types.h"

#define SYS_NOP             0x00
#define SYS_GPIO_MODE       0x01
#define SYS_GPIO_WRITE      0x02
#define SYS_GPIO_READ       0x03
#define SYS_UART_INIT       0x04
#define SYS_UART_WRITE      0x05
#define SYS_UART_READ       0x06
#define SYS_TIMER_SET       0x07
#define SYS_ADC_READ        0x08
#define SYS_YIELD           0x09
#define SYS_GET_RING        0x0A
#define SYS_RAISE_IPL      0x0B
#define SYS_LOWER_IPL      0x0C
#define SYS_REGISTER_EXC    0x0D
#define SYS_UNREGISTER_EXC  0x0E
#define SYS_GET_TICK         0x0F

#define SYS_PROC_SPAWN      0x10
#define SYS_PROC_KILL       0x11
#define SYS_PROC_GETPID     0x12
#define SYS_PROC_SEND       0x13
#define SYS_PROC_RECV       0x14
#define SYS_PROC_ATTACH     0x15
#define SYS_PROC_DETACH     0x16

#define SYS_UART_AVAIL      0x17

#define SYS_FS_OPEN         0x18
#define SYS_FS_CLOSE        0x19
#define SYS_FS_READ         0x1A
#define SYS_FS_WRITE        0x1B
#define SYS_FS_CREATE       0x1C
#define SYS_FS_DELETE       0x1D
#define SYS_QUERY           0x1E
#define SYS_FS_CMD          0x1F

#define SYS_SLEEP           0x20
#define SYS_PROC_EXIT       0x21
#define SYS_SIGNAL_SEND     0x22
#define SYS_SIGNAL_CHECK    0x23
#define SYS_STACK_WATERMARK 0x24
#define SYS_SPI_INIT        0x25
#define SYS_SPI_TRANSFER    0x26
#define SYS_TWI_INIT        0x27
#define SYS_TWI_TRANSFER    0x28
#define SYS_PWM_SET         0x29
#define SYS_AUTH_VERIFY     0x2A
#define SYS_AUTH_SET        0x2B
#define SYS_AUTH_STATUS     0x2C

typedef syscall_result_t (*syscall_handler_t)(uint8_t arg0, uint8_t arg1,
                                              capability_token_t token);

void syscall_init(void);
uint8_t syscall_register(syscall_num_t num, syscall_handler_t handler,
                         ring_level_t min_ring, uint16_t required_perms);
syscall_result_t syscall_dispatch(syscall_num_t num, uint8_t arg0, uint8_t arg1,
                                  capability_token_t caller_token);
syscall_result_t aegis_syscall(syscall_num_t num, uint8_t arg0, uint8_t arg1);

#endif
