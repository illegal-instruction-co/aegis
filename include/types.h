#ifndef AEGIS_TYPES_H
#define AEGIS_TYPES_H

#include <stdint.h>
#include "config.h"

typedef int8_t  ring_public_t;
typedef uint8_t ring_level_t;

#define RING_ME         0
#define RING_SMM        1
#define RING_HV         2
#define RING_KERNEL     3
#define RING_DRIVER     4
#define RING_SERVICE    5
#define RING_USER       6

#define RING_TO_PUBLIC(internal)   ((ring_public_t)((internal) - AEGIS_RING_OFFSET))
#define RING_TO_INTERNAL(public)   ((ring_level_t)((public) + AEGIS_RING_OFFSET))
#define RING_IS_MORE_PRIVILEGED(a, b)  ((a) < (b))
#define RING_IS_PRIVILEGED(r)          ((r) <= RING_KERNEL)

typedef uint16_t capability_token_t;

#define TOKEN_RING_SHIFT    13
#define TOKEN_RING_MASK     0xE000
#define TOKEN_PERM_GPIO     (1 << 12)
#define TOKEN_PERM_UART     (1 << 11)
#define TOKEN_PERM_TIMER    (1 << 10)
#define TOKEN_PERM_ADC      (1 <<  9)
#define TOKEN_PERM_SPI      (1 <<  8)
#define TOKEN_PERM_ALL      (TOKEN_PERM_GPIO | TOKEN_PERM_UART | \
                             TOKEN_PERM_TIMER | TOKEN_PERM_ADC | TOKEN_PERM_SPI)
#define TOKEN_CHECKSUM_MASK 0x00FF

#define TOKEN_GET_RING(t)   (((t) & TOKEN_RING_MASK) >> TOKEN_RING_SHIFT)
#define TOKEN_GET_PERMS(t)  ((t) & TOKEN_PERM_ALL)

typedef uint8_t syscall_num_t;

typedef struct {
    uint8_t  status;
    uint16_t value;
} syscall_result_t;

#define SYSCALL_SUCCESS          0x00
#define SYSCALL_ERR_INVALID      0x01
#define SYSCALL_ERR_PERMISSION   0x02
#define SYSCALL_ERR_RING         0x03
#define SYSCALL_ERR_GATE         0x04
#define SYSCALL_ERR_RESOURCE     0x05

typedef uint8_t ipl_t;

#define IPL_NONE       0
#define IPL_SOFT           1
#define IPL_SCHED      2
#define IPL_DEVICE        3
#define IPL_CLOCK         4
#define IPL_POWER         5
#define IPL_MAX          6

typedef uint8_t exception_code_t;

#define EXCEPTION_ACCESS_VIOLATION          0x01
#define EXCEPTION_STACK_OVERFLOW            0x02
#define EXCEPTION_INVALID_RING              0x03
#define EXCEPTION_GATE_VIOLATION            0x04
#define EXCEPTION_INVALID_SYSCALL           0x05
#define EXCEPTION_PRIVILEGE_VIOLATION       0x06
#define EXCEPTION_IPL_VIOLATION    0x07
#define EXCEPTION_CANARY_CORRUPT            0x08
#define EXCEPTION_DOUBLE_FAULT              0x09
#define EXCEPTION_TOKEN_TAMPERED            0x0A
#define EXCEPTION_FLASH_TAMPERED            0x0B
#define EXCEPTION_AUTH_LOCKOUT              0x0C

typedef enum {
    EXC_RESUME = 0,
    EXC_PASS    = 1,
    EXC_HALT        = 2
} exc_action_t;

typedef struct {
    exception_code_t code;
    ring_level_t     ring;
    uint16_t         address;
    uint8_t          info;
} exception_record_t;

typedef struct {
    uint16_t           stack_base;
    uint16_t           stack_top;
    uint8_t            stack_size;
    capability_token_t token;
    uint8_t            active;
} ring_descriptor_t;

typedef void (*gate_entry_t)(void);

typedef struct {
    ring_level_t  src_ring;
    ring_level_t  dst_ring;
    gate_entry_t  entry_point;
    uint16_t      required_perms;
    uint8_t       active;
} gate_descriptor_t;

typedef void (*task_entry_t)(void);

typedef enum {
    TASK_READY    = 0,
    TASK_RUNNING  = 1,
    TASK_BLOCKED  = 2,
    TASK_DEAD     = 3,
    TASK_SLEEPING = 4
} task_state_t;

typedef struct {
    uint16_t        sp;
    ring_level_t    ring;
    task_state_t    state;
    uint8_t         id;
    uint16_t        wake_tick;
} task_control_block_t;

typedef exc_action_t (*exc_handler_fn_t)(exception_record_t *record);

typedef struct {
    exc_handler_fn_t handler;
    uint8_t          priority;
    ring_level_t     min_ring;
    uint8_t          active;
} exc_entry_t;

typedef struct {
    ring_level_t       current_ring;
    ipl_t             current_ipl;
    uint8_t            in_exception;
    uint8_t            panic;
} system_state_t;

typedef uint8_t pid_t;

#define PID_NONE            0xFF
#define PROC_FLAG_ALIVE     0x01
#define PROC_FLAG_ATTACHED  0x02

typedef struct {
    pid_t              pid;
    pid_t              parent_pid;
    uint8_t            flags;
    ring_level_t       ring;
    capability_token_t token;
    uint8_t            task_id;
    int8_t             fd_table[AEGIS_MAX_FDS_PER_PROC];
    uint8_t            exit_status;
    uint8_t            signals;
} process_control_block_t;

typedef struct {
    pid_t   src;
    pid_t   dst;
    uint8_t len;
    uint8_t data[AEGIS_MAX_IPC_MSG_SIZE];
} ipc_message_t;

typedef struct {
    char     name[AEGIS_FS_NAME_LEN];
    uint16_t offset;
    uint16_t size;
    uint8_t  ring_owner;
    uint8_t  flags;
} fs_file_entry_t;

#define FS_FLAG_ACTIVE  0x01
#define FS_FLAG_READ    0x02
#define FS_FLAG_WRITE   0x04

#define FD_MODE_READ    0x01
#define FD_MODE_WRITE   0x02

#define FS_OP_FIND   0
#define FS_OP_CREATE 1
#define FS_OP_DELETE 2
#define FS_OP_READ   3
#define FS_OP_WRITE  4
#define FS_OP_INFO   5
#define FS_OP_COUNT  6

typedef struct {
    uint8_t  op;
    uint8_t  idx;
    uint16_t offset;
    uint8_t  len;
    uint8_t  *buf;
} fs_cmd_t;

typedef struct {
    uint8_t code;
    uint8_t ring;
    uint8_t info;
    uint8_t tick_lo;
} audit_entry_t;

#endif
