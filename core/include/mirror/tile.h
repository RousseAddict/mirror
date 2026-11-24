// Dirty-tile video codec (docs/protocol.md, channel 1). Pixels are BGRA bytes
// (kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little), portrait panel order.
#ifndef MIRROR_TILE_H
#define MIRROR_TILE_H
#include <stdint.h>
#include <stddef.h>
#include "mirror/buf.h"

typedef struct menc menc;

menc *menc_new(int width, int height);
void menc_free(menc *e);
void menc_set_quality(menc *e, float jpeg_q);   // default 0.6
// Builds a FRAME payload for the changed regions (all of it when `keyframe`).
// Returns the number of rectangles (0 = nothing changed, payload left empty), -1 on error.
int menc_frame(menc *e, const uint8_t *px, size_t stride, int keyframe, uint32_t frame_id, mbuf *out);

// Applies a FRAME payload to a BGRA framebuffer of the announced size.
// Returns 0 and the union of updated pixels in *dx..*dh; -1 if the payload is malformed.
int mdec_apply(uint8_t *fb, int fbw, int fbh, size_t fbstride, const uint8_t *p, uint32_t len,
               uint32_t *frame_id, int *dx, int *dy, int *dw, int *dh);

#endif
