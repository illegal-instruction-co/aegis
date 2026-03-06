# AEGIS

**Arduino Enterprise-Grade Isolation System**

*Because your blinking LED deserves enterprise-level security.*

---

> I implemented a 7-ring privilege separation (Ring -3 to Ring 3) on a 16MHz microcontroller with 2KB of RAM.
> It has exception handling, interrupt priority levels, a syscall table, call gates, a filesystem, a shell, process management, and IPC.
> It reproduces the legendary IRQL_NOT_LESS_OR_EQUAL blue screen on an Arduino.
> No, you should absolutely never use this in production.
> I did it because I could.

---

## What Is This?

AEGIS is a fully software-emulated, 7-ring hierarchical privilege separation architecture running on an ATmega328P (Arduino Uno). It takes concepts from x86 hardware (protection rings, call gates) and Windows NT kernel (vectored exception handling, interrupt priority, syscall dispatch) and implements all of them without any hardware support. Pure C, pointer arithmetic, manual stack management, capability tokens, and inline assembly context switching.

This is the embedded systems equivalent of running Doom on a pregnancy test.

## Architecture

```
 Ring -3 ──── Management Engine   (Direct hardware, like Intel ME)
 Ring -2 ──── System Management   (Power, watchdog, like x86 SMM)
 Ring -1 ──── Hypervisor          (Ring infrastructure, gates, like VT-x)
 Ring  0 ──── Kernel              (Syscall dispatch, scheduler, memory)
 Ring  1 ──── Drivers             (GPIO, UART, ADC, SPI, TWI, FS)
 Ring  2 ──── Services            (Middleware, protocol validation)
 Ring  3 ──── User Applications   (Your blink sketch lives here, peasant)
```

A standard Arduino sketch runs with full hardware access. AEGIS wraps every operation in a privilege validation chain that crosses up to 7 software-defined protection rings before allowing a GPIO pin to change state.

### The Scenic Route to Blinking an LED

```
[Ring  3] User calls aegis_syscall(SYS_GPIO_WRITE, 13, 1)
    │
    ├── Token integrity check (XTEA-based checksum)
    ├── Ring level verification
    ├── IPL check (<= IPL_SCHED?)
    ├── Permission bitmap check (TOKEN_PERM_GPIO set?)
    │
    ▼
[Ring  0] Kernel syscall dispatcher accepts request
    │
    ▼
[Ring -3] BSP writes to PORTB register
    │
    ├── Canary integrity check on return
    ├── Ring restoration
    │
    ▼
    LED turns on (~847 cycles later)
```

## Exception Handling

Works like Windows VEH in concept, doesn't pretend to be Win32 in API:

```c
exc_action_t my_handler(exception_record_t *record) {
    if (record->code == EXCEPTION_PRIVILEGE_VIOLATION) {
        return EXC_RESUME;   // Handled
    }
    return EXC_PASS;         // Not my problem
}
```

Exception codes:

| Code | Name | What Went Wrong |
|------|------|-----------------|
| `0x01` | `EXCEPTION_ACCESS_VIOLATION` | Touched something you shouldn't have |
| `0x02` | `EXCEPTION_STACK_OVERFLOW` | 240 bytes wasn't enough, huh? |
| `0x07` | `EXCEPTION_IPL_VIOLATION` | The IRQL_NOT_LESS_OR_EQUAL of Arduino |
| `0x08` | `EXCEPTION_CANARY_CORRUPT` | Something trampled the stack canary |
| `0x09` | `EXCEPTION_DOUBLE_FAULT` | Exception during exception. Game over |
| `0x0A` | `EXCEPTION_TOKEN_TAMPERED` | Nice try |
| `0x0B` | `EXCEPTION_FLASH_TAMPERED` | Flash CRC mismatch |
| `0x0C` | `EXCEPTION_AUTH_LOCKOUT` | Too many wrong passwords |

Unhandled exceptions trigger kernel panic: the LED blinks the exception code in a loop. A one-LED BSOD.

## Interrupt Priority Levels

Software-emulated interrupt priority, mapped to actual AVR interrupt masking:

```
IPL_NONE   (0) ── Normal execution   ── Everything enabled
IPL_SOFT   (1) ── Soft interrupts    ── Everything enabled
IPL_SCHED  (2) ── Scheduler          ── Timer0 masked
IPL_DEVICE (3) ── Device I/O         ── UART + ADC masked
IPL_CLOCK  (4) ── Timer interrupt    ── All timers masked
IPL_POWER  (5) ── Power management   ── Nearly everything masked
IPL_MAX    (6) ── Non-maskable       ── cli() (global disable)
```

Calling `task_yield()` above `IPL_SOFT` triggers `EXCEPTION_IPL_VIOLATION`. Red LED of Death.

## Capability Tokens

```
Bit [15:13]  Ring level (0-6, mapped from Ring -3 to Ring 3)
Bit [12]     GPIO permission
Bit [11]     UART permission
Bit [10]     TIMER permission
Bit [9]      ADC permission
Bit [8]      SPI permission
Bit [7:0]    Integrity checksum (XTEA-derived)
```

The checksum runs a reduced-round XTEA cipher over the upper byte mixed with secrets in flash. Tamper with a token and you get `EXCEPTION_TOKEN_TAMPERED`.

## Memory

2048 bytes total. Verified with `avr-size`:

```
Program:  20846 bytes (63.6% of flash)
Data:       782 bytes (38.2% of RAM)
```

Stack allocation per ring:

```
┌──────────────────────────┐ 0x08FF (RAMEND)
│  Ring -3 Stack (96B)     │ [CANARY]
│  Ring -2 Stack (48B)     │ [CANARY]
│  Ring -1 Stack (48B)     │ [CANARY]
│  Ring  0 Stack (64B)     │ [CANARY]
│  Ring  1 Stack (48B)     │ [CANARY]
│  Ring  2 Stack (48B)     │ [CANARY]
│  Ring  3 Stack (240B)    │ [CANARY]
├──────────────────────────┤
│  .bss / .data  (782B)   │ ← Ring tables, SCT,
│                          │   TCBs, process table,
│                          │   IPC queue, FS cache,
│                          │   shell buffer, etc.
└──────────────────────────┘ 0x0100 (RAMSTART)
```

592 bytes stacks + 782 bytes globals = 1374 bytes used. ~674 bytes free for function call frames. Tight, but it works.

## Everything Else

Things that crept in after the initial "let me just add 7 rings" idea spiraled out of control:

- **46 syscalls** in a 48-slot table. GPIO, UART, ADC, SPI, TWI, PWM, timers all behind ring checks and permission bitmaps.
- **EEPROM Filesystem.** 8 files, dual superblocks, per-file ring ownership, XTEA-encrypted data. Data lives in 1KB EEPROM, metadata cached in RAM.
- **Process Management.** Spawn, kill, exit. Parent-child. Up to 3 processes. Because apparently 2KB needs a process table.
- **IPC.** Message passing. 4-message queue, 6-byte payloads. Enough to say "hello" and not much else.
- **Interactive Shell.** UART-based, with authentication, filesystem commands, process inspection, audit log, diagnostics.
- **Authentication.** Password hashing with salt, stored in EEPROM. Lockout after 3 failed attempts. Session timeout. On an Arduino.
- **Audit Log.** Security events logged to EEPROM. Ring buffer, 8 entries. For forensics on your blinking LED.
- **Signals.** `SIG_TERM`, `SIG_USR1`, `SIG_USR2`. Like Unix, but lonelier.
- **Flash Integrity.** CRC16 over program flash at boot. Detects reflashing or corruption.
- **Context Switching.** Save/restore all 32 registers + SREG. Canary check, round-robin with sleep/wake. ~120 microseconds. FreeRTOS does it in ~4. But FreeRTOS doesn't have 7 rings.

## Boot Sequence

```
================================
  AEGIS v0.2.0 Boot Sequence
  7-Ring Privilege Separation
  ATmega328P @ 16MHz / 2KB RAM
================================

[Ring -3] ME: Hardware init OK
[Ring -3] ME: Flash CRC OK
[Ring -2] SMM: Power mgmt OK
[Ring -1] HV: Ring descriptors OK
[Ring -1] HV: Call gates installed
[Ring -1] HV: SCT registered
[Ring -1] HV: EXC chain active
[Ring  0] Kernel: Memory canaries planted
[Ring  0] Kernel: Process table ready
[Ring  0] Kernel: Audit log initialized
[Ring  0] Kernel: Timer started (10ms tick)
[Ring  0] Kernel: IPL -> IPL_NONE
[Ring  1] Drivers: GPIO ready
[Ring  1] Drivers: UART ready
[Ring  1] Drivers: ADC ready
[Ring  1] Drivers: EEPROM FS mounted
[Ring  0] Kernel: Secret file created
[Ring -2] SMM: Power check OK
[Ring  2] Services: Layer initialized
[Ring  3] User: Creating process...
[Ring  3] User: Process spawned

================================
  Boot complete. 7 rings active.
  Launching AEGIS Shell...
================================
```

## Performance

| Operation | Bare Metal | AEGIS | Overhead |
|---|---|---|---|
| GPIO Write | 0.06 us | 53 us | 883x |
| ADC Read | 104 us | 891 us | 8.5x |
| UART Byte TX | 1.04 us | 247 us | 237x |
| Context Switch | N/A | 120 us | ∞ |

## Building

```bash
make all
make flash PORT=/dev/ttyACM0    # Linux
make flash PORT=COM3            # Windows
make monitor                    # Shell (9600 baud)
make size                       # Prepare to cry
```

Needs avr-gcc, avrdude, an Arduino Uno, and a complete disregard for practicality.

## FAQ

**Q: Why?**
A: To prove that privilege separation, exception handling, interrupt priority, and syscall tables are software concepts, not hardware requirements. If you can build it on 2KB of RAM, you understand how it works.

**Q: Can I use this in production?**
A: I will personally come to your office and unplug your Arduino.

**Q: Does it actually reproduce the BSOD?**
A: Trigger `EXCEPTION_IPL_VIOLATION` and pin 13 blinks 7 times, pauses, repeats forever. Red LED of Death.

**Q: What's the double fault?**
A: Exception during exception handling. Unrecoverable. Immediate panic. Like x86, no second chances.

## Prior Art

Giants who also chose violence:

- **[M/o/Vfuscator](https://github.com/xoreaxeaxeax/movfuscator)** Compiles everything to `mov`. Because `mov` is Turing-complete.
- **Doom on a pregnancy test** The gold standard for running things where they shouldn't.
- **[TempleOS](https://templeos.org/)** An entire OS by one person, in a language he also created.

## License

MIT. Do what you want. If you put this in production, that's between you and God.

---

<p align="center">
  <i>Built with love, spite, and a massive amount of pointer arithmetic.</i>
</p>
