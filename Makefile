# AEGSHA Makefile - ATmega328P / Arduino Uno

# MCU Configuration
MCU        = atmega328p
F_CPU      = 16000000UL
PROGRAMMER = arduino
PORT       ?= COM3
BAUD       = 115200

# Toolchain
CC         = avr-gcc
OBJCOPY    = avr-objcopy
OBJDUMP    = avr-objdump
SIZE       = avr-size
AVRDUDE    = avrdude

# Directories
SRCDIR     = src
INCDIR     = include
BUILDDIR   = build

# Source files
SOURCES    = $(SRCDIR)/boot.c \
             $(SRCDIR)/ring.c \
             $(SRCDIR)/gate.c \
             $(SRCDIR)/syscall.c \
             $(SRCDIR)/exc.c \
             $(SRCDIR)/ipl.c \
             $(SRCDIR)/task.c \
             $(SRCDIR)/memory.c \
             $(SRCDIR)/bsp.c \
             $(SRCDIR)/hypervisor.c \
             $(SRCDIR)/process.c \
             $(SRCDIR)/fs.c \
             $(SRCDIR)/shell.c \
             $(SRCDIR)/main.c

OBJECTS    = $(patsubst $(SRCDIR)/%.c,$(BUILDDIR)/%.o,$(SOURCES))
TARGET     = $(BUILDDIR)/aegsha

# Compiler Flags
CFLAGS     = -mmcu=$(MCU) \
             -DF_CPU=$(F_CPU) \
             -I$(INCDIR) \
             -Os \
             -Wall -Wextra -Werror \
             -Wstrict-prototypes \
             -std=c11 \
             -funsigned-char \
             -funsigned-bitfields \
             -fpack-struct \
             -fshort-enums \
             -ffunction-sections \
             -fdata-sections

LDFLAGS    = -mmcu=$(MCU) \
             -Wl,--gc-sections \
             -Wl,-Map=$(TARGET).map

.PHONY: all clean flash size disasm monitor

all: $(TARGET).hex size

$(BUILDDIR):
	mkdir -p $(BUILDDIR)

$(BUILDDIR)/%.o: $(SRCDIR)/%.c | $(BUILDDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJECTS)
	$(CC) $(LDFLAGS) $^ -o $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex -R .eeprom $< $@

# Flash to Arduino Uno
flash: $(TARGET).hex
	$(AVRDUDE) -c $(PROGRAMMER) -p $(MCU) -P $(PORT) -b $(BAUD) -U flash:w:$<:i

# Show memory usage
size: $(TARGET).elf
	@echo ""
	$(SIZE) --mcu=$(MCU) --format=avr $<

# Disassemble (for the curious and the masochistic)
disasm: $(TARGET).elf
	$(OBJDUMP) -d -S $< > $(TARGET).lst
	@echo "Disassembly: $(TARGET).lst"

# Serial monitor (for boot sequence output)
monitor:
	python -m serial.tools.miniterm $(PORT) 9600

# Clean build artifacts
clean:
	rm -rf $(BUILDDIR)

info:
	@echo "MCU: $(MCU), Clock: $(F_CPU), Port: $(PORT)"
	@echo "Targets: all flash size disasm monitor clean"
