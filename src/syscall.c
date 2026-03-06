#include "../include/aegis.h"
#include "../include/process.h"
#include "../include/fs.h"

#include <avr/wdt.h>

#include <string.h>

typedef struct {
    syscall_handler_t handler;
    ring_level_t      min_ring;
    uint8_t           perm_hi;
} sct_entry_t;

static sct_entry_t sct[AEGIS_MAX_SYSCALLS];

extern system_state_t g_system_state;

static uint8_t probe_user_buffer(uint16_t addr, uint8_t size,
                                  ring_level_t caller_ring)
{
    if (size == 0) return 1;
    if (addr < AEGIS_MCU_RAMSTART) return 0;
    uint16_t end = addr + (uint16_t)size - 1;
    if (end > AEGIS_MCU_RAMEND) return 0;
    if (end < addr) return 0;

    for (uint8_t i = 0; i < AEGIS_RING_COUNT; i++) {
        if (i >= caller_ring) break;
        ring_descriptor_t *desc = ring_get_descriptor(i);
        if (!desc) continue;
        if (end >= desc->stack_top && addr <= desc->stack_base)
            return 0;
    }
    return 1;
}

static syscall_result_t sys_nop(uint8_t arg0, uint8_t arg1,
                                capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_get_ring(uint8_t arg0, uint8_t arg1,
                                     capability_token_t token)
{
    (void)arg0; (void)arg1;
    syscall_result_t r = { SYSCALL_SUCCESS, TOKEN_GET_RING(token) };
    return r;
}

static syscall_result_t sys_get_tick(uint8_t arg0, uint8_t arg1,
                                     capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    syscall_result_t r = { SYSCALL_SUCCESS, (uint16_t)task_get_ticks() };
    return r;
}

static syscall_result_t sys_yield(uint8_t arg0, uint8_t arg1,
                                  capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    task_yield();
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_raise_ipl(uint8_t arg0, uint8_t arg1,
                                       capability_token_t token)
{
    (void)arg1; (void)token;
    ipl_t old = ipl_raise((ipl_t)arg0);
    syscall_result_t r = { SYSCALL_SUCCESS, old };
    return r;
}

static syscall_result_t sys_lower_ipl(uint8_t arg0, uint8_t arg1,
                                       capability_token_t token)
{
    (void)arg1; (void)token;
    ipl_t old = ipl_lower((ipl_t)arg0);
    syscall_result_t r = { SYSCALL_SUCCESS, old };
    return r;
}

static syscall_result_t sys_gpio_mode(uint8_t pin, uint8_t mode,
                                      capability_token_t token)
{
    if (pin <= AEGIS_GPIO_PIN_UART_MAX) {
        if (TOKEN_GET_RING(token) > RING_DRIVER) {
            syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
            return r;
        }
    }
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_gpio_mode(pin, mode);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_gpio_write(uint8_t pin, uint8_t value,
                                       capability_token_t token)
{
    if (pin <= AEGIS_GPIO_PIN_UART_MAX) {
        if (TOKEN_GET_RING(token) > RING_DRIVER) {
            syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
            return r;
        }
    }
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_gpio_write(pin, value);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_gpio_read(uint8_t pin, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg1;
    if (pin <= AEGIS_GPIO_PIN_UART_MAX) {
        if (TOKEN_GET_RING(token) > RING_DRIVER) {
            syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
            return r;
        }
    }
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    uint8_t val = bsp_gpio_read(pin);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, val };
    return r;
}

static syscall_result_t sys_uart_init(uint8_t baud_hi, uint8_t baud_lo,
                                      capability_token_t token)
{
    (void)token;
    uint32_t baud = ((uint32_t)baud_hi << 8) | baud_lo;
    baud *= 100;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_uart_init(baud);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_uart_write(uint8_t byte, uint8_t arg1,
                                       capability_token_t token)
{
    (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_uart_write(byte);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_uart_read(uint8_t arg0, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    uint8_t val = bsp_uart_read();
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, val };
    return r;
}

static syscall_result_t sys_uart_avail(uint8_t arg0, uint8_t arg1,
                                       capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    uint8_t avail = bsp_uart_available();
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, avail };
    return r;
}

static syscall_result_t sys_timer_set(uint8_t ms, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_timer_set_period((uint16_t)ms);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_adc_read(uint8_t channel, uint8_t arg1,
                                     capability_token_t token)
{
    (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    uint16_t val = bsp_adc_read(channel);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, val };
    return r;
}

static syscall_result_t sys_proc_spawn(uint8_t ring, uint8_t arg1,
                                       capability_token_t token)
{
    (void)arg1;
    ring_level_t caller_ring = TOKEN_GET_RING(token);

    if (ring < caller_ring) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION, caller_ring, 0, ring);
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }

    process_control_block_t *parent = process_get_current();
    pid_t ppid = parent ? parent->pid : PID_NONE;
    pid_t pid = process_spawn((task_entry_t)0, (ring_level_t)ring, ppid);
    syscall_result_t r = { (pid == PID_NONE) ? SYSCALL_ERR_RESOURCE : SYSCALL_SUCCESS, pid };
    return r;
}

static syscall_result_t sys_proc_kill(uint8_t pid, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg1;
    ring_level_t caller_ring = TOKEN_GET_RING(token);

    process_control_block_t *target = process_get((pid_t)pid);
    if (!target) {
        syscall_result_t r = { SYSCALL_ERR_INVALID, 0 };
        return r;
    }

    if (caller_ring > target->ring) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION, caller_ring, 0, pid);
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }

    uint8_t err = process_kill((pid_t)pid);
    syscall_result_t r = { err ? SYSCALL_ERR_INVALID : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_proc_getpid(uint8_t arg0, uint8_t arg1,
                                         capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    process_control_block_t *proc = process_get_current();
    syscall_result_t r = { SYSCALL_SUCCESS, proc ? proc->pid : PID_NONE };
    return r;
}

static syscall_result_t sys_proc_send(uint8_t dst, uint8_t byte,
                                      capability_token_t token)
{
    (void)token;
    uint8_t data = byte;
    uint8_t err = process_send((pid_t)dst, &data, 1);
    syscall_result_t r = { err, 0 };
    return r;
}

static syscall_result_t sys_proc_recv(uint8_t arg0, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    uint8_t buf[AEGIS_MAX_IPC_MSG_SIZE];
    uint8_t len = 0;
    memset(buf, 0, sizeof(buf));
    pid_t src = process_recv(buf, &len);
    syscall_result_t r = { (src == PID_NONE) ? SYSCALL_ERR_RESOURCE : SYSCALL_SUCCESS,
                           (uint16_t)((src << 8) | buf[0]) };
    return r;
}

static syscall_result_t sys_proc_attach(uint8_t pid, uint8_t arg1,
                                        capability_token_t token)
{
    (void)arg1;
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = caller_ring;
    uint8_t err = process_attach((pid_t)pid);
    g_system_state.current_ring = saved;
    syscall_result_t r = { err ? SYSCALL_ERR_PERMISSION : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_proc_detach(uint8_t pid, uint8_t arg1,
                                        capability_token_t token)
{
    (void)arg1;
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = caller_ring;
    uint8_t err = process_detach((pid_t)pid);
    g_system_state.current_ring = saved;
    syscall_result_t r = { err ? SYSCALL_ERR_INVALID : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_fs_open(uint8_t name_char, uint8_t mode,
                                    capability_token_t token)
{
    char prefix[2] = { (char)name_char, '\0' };
    uint8_t idx = fs_find(prefix);
    if (idx == 0xFF) {
        syscall_result_t r = { SYSCALL_ERR_INVALID, 0 };
        return r;
    }

    ring_level_t caller_ring = TOKEN_GET_RING(token);
    fs_file_entry_t *f = fs_get_entry(idx);
    if (!f || caller_ring > f->ring_owner) {
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }
    int8_t fd = process_alloc_fd(idx, mode & (FD_MODE_READ | FD_MODE_WRITE));
    syscall_result_t r = { (fd < 0) ? SYSCALL_ERR_RESOURCE : SYSCALL_SUCCESS, (uint16_t)fd };
    return r;
}

static syscall_result_t sys_fs_close(uint8_t fd, uint8_t arg1,
                                     capability_token_t token)
{
    (void)arg1; (void)token;
    uint8_t err = process_free_fd((int8_t)fd);
    syscall_result_t r = { err ? SYSCALL_ERR_INVALID : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_fs_read(uint8_t fd, uint8_t offset,
                                    capability_token_t token)
{
    int8_t file_idx = process_get_fd_file((int8_t)fd);
    if (file_idx < 0) {
        syscall_result_t r = { SYSCALL_ERR_INVALID, 0 };
        return r;
    }
    if (!process_check_fd_mode((int8_t)fd, FD_MODE_READ)) {
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = caller_ring;
    uint8_t byte;
    uint8_t n = fs_read((uint8_t)file_idx, offset, &byte, 1);
    g_system_state.current_ring = saved;
    syscall_result_t r = { n ? SYSCALL_SUCCESS : SYSCALL_ERR_RESOURCE, byte };
    return r;
}

static syscall_result_t sys_fs_write(uint8_t fd, uint8_t byte,
                                     capability_token_t token)
{
    int8_t file_idx = process_get_fd_file((int8_t)fd);
    if (file_idx < 0) {
        syscall_result_t r = { SYSCALL_ERR_INVALID, 0 };
        return r;
    }
    if (!process_check_fd_mode((int8_t)fd, FD_MODE_WRITE)) {
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = caller_ring;
    uint8_t n = fs_write((uint8_t)file_idx, 0, &byte, 1);
    g_system_state.current_ring = saved;
    syscall_result_t r = { n ? SYSCALL_SUCCESS : SYSCALL_ERR_RESOURCE, 0 };
    return r;
}

static syscall_result_t sys_fs_create(uint8_t name_char, uint8_t size,
                                      capability_token_t token)
{
    ring_level_t ring = TOKEN_GET_RING(token);
    char name[2] = { (char)name_char, '\0' };
    uint8_t idx = fs_create(name, (uint16_t)size, ring);
    syscall_result_t r = { (idx == 0xFF) ? SYSCALL_ERR_RESOURCE : SYSCALL_SUCCESS, idx };
    return r;
}

static syscall_result_t sys_fs_delete(uint8_t name_char, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg1;
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = caller_ring;
    char name[2] = { (char)name_char, '\0' };
    uint8_t err = fs_delete(name);
    g_system_state.current_ring = saved;
    syscall_result_t r = { err ? SYSCALL_ERR_INVALID : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_query(uint8_t arg0, uint8_t arg1,
                                   capability_token_t token)
{
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };

    switch (arg0) {
    case 0x00:
        r.value = memory_get_free();
        break;
    case 0x01: {
        uint8_t corrupt = memory_integrity_check();
        if (corrupt)
            exc_raise(EXCEPTION_CANARY_CORRUPT, TOKEN_GET_RING(token), 0, 0);
        r.value = corrupt;
        break;
    }
    case 0x02: {
        if (TOKEN_GET_RING(token) > RING_KERNEL) {
            r.status = SYSCALL_ERR_PERMISSION;
            break;
        }
        exception_record_t rec = {
            EXCEPTION_ACCESS_VIOLATION, TOKEN_GET_RING(token), 0, 0xFF
        };
        exc_panic(&rec);
        break;
    }
    case 0x03: {
        bsp_disable_interrupts();
        wdt_enable(WDTO_15MS);
        for (;;) ;
        break;
    }

    case 0x10: {
        process_control_block_t *p = process_get(arg1);
        if (!p || p->ring < TOKEN_GET_RING(token)) { r.value = 0xFFFF; }
        else { r.value = ((uint16_t)p->pid << 8) | p->flags; }
        break;
    }
    case 0x11: {
        process_control_block_t *p = process_get(arg1);
        if (!p || p->ring < TOKEN_GET_RING(token)) { r.value = 0xFFFF; }
        else { r.value = ((uint16_t)p->ring << 8) | p->parent_pid; }
        break;
    }
    case 0x12: {
        process_control_block_t *p = process_get(arg1);
        if (!p || p->ring < TOKEN_GET_RING(token)) { r.value = 0xFFFF; }
        else { r.value = p->task_id; }
        break;
    }

    case 0x20: {
        audit_entry_t entry;
        if (audit_read(arg1, &entry))
            r.value = ((uint16_t)entry.code << 8) | entry.ring;
        else
            r.value = 0xFFFF;
        break;
    }
    case 0x21: {
        audit_entry_t entry;
        if (audit_read(arg1, &entry))
            r.value = ((uint16_t)entry.info << 8) | entry.tick_lo;
        else
            r.value = 0xFFFF;
        break;
    }
    case 0x22:
        r.value = audit_count();
        break;

    default:
        r.status = SYSCALL_ERR_INVALID;
        break;
    }
    return r;
}

static syscall_result_t sys_fs_cmd(uint8_t ptr_hi, uint8_t ptr_lo,
                                    capability_token_t token)
{
    uint16_t cmd_addr = (uint16_t)ptr_hi << 8 | ptr_lo;
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    syscall_result_t err_r = { SYSCALL_ERR_PERMISSION, 0 };

    if (!probe_user_buffer(cmd_addr, sizeof(fs_cmd_t), caller_ring)) {
        exc_raise(EXCEPTION_ACCESS_VIOLATION, caller_ring, cmd_addr, 0);
        return err_r;
    }

    fs_cmd_t *cmd = (fs_cmd_t *)cmd_addr;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };

    uint16_t buf_addr = (uint16_t)cmd->buf;
    uint8_t buf_size = 0;
    switch (cmd->op) {
    case FS_OP_FIND:
    case FS_OP_CREATE:
    case FS_OP_DELETE:
        buf_size = AEGIS_FS_NAME_LEN;
        break;
    case FS_OP_READ:
    case FS_OP_WRITE:
        buf_size = cmd->len;
        break;
    case FS_OP_INFO:
        buf_size = cmd->buf ? AEGIS_FS_NAME_LEN : 0;
        break;
    case FS_OP_COUNT:
        buf_size = 0;
        break;
    default:
        r.status = SYSCALL_ERR_INVALID;
        return r;
    }

    if (buf_size > 0 && !probe_user_buffer(buf_addr, buf_size, caller_ring)) {
        exc_raise(EXCEPTION_ACCESS_VIOLATION, caller_ring, buf_addr, 0);
        return err_r;
    }

    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = caller_ring;

    switch (cmd->op) {
    case FS_OP_FIND:
        cmd->idx = fs_find((const char *)cmd->buf);
        r.value = cmd->idx;
        break;
    case FS_OP_CREATE:
        cmd->idx = fs_create((const char *)cmd->buf,
                             (uint16_t)cmd->len, caller_ring);
        r.value = cmd->idx;
        if (cmd->idx == 0xFF) r.status = SYSCALL_ERR_RESOURCE;
        break;
    case FS_OP_DELETE:
        if (fs_delete((const char *)cmd->buf))
            r.status = SYSCALL_ERR_INVALID;
        break;
    case FS_OP_READ: {
        fs_file_entry_t *rf = fs_get_entry(cmd->idx);
        if (!rf || caller_ring > rf->ring_owner) {
            cmd->len = 0;
            r.status = SYSCALL_ERR_PERMISSION;
        } else {
            cmd->len = fs_read(cmd->idx, cmd->offset, cmd->buf, cmd->len);
            r.value = cmd->len;
        }
        break;
    }
    case FS_OP_WRITE: {
        fs_file_entry_t *wf = fs_get_entry(cmd->idx);
        if (!wf || caller_ring > wf->ring_owner) {
            cmd->len = 0;
            r.status = SYSCALL_ERR_PERMISSION;
        } else {
            cmd->len = fs_write(cmd->idx, cmd->offset, cmd->buf, cmd->len);
            r.value = cmd->len;
        }
        break;
    }
    case FS_OP_INFO: {
        fs_file_entry_t *f = fs_get_entry(cmd->idx);
        if (!f) {
            cmd->len = 0xFF;
        } else {
            cmd->offset = f->size;
            cmd->len = f->ring_owner;
            if (cmd->buf) {
                for (uint8_t i = 0; i < AEGIS_FS_NAME_LEN; i++)
                    cmd->buf[i] = (uint8_t)f->name[i];
            }
        }
        break;
    }
    case FS_OP_COUNT:
        cmd->idx = fs_file_count();
        r.value = cmd->idx;
        break;
    default:
        r.status = SYSCALL_ERR_INVALID;
        break;
    }

    g_system_state.current_ring = saved;
    return r;
}

static syscall_result_t sys_register_exc(uint8_t handler_hi, uint8_t handler_lo,
                                          capability_token_t token)
{
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    exc_handler_fn_t handler =
        (exc_handler_fn_t)((uint16_t)handler_hi << 8 | handler_lo);

    if (handler == (exc_handler_fn_t)0) {
        syscall_result_t r = { SYSCALL_ERR_INVALID, 0 };
        return r;
    }

    uint8_t slot = exc_add_handler(handler, caller_ring, 0);
    syscall_result_t r = {
        (slot == 0xFF) ? SYSCALL_ERR_RESOURCE : SYSCALL_SUCCESS, slot
    };
    return r;
}

static syscall_result_t sys_unregister_exc(uint8_t slot, uint8_t arg1,
                                            capability_token_t token)
{
    (void)arg1;
    ring_level_t caller_ring = TOKEN_GET_RING(token);
    uint8_t err = exc_remove_handler_checked(slot, caller_ring);
    syscall_result_t r = { err ? SYSCALL_ERR_PERMISSION : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_sleep(uint8_t ticks_hi, uint8_t ticks_lo,
                                   capability_token_t token)
{
    (void)token;
    uint16_t ticks = ((uint16_t)ticks_hi << 8) | ticks_lo;
    if (ticks > 0)
        task_sleep(ticks);
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_proc_exit(uint8_t status, uint8_t arg1,
                                       capability_token_t token)
{
    (void)arg1; (void)token;
    process_exit(status);
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_signal_send(uint8_t pid, uint8_t sig,
                                         capability_token_t token)
{
    (void)token;
    uint8_t err = process_signal_send((pid_t)pid, sig);
    syscall_result_t r = { err ? SYSCALL_ERR_INVALID : SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_signal_check(uint8_t arg0, uint8_t arg1,
                                          capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    process_control_block_t *proc = process_get_current();
    uint8_t sigs = proc ? process_signal_check(proc->pid) : 0;
    syscall_result_t r = { SYSCALL_SUCCESS, sigs };
    return r;
}

static syscall_result_t sys_stack_watermark(uint8_t id, uint8_t arg1,
                                             capability_token_t token)
{
    (void)arg1; (void)token;
    uint8_t used = task_stack_watermark(id);
    syscall_result_t r = { SYSCALL_SUCCESS, used };
    return r;
}

static syscall_result_t sys_spi_init(uint8_t arg0, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_spi_init();
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_spi_transfer(uint8_t byte, uint8_t arg1,
                                          capability_token_t token)
{
    (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    uint8_t val = bsp_spi_transfer(byte);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, val };
    return r;
}

static syscall_result_t sys_twi_init(uint8_t arg0, uint8_t arg1,
                                      capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_twi_init();
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_twi_transfer(uint8_t addr, uint8_t data,
                                          capability_token_t token)
{
    (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    uint8_t result = 0;
    if (addr & 0x01) {
        if (!bsp_twi_start(addr)) {
            result = bsp_twi_read(0);
        }
    } else {
        if (!bsp_twi_start(addr)) {
            bsp_twi_write(data);
        }
    }
    bsp_twi_stop();
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, result };
    return r;
}

static syscall_result_t sys_pwm_set(uint8_t duty, uint8_t arg1,
                                     capability_token_t token)
{
    (void)arg1; (void)token;
    ring_level_t saved = g_system_state.current_ring;
    g_system_state.current_ring = RING_ME;
    bsp_pwm_set(duty);
    g_system_state.current_ring = saved;
    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_auth_verify(uint8_t ptr_hi, uint8_t ptr_lo,
                                         capability_token_t token)
{
    (void)token;
    uint16_t addr = ((uint16_t)ptr_hi << 8) | ptr_lo;
    ring_level_t caller_ring = TOKEN_GET_RING(token);

    if (!probe_user_buffer(addr, 1, caller_ring)) {
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }

    uint8_t flag = bsp_eeprom_read(AEGIS_AUTH_FLAG_ADDR);
    if (flag != AEGIS_AUTH_CONFIGURED) {
        syscall_result_t r = { SYSCALL_SUCCESS, 1 };
        return r;
    }

    const char *pass = (const char *)addr;
    uint8_t len = 0;
    while (len < 20 && pass[len] != '\0') len++;

    uint32_t hash = auth_hash((const uint8_t *)pass, len);
    uint32_t stored = 0;
    for (uint8_t i = 0; i < 4; i++)
        stored |= ((uint32_t)bsp_eeprom_read(AEGIS_AUTH_ADDR + i) << (i * 8));

    syscall_result_t r = { SYSCALL_SUCCESS, (hash == stored) ? 1 : 0 };
    return r;
}

static syscall_result_t sys_auth_set(uint8_t ptr_hi, uint8_t ptr_lo,
                                      capability_token_t token)
{
    uint16_t addr = ((uint16_t)ptr_hi << 8) | ptr_lo;
    ring_level_t caller_ring = TOKEN_GET_RING(token);

    if (!probe_user_buffer(addr, 1, caller_ring)) {
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }

    uint8_t flag = bsp_eeprom_read(AEGIS_AUTH_FLAG_ADDR);
    if (flag == AEGIS_AUTH_CONFIGURED && caller_ring > RING_KERNEL) {
        syscall_result_t r = { SYSCALL_ERR_PERMISSION, 0 };
        return r;
    }

    const char *pass = (const char *)addr;
    uint8_t len = 0;
    while (len < 20 && pass[len] != '\0') len++;

    uint16_t salt = (uint16_t)(task_get_ticks() & 0xFFFF);
    salt ^= (uint16_t)bsp_adc_read(0);
    bsp_eeprom_write(AEGIS_AUTH_SALT_ADDR, (uint8_t)(salt & 0xFF));
    bsp_eeprom_write(AEGIS_AUTH_SALT_ADDR + 1, (uint8_t)(salt >> 8));

    uint32_t hash = auth_hash((const uint8_t *)pass, len);
    for (uint8_t i = 0; i < 4; i++)
        bsp_eeprom_write(AEGIS_AUTH_ADDR + i, (uint8_t)(hash >> (i * 8)));
    bsp_eeprom_write(AEGIS_AUTH_FLAG_ADDR, AEGIS_AUTH_CONFIGURED);

    syscall_result_t r = { SYSCALL_SUCCESS, 0 };
    return r;
}

static syscall_result_t sys_auth_status(uint8_t arg0, uint8_t arg1,
                                         capability_token_t token)
{
    (void)arg0; (void)arg1; (void)token;
    uint8_t flag = bsp_eeprom_read(AEGIS_AUTH_FLAG_ADDR);
    syscall_result_t r = { SYSCALL_SUCCESS, (flag == AEGIS_AUTH_CONFIGURED) ? 1 : 0 };
    return r;
}

void syscall_init(void)
{
    for (uint8_t i = 0; i < AEGIS_MAX_SYSCALLS; i++) {
        sct[i].handler = (syscall_handler_t)0;
    }

    syscall_register(SYS_NOP,         sys_nop,        RING_USER,   0);
    syscall_register(SYS_GPIO_MODE,   sys_gpio_mode,  RING_USER,   TOKEN_PERM_GPIO);
    syscall_register(SYS_GPIO_WRITE,  sys_gpio_write, RING_USER,   TOKEN_PERM_GPIO);
    syscall_register(SYS_GPIO_READ,   sys_gpio_read,  RING_USER,   TOKEN_PERM_GPIO);
    syscall_register(SYS_UART_INIT,   sys_uart_init,  RING_DRIVER, TOKEN_PERM_UART);
    syscall_register(SYS_UART_WRITE,  sys_uart_write, RING_USER,   TOKEN_PERM_UART);
    syscall_register(SYS_UART_READ,   sys_uart_read,  RING_USER,   TOKEN_PERM_UART);
    syscall_register(SYS_TIMER_SET,   sys_timer_set,  RING_DRIVER, TOKEN_PERM_TIMER);
    syscall_register(SYS_ADC_READ,    sys_adc_read,   RING_DRIVER, TOKEN_PERM_ADC);
    syscall_register(SYS_YIELD,       sys_yield,      RING_USER,   0);
    syscall_register(SYS_GET_RING,    sys_get_ring,   RING_USER,   0);
    syscall_register(SYS_RAISE_IPL,  sys_raise_ipl, RING_KERNEL, 0);
    syscall_register(SYS_LOWER_IPL,  sys_lower_ipl, RING_KERNEL, 0);
    syscall_register(SYS_REGISTER_EXC,   sys_register_exc,   RING_USER, 0);
    syscall_register(SYS_UNREGISTER_EXC, sys_unregister_exc, RING_USER, 0);
    syscall_register(SYS_GET_TICK,    sys_get_tick,    RING_USER,   0);
    syscall_register(SYS_UART_AVAIL,  sys_uart_avail,  RING_USER,   TOKEN_PERM_UART);

    syscall_register(SYS_PROC_SPAWN,  sys_proc_spawn,  RING_KERNEL, 0);
    syscall_register(SYS_PROC_KILL,   sys_proc_kill,   RING_USER,   0);
    syscall_register(SYS_PROC_GETPID, sys_proc_getpid, RING_USER,   0);
    syscall_register(SYS_PROC_SEND,   sys_proc_send,   RING_USER,   0);
    syscall_register(SYS_PROC_RECV,   sys_proc_recv,   RING_USER,   0);
    syscall_register(SYS_PROC_ATTACH, sys_proc_attach, RING_SERVICE,0);
    syscall_register(SYS_PROC_DETACH, sys_proc_detach, RING_SERVICE,0);

    syscall_register(SYS_FS_OPEN,     sys_fs_open,     RING_USER,   0);
    syscall_register(SYS_FS_CLOSE,    sys_fs_close,    RING_USER,   0);
    syscall_register(SYS_FS_READ,     sys_fs_read,     RING_USER,   0);
    syscall_register(SYS_FS_WRITE,    sys_fs_write,    RING_USER,   0);
    syscall_register(SYS_FS_CREATE,   sys_fs_create,   RING_USER,   0);
    syscall_register(SYS_FS_DELETE,   sys_fs_delete,   RING_USER,   0);

    syscall_register(SYS_QUERY,       sys_query,       RING_USER,   0);
    syscall_register(SYS_FS_CMD,      sys_fs_cmd,      RING_USER,   0);

    syscall_register(SYS_SLEEP,           sys_sleep,           RING_USER,   0);
    syscall_register(SYS_PROC_EXIT,       sys_proc_exit,       RING_USER,   0);
    syscall_register(SYS_SIGNAL_SEND,     sys_signal_send,     RING_USER,   0);
    syscall_register(SYS_SIGNAL_CHECK,    sys_signal_check,    RING_USER,   0);
    syscall_register(SYS_STACK_WATERMARK, sys_stack_watermark, RING_USER,   0);
    syscall_register(SYS_SPI_INIT,        sys_spi_init,        RING_DRIVER, TOKEN_PERM_SPI);
    syscall_register(SYS_SPI_TRANSFER,    sys_spi_transfer,    RING_DRIVER, TOKEN_PERM_SPI);
    syscall_register(SYS_TWI_INIT,        sys_twi_init,        RING_DRIVER, 0);
    syscall_register(SYS_TWI_TRANSFER,    sys_twi_transfer,    RING_DRIVER, 0);
    syscall_register(SYS_PWM_SET,         sys_pwm_set,         RING_USER,   TOKEN_PERM_GPIO);
    syscall_register(SYS_AUTH_VERIFY,     sys_auth_verify,     RING_USER,   0);
    syscall_register(SYS_AUTH_SET,        sys_auth_set,        RING_USER,   0);
    syscall_register(SYS_AUTH_STATUS,     sys_auth_status,     RING_USER,   0);
}

uint8_t syscall_register(syscall_num_t num, syscall_handler_t handler,
                         ring_level_t min_ring, uint16_t required_perms)
{
    if (num >= AEGIS_MAX_SYSCALLS)
        return SYSCALL_ERR_INVALID;

    sct[num].handler  = handler;
    sct[num].min_ring = min_ring;
    sct[num].perm_hi  = (uint8_t)(required_perms >> 8);

    return SYSCALL_SUCCESS;
}

syscall_result_t syscall_dispatch(syscall_num_t num,
                                  uint8_t arg0, uint8_t arg1,
                                  capability_token_t caller_token)
{
    syscall_result_t err = { SYSCALL_ERR_INVALID, 0 };

    if (!ring_validate_token(caller_token)) {
        exc_raise(EXCEPTION_TOKEN_TAMPERED, g_system_state.current_ring, 0, num);
        err.status = SYSCALL_ERR_PERMISSION;
        return err;
    }

    if (num >= AEGIS_MAX_SYSCALLS || !sct[num].handler) {
        exc_raise(EXCEPTION_INVALID_SYSCALL, g_system_state.current_ring, 0, num);
        return err;
    }

    sct_entry_t *entry = &sct[num];
    ring_level_t caller_ring = TOKEN_GET_RING(caller_token);

    if (caller_ring > entry->min_ring) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION, caller_ring, 0, num);
        err.status = SYSCALL_ERR_RING;
        return err;
    }

    if (ipl_check(IPL_SCHED)) {
        exc_raise(EXCEPTION_IPL_VIOLATION, caller_ring, 0, num);
        err.status = SYSCALL_ERR_PERMISSION;
        return err;
    }

    if (entry->perm_hi != 0) {
        uint16_t required = (uint16_t)entry->perm_hi << 8;
        if (!ring_token_has_perm(caller_token, required)) {
            exc_raise(EXCEPTION_PRIVILEGE_VIOLATION, caller_ring, 0, num);
            err.status = SYSCALL_ERR_PERMISSION;
            return err;
        }
    }

    ipl_t saved_ipl = g_system_state.current_ipl;
    g_system_state.current_ipl = IPL_SCHED;
    ipl_apply_hardware();

    ring_level_t saved_ring = g_system_state.current_ring;
    g_system_state.current_ring = RING_KERNEL;

    g_system_state.current_ipl = saved_ipl;
    ipl_apply_hardware();

    syscall_result_t result = entry->handler(arg0, arg1, caller_token);

    g_system_state.current_ipl = IPL_SCHED;
    ipl_apply_hardware();

    if (ring_check_canaries()) {
        exc_raise(EXCEPTION_CANARY_CORRUPT, RING_KERNEL, 0, num);
        result.status = SYSCALL_ERR_RESOURCE;
    }

    g_system_state.current_ring = saved_ring;

    g_system_state.current_ipl = saved_ipl;
    ipl_apply_hardware();

    return result;
}

syscall_result_t aegis_syscall(syscall_num_t num, uint8_t arg0, uint8_t arg1)
{
    ring_level_t current = ring_get_current();
    ring_descriptor_t *desc = ring_get_descriptor(current);

    if (!desc) {
        syscall_result_t err = { SYSCALL_ERR_RING, 0 };
        return err;
    }

    return syscall_dispatch(num, arg0, arg1, desc->token);
}
