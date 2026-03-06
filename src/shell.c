#include "../include/aegis.h"
#include "../include/shell.h"

#include <avr/pgmspace.h>

#include <string.h>
#include <stdlib.h>

static char cmd_buf[SHELL_CMD_BUF_SIZE];
static uint8_t cmd_len = 0;

static fs_cmd_t sh_fsc;
static uint8_t sh_rdbuf[16];

static uint8_t sh_authenticated = 0;
static uint8_t sh_fail_count = 0;
static uint16_t sh_lockout_until = 0;
static uint16_t sh_last_activity = 0;
static uint8_t sh_last_cr = 0;

static syscall_result_t sh_fs(void)
{
    return aegis_syscall(SYS_FS_CMD,
                          (uint8_t)((uint16_t)&sh_fsc >> 8),
                          (uint8_t)((uint16_t)&sh_fsc & 0xFF));
}

static void sh_putc(char c)
{
    aegis_syscall(SYS_UART_WRITE, (uint8_t)c, 0);
}

static void sh_print(const char *s)
{
    while (*s)
        sh_putc(*s++);
}

static void sh_print_P(const char *s)
{
    char c;
    while ((c = pgm_read_byte(s++)) != '\0')
        sh_putc(c);
}

static void sh_println_P(const char *s)
{
    sh_print_P(s);
    sh_putc('\r');
    sh_putc('\n');
}

static const char hex_chars[] PROGMEM = "0123456789ABCDEF";

static void sh_print_hex8(uint8_t v)
{
    sh_putc(pgm_read_byte(&hex_chars[(v >> 4) & 0x0F]));
    sh_putc(pgm_read_byte(&hex_chars[v & 0x0F]));
}

static void sh_print_dec(uint16_t v)
{
    char buf[6];
    uint8_t i = 0;
    if (v == 0) { sh_putc('0'); return; }
    while (v > 0) {
        buf[i++] = '0' + (v % 10);
        v /= 10;
    }
    while (i > 0)
        sh_putc(buf[--i]);
}

static void sh_prompt(void)
{
    sh_print_P(PSTR("aegis> "));
}

static uint16_t sh_get_tick(void)
{
    syscall_result_t r = aegis_syscall(SYS_GET_TICK, 0, 0);
    return r.value;
}

static void sh_update_activity(void)
{
    sh_last_activity = sh_get_tick();
}

static uint8_t sh_check_timeout(void)
{
    if (!sh_authenticated) return 0;
    uint16_t now = sh_get_tick();
    int16_t diff = (int16_t)(now - sh_last_activity);
    if (diff >= (int16_t)AEGIS_SESSION_TIMEOUT) {
        sh_authenticated = 0;
        sh_println_P(PSTR("\r\nsession timeout"));
        return 1;
    }
    return 0;
}

static uint8_t sh_read_line(char *buf, uint8_t max, uint8_t echo)
{
    uint8_t len = 0;
    for (;;) {
        syscall_result_t avail = aegis_syscall(SYS_UART_AVAIL, 0, 0);
        if (!avail.value) {
            aegis_syscall(SYS_YIELD, 0, 0);
            continue;
        }
        syscall_result_t rd = aegis_syscall(SYS_UART_READ, 0, 0);
        uint8_t c = (uint8_t)rd.value;

        if (c == '\n' && sh_last_cr) { sh_last_cr = 0; continue; }
        sh_last_cr = (c == '\r');

        if (c == 0x08 || c == 0x7F) {
            if (len > 0) {
                len--;
                sh_print_P(PSTR("\b \b"));
            }
            continue;
        }
        if (c == '\r' || c == '\n') {
            sh_putc('\r'); sh_putc('\n');
            buf[len] = '\0';
            return len;
        }
        if (c >= 0x20 && c < 0x7F && len < max - 1) {
            buf[len++] = (char)c;
            if (echo) sh_putc((char)c);
            else sh_putc('*');
        }
    }
}

static uint8_t sh_login(void)
{
    syscall_result_t st = aegis_syscall(SYS_AUTH_STATUS, 0, 0);
    if (st.value == 0) {
        sh_println_P(PSTR("No password set. Use 'passwd' to set one."));
        sh_authenticated = 1;
        sh_update_activity();
        return 1;
    }

    for (;;) {
        uint16_t now = sh_get_tick();
        if (sh_fail_count >= AEGIS_AUTH_MAX_FAILS) {
            int16_t diff = (int16_t)(now - sh_lockout_until);
            if (diff < 0) {
                sh_println_P(PSTR("locked out"));
                aegis_syscall(SYS_SLEEP, (uint8_t)(100 >> 8), (uint8_t)(100 & 0xFF));
                continue;
            }
            sh_fail_count = 0;
        }

        sh_print_P(PSTR("password: "));
        char pass[21];
        sh_read_line(pass, 21, 0);

        uint16_t addr = (uint16_t)pass;
        syscall_result_t r = aegis_syscall(SYS_AUTH_VERIFY,
                                            (uint8_t)(addr >> 8),
                                            (uint8_t)(addr & 0xFF));
        if (r.value == 1) {
            sh_fail_count = 0;
            sh_authenticated = 1;
            sh_update_activity();
            return 1;
        }

        sh_fail_count++;
        if (sh_fail_count >= AEGIS_AUTH_MAX_FAILS) {
            sh_lockout_until = sh_get_tick() + AEGIS_LOCKOUT_TICKS;
            sh_println_P(PSTR("too many failures"));
        } else {
            sh_println_P(PSTR("denied"));
        }
    }
}

static uint8_t sh_parse(char *buf, char *argv[], uint8_t max_args)
{
    uint8_t argc = 0;
    char *p = buf;
    while (*p && argc < max_args) {
        while (*p == ' ') p++;
        if (*p == '\0') break;
        argv[argc++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = '\0';
    }
    return argc;
}

static void cmd_help(void)
{
    sh_println_P(PSTR("help  info  ring  ps  pid"));
    sh_println_P(PSTR("kill <pid>  whoami"));
    sh_println_P(PSTR("ls  cat <f>  hexdump <f>"));
    sh_println_P(PSTR("touch <f> <sz>  rm <f>"));
    sh_println_P(PSTR("write <f> <data>"));
    sh_println_P(PSTR("mem  canary  tick  stack"));
    sh_println_P(PSTR("gpio <pin> <0|1>  reboot"));
    sh_println_P(PSTR("log  passwd  logout"));
}

static void cmd_info(void)
{
    sh_println_P(PSTR("AEGIS v0.2.0"));
    sh_print_P(PSTR("MCU ATmega328P "));
    sh_print_dec(F_CPU / 1000000UL);
    sh_println_P(PSTR("MHz"));
    sh_print_P(PSTR("RAM "));
    sh_print_dec(AEGIS_MCU_RAMSIZE);
    sh_print_P(PSTR("  EEPROM "));
    sh_print_dec(AEGIS_EEPROM_SIZE);
    sh_putc('\r'); sh_putc('\n');
    sh_print_P(PSTR("Rings "));
    sh_print_dec(AEGIS_RING_COUNT);
    sh_print_P(PSTR(" Tasks "));
    sh_print_dec(AEGIS_MAX_TASKS);
    sh_print_P(PSTR(" Procs "));
    sh_print_dec(AEGIS_MAX_PROCESSES);
    sh_putc('\r'); sh_putc('\n');
}

static void cmd_ring(void)
{
    syscall_result_t r = aegis_syscall(SYS_GET_RING, 0, 0);
    ring_level_t internal = (ring_level_t)r.value;
    ring_public_t pub = RING_TO_PUBLIC(internal);
    sh_print_P(PSTR("Ring "));
    if (pub < 0) {
        sh_putc('-');
        sh_print_dec((uint16_t)(0 - pub));
    } else {
        sh_print_dec((uint16_t)pub);
    }
    sh_print_P(PSTR(" (internal "));
    sh_print_dec(internal);
    sh_println_P(PSTR(")"));
}

static void cmd_whoami(void)
{
    syscall_result_t r = aegis_syscall(SYS_GET_RING, 0, 0);
    ring_level_t internal = (ring_level_t)r.value;
    ring_public_t pub = RING_TO_PUBLIC(internal);

    sh_print_P(PSTR("ring="));
    if (pub < 0) { sh_putc('-'); sh_print_dec((uint16_t)(0 - pub)); }
    else sh_print_dec((uint16_t)pub);

    syscall_result_t pid_r = aegis_syscall(SYS_PROC_GETPID, 0, 0);
    sh_print_P(PSTR(" pid="));
    sh_print_dec(pid_r.value & 0xFF);

    sh_putc('\r'); sh_putc('\n');
}

static void cmd_ps(void)
{
    sh_println_P(PSTR("PID PP RNG FL TK"));
    for (uint8_t i = 0; i < AEGIS_MAX_PROCESSES; i++) {
        syscall_result_t r = aegis_syscall(SYS_QUERY, 0x10, i);
        if (r.value == 0xFFFF) continue;
        uint8_t pid = (uint8_t)(r.value >> 8);
        uint8_t flags = (uint8_t)(r.value & 0xFF);

        r = aegis_syscall(SYS_QUERY, 0x11, i);
        uint8_t ring = (uint8_t)(r.value >> 8);
        uint8_t parent = (uint8_t)(r.value & 0xFF);

        r = aegis_syscall(SYS_QUERY, 0x12, i);
        uint8_t task = (uint8_t)(r.value & 0xFF);

        sh_putc(' ');
        sh_print_dec(pid);
        sh_print_P(PSTR("  "));
        if (parent == PID_NONE)
            sh_print_P(PSTR("--"));
        else
            sh_print_dec(parent);
        sh_print_P(PSTR("  "));
        sh_print_dec(ring);
        sh_print_P(PSTR("  "));
        sh_print_hex8(flags);
        sh_putc(' ');
        sh_print_dec(task);
        sh_putc('\r'); sh_putc('\n');
    }
}

static void cmd_pid(void)
{
    syscall_result_t r = aegis_syscall(SYS_PROC_GETPID, 0, 0);
    if ((r.value & 0xFF) != PID_NONE) {
        sh_print_P(PSTR("PID "));
        sh_print_dec(r.value & 0xFF);
        sh_putc('\r'); sh_putc('\n');
    } else {
        sh_println_P(PSTR("no proc"));
    }
}

static void cmd_kill(char *arg)
{
    if (arg[0] < '0' || arg[0] > '9') {
        sh_println_P(PSTR("usage: kill <pid>"));
        return;
    }
    uint8_t pid = (uint8_t)atoi(arg);
    syscall_result_t r = aegis_syscall(SYS_PROC_KILL, pid, 0);
    if (r.status != SYSCALL_SUCCESS)
        sh_println_P(PSTR("fail"));
    else
        sh_println_P(PSTR("killed"));
}

static void cmd_ls(void)
{
    sh_println_P(PSTR("# NAME     SZ  RNG"));
    uint8_t total = 0;
    for (uint8_t i = 0; i < AEGIS_FS_MAX_FILES; i++) {

        sh_fsc.op = FS_OP_INFO;
        sh_fsc.idx = i;
        sh_fsc.buf = sh_rdbuf;
        sh_fs();
        if (sh_fsc.len == 0xFF) continue;
        total++;
        sh_print_dec(i);
        sh_putc(' ');
        sh_print((const char *)sh_rdbuf);
        uint8_t nlen = (uint8_t)strlen((const char *)sh_rdbuf);
        for (uint8_t j = nlen; j < AEGIS_FS_NAME_LEN; j++)
            sh_putc(' ');
        sh_putc(' ');
        sh_print_dec(sh_fsc.offset);
        sh_print_P(PSTR("  "));
        sh_print_dec(sh_fsc.len);
        sh_putc('\r'); sh_putc('\n');
    }
    sh_print_dec(total);
    sh_putc('/');
    sh_print_dec(AEGIS_FS_MAX_FILES);
    sh_println_P(PSTR(" files"));
}

static void cmd_cat(char *name)
{
    sh_fsc.op = FS_OP_FIND;
    sh_fsc.buf = (uint8_t *)name;
    sh_fs();
    if (sh_fsc.idx == 0xFF) { sh_println_P(PSTR("not found")); return; }

    uint8_t fidx = sh_fsc.idx;

    sh_fsc.op = FS_OP_INFO;
    sh_fsc.idx = fidx;
    sh_fsc.buf = 0;
    sh_fs();
    uint16_t fsize = sh_fsc.offset;
    uint8_t fring = sh_fsc.len;

    syscall_result_t rr = aegis_syscall(SYS_GET_RING, 0, 0);
    if ((uint8_t)rr.value > fring) {
        sh_println_P(PSTR("access denied (ring)"));
        return;
    }

    uint16_t off = 0;
    uint16_t rem = fsize;
    while (rem > 0) {
        uint8_t chunk = rem > 16 ? 16 : (uint8_t)rem;
        sh_fsc.op = FS_OP_READ;
        sh_fsc.idx = fidx;
        sh_fsc.offset = off;
        sh_fsc.len = chunk;
        sh_fsc.buf = sh_rdbuf;
        sh_fs();
        uint8_t n = sh_fsc.len;
        if (n == 0) break;
        for (uint8_t i = 0; i < n; i++) {
            if (sh_rdbuf[i] >= 0x20 && sh_rdbuf[i] < 0x7F)
                sh_putc((char)sh_rdbuf[i]);
            else
                sh_putc('.');
        }
        off += n;
        rem -= n;
    }
    sh_putc('\r'); sh_putc('\n');
}

static void cmd_hexdump(char *name)
{
    sh_fsc.op = FS_OP_FIND;
    sh_fsc.buf = (uint8_t *)name;
    sh_fs();
    if (sh_fsc.idx == 0xFF) { sh_println_P(PSTR("not found")); return; }

    uint8_t fidx = sh_fsc.idx;

    sh_fsc.op = FS_OP_INFO;
    sh_fsc.idx = fidx;
    sh_fsc.buf = 0;
    sh_fs();
    uint16_t fsize = sh_fsc.offset;

    uint16_t off = 0;
    uint16_t rem = fsize;
    while (rem > 0) {
        uint8_t chunk = rem > 16 ? 16 : (uint8_t)rem;
        sh_fsc.op = FS_OP_READ;
        sh_fsc.idx = fidx;
        sh_fsc.offset = off;
        sh_fsc.len = chunk;
        sh_fsc.buf = sh_rdbuf;
        sh_fs();
        uint8_t n = sh_fsc.len;
        if (n == 0) break;

        sh_print_hex8((uint8_t)(off >> 8));
        sh_print_hex8((uint8_t)(off & 0xFF));
        sh_print_P(PSTR(": "));

        for (uint8_t i = 0; i < n; i++) {
            sh_print_hex8(sh_rdbuf[i]);
            sh_putc(' ');
        }
        for (uint8_t i = n; i < 16; i++)
            sh_print_P(PSTR("   "));

        sh_putc('|');
        for (uint8_t i = 0; i < n; i++) {
            if (sh_rdbuf[i] >= 0x20 && sh_rdbuf[i] < 0x7F)
                sh_putc((char)sh_rdbuf[i]);
            else
                sh_putc('.');
        }
        sh_putc('|');
        sh_putc('\r'); sh_putc('\n');

        off += n;
        rem -= n;
    }
}

static void cmd_touch(char *name, char *sz)
{
    uint16_t size = (uint16_t)atoi(sz);
    if (size == 0 || size > 255) { sh_println_P(PSTR("1-255")); return; }
    sh_fsc.op = FS_OP_CREATE;
    sh_fsc.buf = (uint8_t *)name;
    sh_fsc.len = (uint8_t)size;
    sh_fs();
    if (sh_fsc.idx == 0xFF) { sh_println_P(PSTR("fail")); return; }
    sh_print_P(PSTR("idx="));
    sh_print_dec(sh_fsc.idx);
    sh_putc('\r'); sh_putc('\n');
}

static void cmd_rm(char *name)
{
    sh_fsc.op = FS_OP_DELETE;
    sh_fsc.buf = (uint8_t *)name;
    syscall_result_t r = sh_fs();
    if (r.status != SYSCALL_SUCCESS)
        sh_println_P(PSTR("fail"));
    else
        sh_println_P(PSTR("ok"));
}

static void cmd_write(char *name, char *data)
{
    sh_fsc.op = FS_OP_FIND;
    sh_fsc.buf = (uint8_t *)name;
    sh_fs();
    if (sh_fsc.idx == 0xFF) { sh_println_P(PSTR("not found")); return; }

    uint8_t fidx = sh_fsc.idx;
    uint8_t len = (uint8_t)strlen(data);
    sh_fsc.op = FS_OP_WRITE;
    sh_fsc.idx = fidx;
    sh_fsc.offset = 0;
    sh_fsc.len = len;
    sh_fsc.buf = (uint8_t *)data;
    sh_fs();
    sh_print_dec(sh_fsc.len);
    sh_println_P(PSTR("B"));
}

static void cmd_mem(void)
{
    syscall_result_t r = aegis_syscall(SYS_QUERY, 0x00, 0);
    sh_print_P(PSTR("free ~"));
    sh_print_dec(r.value);
    sh_println_P(PSTR("B"));
}

static void cmd_canary(void)
{
    syscall_result_t r = aegis_syscall(SYS_QUERY, 0x01, 0);
    if (r.value) {
        sh_println_P(PSTR("CORRUPT!"));
    } else {
        sh_println_P(PSTR("OK"));
    }
}

static void cmd_tick(void)
{
    syscall_result_t r = aegis_syscall(SYS_GET_TICK, 0, 0);
    uint16_t t = r.value;
    sh_print_dec(t);
    sh_print_P(PSTR(" (~"));
    sh_print_dec((uint16_t)((uint32_t)t * AEGIS_TICK_MS / 1000));
    sh_println_P(PSTR("s)"));
}

static void cmd_stack(void)
{
    for (uint8_t i = 0; i < AEGIS_MAX_TASKS; i++) {
        syscall_result_t r = aegis_syscall(SYS_STACK_WATERMARK, i, 0);
        if (r.status != SYSCALL_SUCCESS) continue;
        sh_print_P(PSTR("T"));
        sh_print_dec(i);
        sh_print_P(PSTR(": "));
        sh_print_dec(r.value);
        sh_println_P(PSTR("B used"));
    }
}

static void cmd_gpio(char *pin_str, char *val_str)
{
    uint8_t pin = (uint8_t)atoi(pin_str);
    uint8_t val = (uint8_t)atoi(val_str);
    aegis_syscall(SYS_GPIO_MODE, pin, 1);
    syscall_result_t r = aegis_syscall(SYS_GPIO_WRITE, pin, val);
    if (r.status == SYSCALL_SUCCESS) {
        sh_print_P(PSTR("pin"));
        sh_print_dec(pin);
        sh_putc('=');
        sh_print_dec(val);
        sh_putc('\r'); sh_putc('\n');
    } else {
        sh_println_P(PSTR("err"));
    }
}

static void cmd_log(void)
{
    syscall_result_t cnt = aegis_syscall(SYS_QUERY, 0x22, 0);
    uint8_t n = (uint8_t)cnt.value;
    if (n == 0) { sh_println_P(PSTR("no entries")); return; }

    sh_println_P(PSTR("# CODE RNG INFO TICK"));
    for (uint8_t i = 0; i < n; i++) {
        syscall_result_t r0 = aegis_syscall(SYS_QUERY, 0x20, i);
        syscall_result_t r1 = aegis_syscall(SYS_QUERY, 0x21, i);
        if (r0.value == 0xFFFF) continue;

        sh_print_dec(i);
        sh_print_P(PSTR(" 0x"));
        sh_print_hex8((uint8_t)(r0.value >> 8));
        sh_print_P(PSTR("  "));
        sh_print_dec((uint8_t)(r0.value & 0xFF));
        sh_print_P(PSTR("   0x"));
        sh_print_hex8((uint8_t)(r1.value >> 8));
        sh_print_P(PSTR("  "));
        sh_print_dec((uint8_t)(r1.value & 0xFF));
        sh_putc('\r'); sh_putc('\n');
    }
}

static void cmd_passwd(void)
{
    syscall_result_t st = aegis_syscall(SYS_AUTH_STATUS, 0, 0);
    if (st.value != 0) {
        sh_print_P(PSTR("current password: "));
        char old[21];
        sh_read_line(old, 21, 0);
        uint16_t oaddr = (uint16_t)old;
        syscall_result_t vr = aegis_syscall(SYS_AUTH_VERIFY,
                                             (uint8_t)(oaddr >> 8),
                                             (uint8_t)(oaddr & 0xFF));
        if (vr.value != 1) {
            sh_println_P(PSTR("denied"));
            return;
        }
    }

    sh_print_P(PSTR("new password: "));
    char pass[21];
    uint8_t len = sh_read_line(pass, 21, 0);
    if (len == 0) { sh_println_P(PSTR("cancelled")); return; }

    sh_print_P(PSTR("confirm: "));
    char pass2[21];
    sh_read_line(pass2, 21, 0);

    if (strcmp(pass, pass2) != 0) {
        sh_println_P(PSTR("mismatch"));
        return;
    }

    uint16_t addr = (uint16_t)pass;
    aegis_syscall(SYS_AUTH_SET,
                   (uint8_t)(addr >> 8),
                   (uint8_t)(addr & 0xFF));
    sh_println_P(PSTR("password set"));
}

static void cmd_reboot(void)
{
    sh_println_P(PSTR("rebooting..."));
    aegis_syscall(SYS_QUERY, 0x03, 0);
}

static void sh_execute(void)
{
    char *argv[SHELL_MAX_ARGS];
    uint8_t argc = sh_parse(cmd_buf, argv, SHELL_MAX_ARGS);
    if (argc == 0) return;

    if (strcmp(argv[0], "help") == 0)          cmd_help();
    else if (strcmp(argv[0], "info") == 0)     cmd_info();
    else if (strcmp(argv[0], "ring") == 0)     cmd_ring();
    else if (strcmp(argv[0], "whoami") == 0)   cmd_whoami();
    else if (strcmp(argv[0], "ps") == 0)       cmd_ps();
    else if (strcmp(argv[0], "pid") == 0)      cmd_pid();
    else if (strcmp(argv[0], "kill") == 0 && argc >= 2) cmd_kill(argv[1]);
    else if (strcmp(argv[0], "ls") == 0)       cmd_ls();
    else if (strcmp(argv[0], "cat") == 0 && argc >= 2)      cmd_cat(argv[1]);
    else if (strcmp(argv[0], "hexdump") == 0 && argc >= 2)  cmd_hexdump(argv[1]);
    else if (strcmp(argv[0], "touch") == 0 && argc >= 3)    cmd_touch(argv[1], argv[2]);
    else if (strcmp(argv[0], "rm") == 0 && argc >= 2)       cmd_rm(argv[1]);
    else if (strcmp(argv[0], "write") == 0 && argc >= 3)    cmd_write(argv[1], argv[2]);
    else if (strcmp(argv[0], "mem") == 0)      cmd_mem();
    else if (strcmp(argv[0], "canary") == 0)   cmd_canary();
    else if (strcmp(argv[0], "tick") == 0)     cmd_tick();
    else if (strcmp(argv[0], "stack") == 0)    cmd_stack();
    else if (strcmp(argv[0], "gpio") == 0 && argc >= 3) cmd_gpio(argv[1], argv[2]);
    else if (strcmp(argv[0], "log") == 0)      cmd_log();
    else if (strcmp(argv[0], "passwd") == 0)   cmd_passwd();
    else if (strcmp(argv[0], "logout") == 0) {
        sh_authenticated = 0;
        sh_println_P(PSTR("logged out"));
        return;
    }
    else if (strcmp(argv[0], "reboot") == 0)   cmd_reboot();
    else {
        sh_putc('?');
        sh_print(argv[0]);
        sh_putc('\r'); sh_putc('\n');
    }
}

void shell_main(void)
{
    sh_println_P(PSTR(""));
    sh_println_P(PSTR("AEGIS Shell"));
    sh_println_P(PSTR("'help' for commands"));

    for (;;) {
        if (!sh_authenticated) {
            sh_login();
            sh_println_P(PSTR("authenticated"));
        }

        sh_prompt();

        for (;;) {
            if (sh_check_timeout()) break;

            syscall_result_t avail = aegis_syscall(SYS_UART_AVAIL, 0, 0);
            if (!avail.value) {
                aegis_syscall(SYS_YIELD, 0, 0);
                continue;
            }

            syscall_result_t rd = aegis_syscall(SYS_UART_READ, 0, 0);
            uint8_t c = (uint8_t)rd.value;

            if (c == '\n' && sh_last_cr) { sh_last_cr = 0; continue; }
            sh_last_cr = (c == '\r');

            if (c == 0x08 || c == 0x7F) {
                if (cmd_len > 0) {
                    cmd_len--;
                    sh_print_P(PSTR("\b \b"));
                }
                continue;
            }

            if (c == '\r' || c == '\n') {
                sh_putc('\r'); sh_putc('\n');
                cmd_buf[cmd_len] = '\0';
                if (cmd_len > 0) {
                    sh_update_activity();
                    sh_execute();
                    if (!sh_authenticated) break;
                }
                cmd_len = 0;
                break;
            }

            if (c >= 0x20 && c < 0x7F && cmd_len < SHELL_CMD_BUF_SIZE - 1) {
                cmd_buf[cmd_len++] = (char)c;
                sh_putc((char)c);
            }
        }
    }
}
