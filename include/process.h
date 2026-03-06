#ifndef AEGIS_PROCESS_H
#define AEGIS_PROCESS_H

#include "types.h"

void process_init(void);
pid_t process_spawn(task_entry_t entry, ring_level_t ring, pid_t parent);
uint8_t process_kill(pid_t pid);
uint8_t process_attach(pid_t pid);
uint8_t process_detach(pid_t pid);
process_control_block_t *process_get(pid_t pid);
process_control_block_t *process_get_current(void);
uint8_t process_send(pid_t dst, const uint8_t *data, uint8_t len);
pid_t process_recv(uint8_t *buf, uint8_t *len);
uint8_t process_msg_available(void);
int8_t process_alloc_fd(uint8_t file_index, uint8_t mode);
uint8_t process_free_fd(int8_t fd);
int8_t process_get_fd_file(int8_t fd);
uint8_t process_check_fd_mode(int8_t fd, uint8_t required_mode);
void process_exit(uint8_t status);
uint8_t process_signal_send(pid_t pid, uint8_t sig);
uint8_t process_signal_check(pid_t pid);

#endif
