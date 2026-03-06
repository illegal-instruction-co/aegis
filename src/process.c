#include "../include/aegis.h"
#include "../include/process.h"

#include <avr/interrupt.h>
#include <string.h>

static process_control_block_t proc_table[AEGIS_MAX_PROCESSES];
static uint8_t proc_count = 0;

static ipc_message_t ipc_queue[AEGIS_MAX_IPC_MSGS];
static uint8_t ipc_head = 0;
static uint8_t ipc_tail = 0;
static uint8_t ipc_count = 0;

extern system_state_t g_system_state;

void process_init(void)
{
    memset(proc_table, 0, sizeof(proc_table));
    for (uint8_t i = 0; i < AEGIS_MAX_PROCESSES; i++) {
        proc_table[i].pid = PID_NONE;
        proc_table[i].fd_table[0] = -1;
        proc_table[i].fd_table[1] = -1;
        proc_table[i].signals = 0;
        proc_table[i].exit_status = 0;
    }
    proc_count = 0;
    ipc_head = ipc_tail = ipc_count = 0;
}

pid_t process_spawn(task_entry_t entry, ring_level_t ring, pid_t parent)
{
    if (proc_count >= AEGIS_MAX_PROCESSES)
        return PID_NONE;

    uint8_t slot = PID_NONE;
    for (uint8_t i = 0; i < AEGIS_MAX_PROCESSES; i++) {
        if (proc_table[i].pid == PID_NONE) {
            slot = i;
            break;
        }
    }
    if (slot == PID_NONE)
        return PID_NONE;

    uint8_t tid = task_create(entry, ring);
    if (tid == 0xFF)
        return PID_NONE;

    ring_descriptor_t *rd = ring_get_descriptor(ring);
    proc_table[slot].pid = slot;
    proc_table[slot].parent_pid = parent;
    proc_table[slot].flags = PROC_FLAG_ALIVE;
    proc_table[slot].ring = ring;
    proc_table[slot].token = rd ? rd->token : 0;
    proc_table[slot].task_id = tid;
    proc_table[slot].fd_table[0] = -1;
    proc_table[slot].fd_table[1] = -1;
    proc_table[slot].exit_status = 0;
    proc_table[slot].signals = 0;

    proc_count++;
    return slot;
}

uint8_t process_kill(pid_t pid)
{
    if (pid >= AEGIS_MAX_PROCESSES)
        return 1;
    if (proc_table[pid].pid == PID_NONE)
        return 1;

    task_kill(proc_table[pid].task_id);
    proc_table[pid].flags = 0;
    proc_table[pid].pid = PID_NONE;
    if (proc_count > 0)
        proc_count--;
    return 0;
}

uint8_t process_attach(pid_t pid)
{
    if (pid >= AEGIS_MAX_PROCESSES || proc_table[pid].pid == PID_NONE)
        return 1;

    if (g_system_state.current_ring > proc_table[pid].ring) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, pid);
        return 1;
    }

    proc_table[pid].flags |= PROC_FLAG_ATTACHED;
    return 0;
}

uint8_t process_detach(pid_t pid)
{
    if (pid >= AEGIS_MAX_PROCESSES || proc_table[pid].pid == PID_NONE)
        return 1;

    if (g_system_state.current_ring > proc_table[pid].ring) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, pid);
        return 1;
    }

    proc_table[pid].flags &= ~PROC_FLAG_ATTACHED;
    return 0;
}

process_control_block_t *process_get(pid_t pid)
{
    if (pid >= AEGIS_MAX_PROCESSES || proc_table[pid].pid == PID_NONE)
        return (process_control_block_t *)0;
    return &proc_table[pid];
}

process_control_block_t *process_get_current(void)
{
    task_control_block_t *tcb = task_get_current();
    if (!tcb)
        return (process_control_block_t *)0;

    for (uint8_t i = 0; i < AEGIS_MAX_PROCESSES; i++) {
        if (proc_table[i].pid != PID_NONE &&
            proc_table[i].task_id == tcb->id)
            return &proc_table[i];
    }
    return (process_control_block_t *)0;
}

uint8_t process_send(pid_t dst, const uint8_t *data, uint8_t len)
{
    uint8_t sreg = SREG;
    cli();

    if (ipc_count >= AEGIS_MAX_IPC_MSGS) {
        SREG = sreg;
        return SYSCALL_ERR_RESOURCE;
    }
    if (len > AEGIS_MAX_IPC_MSG_SIZE)
        len = AEGIS_MAX_IPC_MSG_SIZE;

    process_control_block_t *sender = process_get_current();
    if (!sender) {
        SREG = sreg;
        return SYSCALL_ERR_PERMISSION;
    }

    if (dst >= AEGIS_MAX_PROCESSES || proc_table[dst].pid == PID_NONE) {
        SREG = sreg;
        return SYSCALL_ERR_INVALID;
    }

    ipc_message_t *msg = &ipc_queue[ipc_tail];
    msg->src = sender->pid;
    msg->dst = dst;
    msg->len = len;
    memcpy(msg->data, data, len);

    ipc_tail = (ipc_tail + 1) % AEGIS_MAX_IPC_MSGS;
    ipc_count++;

    SREG = sreg;
    return SYSCALL_SUCCESS;
}

pid_t process_recv(uint8_t *buf, uint8_t *len)
{
    process_control_block_t *proc = process_get_current();
    if (!proc)
        return PID_NONE;

    uint8_t sreg = SREG;
    cli();

    for (uint8_t i = 0; i < ipc_count; i++) {
        uint8_t idx = (ipc_head + i) % AEGIS_MAX_IPC_MSGS;
        if (ipc_queue[idx].dst == proc->pid) {
            *len = ipc_queue[idx].len;
            memcpy(buf, ipc_queue[idx].data, ipc_queue[idx].len);
            pid_t src = ipc_queue[idx].src;

            for (uint8_t j = i; j < ipc_count - 1; j++) {
                uint8_t from = (ipc_head + j + 1) % AEGIS_MAX_IPC_MSGS;
                uint8_t to   = (ipc_head + j) % AEGIS_MAX_IPC_MSGS;
                ipc_queue[to] = ipc_queue[from];
            }
            ipc_count--;
            if (ipc_count == 0)
                ipc_head = ipc_tail = 0;
            else
                ipc_tail = (ipc_head + ipc_count) % AEGIS_MAX_IPC_MSGS;

            SREG = sreg;
            return src;
        }
    }

    SREG = sreg;
    return PID_NONE;
}

uint8_t process_msg_available(void)
{
    process_control_block_t *proc = process_get_current();
    if (!proc) return 0;

    for (uint8_t i = 0; i < ipc_count; i++) {
        uint8_t idx = (ipc_head + i) % AEGIS_MAX_IPC_MSGS;
        if (ipc_queue[idx].dst == proc->pid)
            return 1;
    }
    return 0;
}

#define FD_ENCODE(idx, mode)   ((int8_t)((idx) | ((mode) << 4)))
#define FD_DECODE_IDX(entry)   ((uint8_t)((entry) & 0x0F))
#define FD_DECODE_MODE(entry)  ((uint8_t)(((entry) >> 4) & 0x03))

int8_t process_alloc_fd(uint8_t file_index, uint8_t mode)
{
    process_control_block_t *proc = process_get_current();
    if (!proc) return -1;
    if (file_index > 0x0F) return -1;
    if ((mode & (FD_MODE_READ | FD_MODE_WRITE)) == 0) return -1;

    for (uint8_t i = 0; i < AEGIS_MAX_FDS_PER_PROC; i++) {
        if (proc->fd_table[i] == -1) {
            proc->fd_table[i] = FD_ENCODE(file_index, mode);
            return (int8_t)i;
        }
    }
    return -1;
}

uint8_t process_free_fd(int8_t fd)
{
    process_control_block_t *proc = process_get_current();
    if (!proc || fd < 0 || fd >= AEGIS_MAX_FDS_PER_PROC)
        return 1;
    proc->fd_table[fd] = -1;
    return 0;
}

int8_t process_get_fd_file(int8_t fd)
{
    process_control_block_t *proc = process_get_current();
    if (!proc || fd < 0 || fd >= AEGIS_MAX_FDS_PER_PROC)
        return -1;
    if (proc->fd_table[fd] == -1) return -1;
    return (int8_t)FD_DECODE_IDX(proc->fd_table[fd]);
}

uint8_t process_check_fd_mode(int8_t fd, uint8_t required_mode)
{
    process_control_block_t *proc = process_get_current();
    if (!proc || fd < 0 || fd >= AEGIS_MAX_FDS_PER_PROC)
        return 0;
    if (proc->fd_table[fd] == -1) return 0;
    return (FD_DECODE_MODE(proc->fd_table[fd]) & required_mode) == required_mode;
}

void process_exit(uint8_t status)
{
    process_control_block_t *proc = process_get_current();
    if (!proc)
        return;
    proc->exit_status = status;
    proc->flags &= ~PROC_FLAG_ALIVE;
    task_kill(proc->task_id);
    task_yield();
}

uint8_t process_signal_send(pid_t pid, uint8_t sig)
{
    if (pid >= AEGIS_MAX_PROCESSES || proc_table[pid].pid == PID_NONE)
        return 1;
    if (g_system_state.current_ring > proc_table[pid].ring) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, pid);
        return 1;
    }
    proc_table[pid].signals |= sig;
    return 0;
}

uint8_t process_signal_check(pid_t pid)
{
    if (pid >= AEGIS_MAX_PROCESSES || proc_table[pid].pid == PID_NONE)
        return 0;
    uint8_t sigs = proc_table[pid].signals;
    proc_table[pid].signals = 0;
    return sigs;
}
