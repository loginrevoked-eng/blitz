#ifndef ENDIAN_H
#define ENDIAN_H

#include <stdint.h>

void write_u16_be(uint8_t *buf, uint16_t value);
void write_u32_be(uint8_t *buf, uint32_t value);
uint16_t read_u16_be(const uint8_t *buf);
uint32_t read_u32_be(const uint8_t *buf);

#endif
