#ifndef ARI_CORE_CLIP_H
#define ARI_CORE_CLIP_H

#include <stdint.h>

/* Clip a 32-bit mix accumulator to the signed 16-bit sample range. */
int16_t ari_clip16(int32_t sample);

#endif
