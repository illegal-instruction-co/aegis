#include "../include/aegis.h"
#include "../include/fs.h"

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>

#include <string.h>

static fs_file_entry_t file_table[AEGIS_FS_MAX_FILES];
static uint8_t file_count = 0;
static uint16_t free_offset = 0;
static uint8_t mounted = 0;
static uint8_t sb_seq = 0;

extern system_state_t g_system_state;

static const uint32_t xtea_key[4] PROGMEM = {
    0xA3E1D7B2UL, 0x5C9F4E68UL, 0x1B7A03D5UL, 0xE842F196UL
};

static void xtea_encrypt_block(uint32_t v[2])
{
    uint32_t k[4];
    for (uint8_t i = 0; i < 4; i++)
        k[i] = pgm_read_dword(&xtea_key[i]);

    uint32_t v0 = v[0], v1 = v[1];
    uint32_t sum = 0;
    for (uint8_t i = 0; i < AEGIS_XTEA_ROUNDS; i++) {
        v0 += (((v1 << 4) ^ (v1 >> 5)) + v1) ^ (sum + k[sum & 3]);
        sum += AEGIS_XTEA_DELTA;
        v1 += (((v0 << 4) ^ (v0 >> 5)) + v0) ^ (sum + k[(sum >> 11) & 3]);
    }
    v[0] = v0;
    v[1] = v1;
}

static uint8_t xtea_keystream(uint8_t file_index, uint16_t offset)
{
    uint32_t v[2];
    v[0] = (uint32_t)(offset >> 3);
    v[1] = 0xAE0150AFUL ^ ((uint32_t)file_index << 16);
    xtea_encrypt_block(v);
    return ((uint8_t *)v)[offset & 7];
}

void bsp_eeprom_write(uint16_t addr, uint8_t data)
{
    if (addr >= AEGIS_EEPROM_SIZE) return;

    while (EECR & (1 << EEPE))
        ;

    EEAR = addr;
    EEDR = data;

    uint8_t sreg = SREG;
    cli();
    EECR |= (1 << EEMPE);
    EECR |= (1 << EEPE);
    SREG = sreg;
}

uint8_t bsp_eeprom_read(uint16_t addr)
{
    if (addr >= AEGIS_EEPROM_SIZE) return 0xFF;

    while (EECR & (1 << EEPE))
        ;

    EEAR = addr;
    EECR |= (1 << EERE);
    return EEDR;
}

void bsp_eeprom_write_block(uint16_t addr, const uint8_t *buf, uint8_t len)
{
    for (uint8_t i = 0; i < len; i++)
        bsp_eeprom_write(addr + i, buf[i]);
}

void bsp_eeprom_read_block(uint16_t addr, uint8_t *buf, uint8_t len)
{
    for (uint8_t i = 0; i < len; i++)
        buf[i] = bsp_eeprom_read(addr + i);
}

static void fs_eeprom_write_data(uint8_t file_index, uint16_t data_offset, uint8_t byte)
{
    byte ^= xtea_keystream(file_index, data_offset);
    bsp_eeprom_write(AEGIS_FS_DATA_START + data_offset, byte);
}

static uint8_t fs_eeprom_read_data(uint8_t file_index, uint16_t data_offset)
{
    uint8_t byte = bsp_eeprom_read(AEGIS_FS_DATA_START + data_offset);
    return byte ^ xtea_keystream(file_index, data_offset);
}

static void fs_write_superblock(void)
{
    uint16_t sb_addr = (sb_seq & 1) ? AEGIS_FS_SUPERBLOCK_B : AEGIS_FS_SUPERBLOCK_A;
    sb_seq++;

    uint16_t magic = AEGIS_FS_MAGIC;
    bsp_eeprom_write(sb_addr + 0, (uint8_t)(magic & 0xFF));
    bsp_eeprom_write(sb_addr + 1, (uint8_t)(magic >> 8));
    bsp_eeprom_write(sb_addr + 2, file_count);
    bsp_eeprom_write(sb_addr + 3, (uint8_t)(free_offset & 0xFF));
    bsp_eeprom_write(sb_addr + 4, (uint8_t)(free_offset >> 8));
    bsp_eeprom_write(sb_addr + 5, sb_seq);
}

static uint8_t fs_read_superblock_at(uint16_t addr, uint8_t *fc, uint16_t *fo, uint8_t *seq)
{
    uint16_t magic = bsp_eeprom_read(addr + 0) |
                     ((uint16_t)bsp_eeprom_read(addr + 1) << 8);
    if (magic != AEGIS_FS_MAGIC)
        return 0;
    *fc = bsp_eeprom_read(addr + 2);
    *fo = bsp_eeprom_read(addr + 3) | ((uint16_t)bsp_eeprom_read(addr + 4) << 8);
    *seq = bsp_eeprom_read(addr + 5);
    return 1;
}

static void fs_write_entry(uint8_t index)
{
    uint16_t addr = AEGIS_FS_FILETABLE + ((uint16_t)index * AEGIS_FS_ENTRY_SIZE);
    fs_file_entry_t *e = &file_table[index];

    bsp_eeprom_write_block(addr, (const uint8_t *)e->name, AEGIS_FS_NAME_LEN);
    bsp_eeprom_write(addr + 8, (uint8_t)(e->offset & 0xFF));
    bsp_eeprom_write(addr + 9, (uint8_t)(e->offset >> 8));
    bsp_eeprom_write(addr + 10, (uint8_t)(e->size & 0xFF));
    bsp_eeprom_write(addr + 11, (uint8_t)(e->size >> 8));
    bsp_eeprom_write(addr + 12, e->ring_owner);
    bsp_eeprom_write(addr + 13, e->flags);
    bsp_eeprom_write(addr + 14, 0);
    bsp_eeprom_write(addr + 15, 0);
}

static void fs_read_entry(uint8_t index)
{
    uint16_t addr = AEGIS_FS_FILETABLE + ((uint16_t)index * AEGIS_FS_ENTRY_SIZE);
    fs_file_entry_t *e = &file_table[index];

    bsp_eeprom_read_block(addr, (uint8_t *)e->name, AEGIS_FS_NAME_LEN);
    e->offset = bsp_eeprom_read(addr + 8) | ((uint16_t)bsp_eeprom_read(addr + 9) << 8);
    e->size = bsp_eeprom_read(addr + 10) | ((uint16_t)bsp_eeprom_read(addr + 11) << 8);
    e->ring_owner = bsp_eeprom_read(addr + 12);
    e->flags = bsp_eeprom_read(addr + 13);
}

void fs_format(void)
{
    memset(file_table, 0, sizeof(file_table));
    file_count = 0;
    free_offset = 0;
    sb_seq = 0;

    fs_write_superblock();

    for (uint8_t i = 0; i < AEGIS_FS_MAX_FILES; i++) {
        fs_write_entry(i);
    }

    mounted = 1;
}

uint8_t fs_mount(void)
{
    uint8_t fc_a, fc_b, seq_a = 0, seq_b = 0;
    uint16_t fo_a, fo_b;
    uint8_t valid_a = fs_read_superblock_at(AEGIS_FS_SUPERBLOCK_A, &fc_a, &fo_a, &seq_a);
    uint8_t valid_b = fs_read_superblock_at(AEGIS_FS_SUPERBLOCK_B, &fc_b, &fo_b, &seq_b);

    if (!valid_a && !valid_b) {
        fs_format();
        return 1;
    }

    if (valid_a && valid_b) {
        int8_t diff = (int8_t)(seq_b - seq_a);
        if (diff > 0) {
            file_count = fc_b; free_offset = fo_b; sb_seq = seq_b;
        } else {
            file_count = fc_a; free_offset = fo_a; sb_seq = seq_a;
        }
    } else if (valid_a) {
        file_count = fc_a; free_offset = fo_a; sb_seq = seq_a;
    } else {
        file_count = fc_b; free_offset = fo_b; sb_seq = seq_b;
    }

    if (file_count > AEGIS_FS_MAX_FILES || free_offset > AEGIS_FS_DATA_SIZE) {
        fs_format();
        return 1;
    }

    for (uint8_t i = 0; i < AEGIS_FS_MAX_FILES; i++) {
        fs_read_entry(i);
        if (file_table[i].name[0] != '\0') {
            if (file_table[i].offset + file_table[i].size > AEGIS_FS_DATA_SIZE ||
                file_table[i].ring_owner >= AEGIS_RING_COUNT) {
                fs_format();
                return 1;
            }
        }
    }

    mounted = 1;
    return 0;
}

uint8_t fs_create(const char *name, uint16_t size, ring_level_t owner)
{
    if (!mounted) return 0xFF;
    if (file_count >= AEGIS_FS_MAX_FILES) return 0xFF;
    if (size == 0 || (free_offset + size) > AEGIS_FS_DATA_SIZE) return 0xFF;

    if (fs_find(name) != 0xFF) return 0xFF;

    uint8_t slot = 0xFF;
    for (uint8_t i = 0; i < AEGIS_FS_MAX_FILES; i++) {
        if (file_table[i].name[0] == '\0') {
            slot = i;
            break;
        }
    }
    if (slot == 0xFF) return 0xFF;

    memset(&file_table[slot], 0, sizeof(fs_file_entry_t));
    strncpy(file_table[slot].name, name, AEGIS_FS_NAME_LEN - 1);
    file_table[slot].name[AEGIS_FS_NAME_LEN - 1] = '\0';
    file_table[slot].offset = free_offset;
    file_table[slot].size = size;
    file_table[slot].ring_owner = owner;
    file_table[slot].flags = 0x01;

    free_offset += size;
    file_count++;

    fs_write_entry(slot);
    fs_write_superblock();

    return slot;
}

/* NOTE: Arena allocator only the last file's space is reclaimed on delete.
   Deleting files in the middle causes permanent space loss until fs_format(). */
uint8_t fs_delete(const char *name)
{
    if (!mounted) return 1;

    uint8_t idx = fs_find(name);
    if (idx == 0xFF) return 1;

    if (g_system_state.current_ring > file_table[idx].ring_owner) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, idx);
        return 1;
    }

    if (file_table[idx].offset + file_table[idx].size == free_offset) {
        free_offset = file_table[idx].offset;
    }

    memset(&file_table[idx], 0, sizeof(fs_file_entry_t));
    if (file_count > 0)
        file_count--;

    fs_write_entry(idx);
    fs_write_superblock();

    return 0;
}

uint8_t fs_find(const char *name)
{
    for (uint8_t i = 0; i < AEGIS_FS_MAX_FILES; i++) {
        if (file_table[i].name[0] != '\0' &&
            strncmp(file_table[i].name, name, AEGIS_FS_NAME_LEN) == 0)
            return i;
    }
    return 0xFF;
}

uint8_t fs_read(uint8_t file_index, uint16_t offset, uint8_t *buf, uint8_t len)
{
    if (!mounted || file_index >= AEGIS_FS_MAX_FILES)
        return 0;
    if (file_table[file_index].name[0] == '\0')
        return 0;

    fs_file_entry_t *f = &file_table[file_index];

    if (g_system_state.current_ring > f->ring_owner) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, file_index);
        return 0;
    }

    if (offset >= f->size) return 0;
    if (offset + len > f->size)
        len = (uint8_t)(f->size - offset);

    for (uint8_t i = 0; i < len; i++)
        buf[i] = fs_eeprom_read_data(file_index, f->offset + offset + i);
    return len;
}

uint8_t fs_write(uint8_t file_index, uint16_t offset, const uint8_t *buf, uint8_t len)
{
    if (!mounted || file_index >= AEGIS_FS_MAX_FILES)
        return 0;
    if (file_table[file_index].name[0] == '\0')
        return 0;

    fs_file_entry_t *f = &file_table[file_index];

    if (g_system_state.current_ring > f->ring_owner) {
        exc_raise(EXCEPTION_PRIVILEGE_VIOLATION,
                  g_system_state.current_ring, 0, file_index);
        return 0;
    }

    if (offset >= f->size) return 0;
    if (offset + len > f->size)
        len = (uint8_t)(f->size - offset);

    for (uint8_t i = 0; i < len; i++)
        fs_eeprom_write_data(file_index, f->offset + offset + i, buf[i]);
    return len;
}

fs_file_entry_t *fs_get_entry(uint8_t index)
{
    if (index >= AEGIS_FS_MAX_FILES || file_table[index].name[0] == '\0')
        return (fs_file_entry_t *)0;
    return &file_table[index];
}

uint8_t fs_file_count(void)
{
    return file_count;
}

uint16_t crc16_flash(void)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t addr = 0; addr < 32768U; addr++) {
        uint8_t byte = pgm_read_byte(addr);
        crc ^= (uint16_t)byte;
        for (uint8_t i = 0; i < 8; i++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xA001;
            else crc >>= 1;
        }
    }
    return crc;
}

uint32_t auth_hash(const uint8_t *data, uint8_t len)
{
    uint16_t salt = bsp_eeprom_read(AEGIS_AUTH_SALT_ADDR) |
                    ((uint16_t)bsp_eeprom_read(AEGIS_AUTH_SALT_ADDR + 1) << 8);
    uint32_t v[2] = { (uint32_t)len | ((uint32_t)salt << 16), 0xAE0150AFUL };
    xtea_encrypt_block(v);
    for (uint8_t i = 0; i < len; i++) {
        ((uint8_t *)&v[0])[i & 3] ^= data[i];
        if ((i & 3) == 3 || i == len - 1)
            xtea_encrypt_block(v);
    }
    return v[0];
}
