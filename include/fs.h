#ifndef AEGIS_FS_H
#define AEGIS_FS_H

#include "types.h"

void fs_format(void);
uint8_t fs_mount(void);
uint8_t fs_create(const char *name, uint16_t size, ring_level_t owner);
uint8_t fs_delete(const char *name);
uint8_t fs_find(const char *name);
uint8_t fs_read(uint8_t file_index, uint16_t offset, uint8_t *buf, uint8_t len);
uint8_t fs_write(uint8_t file_index, uint16_t offset, const uint8_t *buf, uint8_t len);
fs_file_entry_t *fs_get_entry(uint8_t index);
uint8_t fs_file_count(void);

void bsp_eeprom_write(uint16_t addr, uint8_t data);
uint8_t bsp_eeprom_read(uint16_t addr);
void bsp_eeprom_write_block(uint16_t addr, const uint8_t *buf, uint8_t len);
void bsp_eeprom_read_block(uint16_t addr, uint8_t *buf, uint8_t len);

uint16_t crc16_flash(void);
uint32_t auth_hash(const uint8_t *data, uint8_t len);

#endif
