#ifndef BC7_ALPHA_H
#define BC7_ALPHA_H
#include <stdint.h>
/* `block` holds a valid BC7 block for the 4x4 RGBA8 texels; it is replaced when a closer one is found. */
void bc7_alpha_block(const uint8_t texels[64], uint8_t block[16]);
#endif
