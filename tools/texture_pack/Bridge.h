/* What TextureUpscale.swift uses from C: the runtime's own dump format and decoder,
 * the BC7 decoder for the round-trip check, and the SDK's BC7 encoder. */
#include <AppleTextureEncoder.h>
#include "bc7_alpha.h"
#include "rsx_hd_textures.h"
#include "rsx_texture_layout.h"
#define BCDECDEF static inline
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"
