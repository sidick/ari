#include <ari/core/clip.h>

int16_t ari_clip16(int32_t sample)
{
    if (sample > INT16_MAX)
        return INT16_MAX;
    if (sample < INT16_MIN)
        return INT16_MIN;
    return (int16_t)sample;
}
