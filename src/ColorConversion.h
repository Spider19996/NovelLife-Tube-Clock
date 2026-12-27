#ifndef _COLOR_CONVERSION_H
#define _COLOR_CONVERSION_H

#include <stdint.h>

uint16_t hsv2rgb565(uint8_t h, uint8_t s, uint8_t v);

// The same color, with enough white mixed in to read text in it on a dark background
uint16_t readable565(uint16_t color);

#endif