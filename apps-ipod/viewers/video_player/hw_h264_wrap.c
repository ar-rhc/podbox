/* Wrappers for the decoder's open/close members. file.h #defines open and
 * close, so video_playback.c cannot name those members. */
#include <stddef.h>
#include <stdint.h>
#include "hw_h264.h"
#include "video_playback.h"

struct vpu_h264 *video_dec_open(void *buf, size_t size, int w, int h)
{
    return target_hw_h264_api.open(buf, size, w, h);
}

void video_dec_close(struct vpu_h264 *decoder)
{
    target_hw_h264_api.close(decoder);
}
