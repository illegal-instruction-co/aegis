#ifndef AEGIS_H
#define AEGIS_H

#include "config.h"
#include "types.h"
#include "ring.h"
#include "gate.h"
#include "syscall.h"
#include "exc.h"
#include "ipl.h"
#include "task.h"
#include "bsp.h"
#include "process.h"
#include "fs.h"
#include "shell.h"

void aegis_boot(void);
system_state_t *aegis_get_state(void);

#endif
