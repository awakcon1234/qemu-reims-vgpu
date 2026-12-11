/*
 * WSM (local): the writer's side of a display's frames in shared memory
 * (hw/display/wsm-frame-shm.h holds the protocol).
 *
 * What is written where, on memory given: no dependency on Windows or on
 * QEMU's device model, so that tests/unit/test-reims-frame-shm.c holds it on
 * any host. hw/display/reims-frame-shm.c makes the mapping and its events,
 * and calls these.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_REIMS_FRAME_SHM_H
#define HW_DISPLAY_REIMS_FRAME_SHM_H

#include "qemu/atomic.h"
#include "hw/display/wsm-frame-shm.h"
#include "hw/display/reims-graphics-damage.h"

QEMU_BUILD_BUG_ON(offsetof(WsmFrameShmHeader, seq) !=
                  WSM_FRAME_SHM_OFFSET_SEQ);
QEMU_BUILD_BUG_ON(offsetof(WsmFrameShmHeader, heartbeat_ms) !=
                  WSM_FRAME_SHM_OFFSET_HEARTBEAT);
QEMU_BUILD_BUG_ON(offsetof(WsmFrameShmHeader, readers) !=
                  WSM_FRAME_SHM_OFFSET_READERS);
QEMU_BUILD_BUG_ON(offsetof(WsmFrameShmHeader, frames) !=
                  WSM_FRAME_SHM_OFFSET_FRAMES);
QEMU_BUILD_BUG_ON(sizeof(WsmFrameShmFrame) != WSM_FRAME_SHM_FRAME_SIZE);
QEMU_BUILD_BUG_ON(sizeof(WsmFrameShmHeader) != WSM_FRAME_SHM_HEADER_SIZE);
QEMU_BUILD_BUG_ON(WSM_FRAME_SHM_HEADER_SIZE > WSM_FRAME_SHM_PIXELS_OFFSET);
/* A frame of the largest size has at most this many bands, each a rect. */
QEMU_BUILD_BUG_ON((WSM_FRAME_SHM_MAX_HEIGHT + REIMS_GRAPHICS_DAMAGE_BAND - 1) /
                  REIMS_GRAPHICS_DAMAGE_BAND > WSM_FRAME_SHM_MAX_RECTS);

/*
 * Makes `h` the header of a writer that starts: `pid`, at `start_ms`,
 * display `display`. A mapping a reader kept open past the last writer holds
 * that writer's frames: its seq goes on from there, even, so that no reader
 * takes a frame number it saw for one of the new writer's, and the records
 * are cleared, so that a reader takes the next frame whole. No frame yet:
 * width and height 0.
 */
static inline void reims_frame_shm_init(WsmFrameShmHeader *h, uint32_t display,
                                        uint32_t pid, uint64_t start_ms)
{
    uint64_t seq = qatomic_read(&h->seq);
    uint32_t i;

    qatomic_set(&h->magic, 0);
    smp_wmb();
    seq = (seq + 2) & ~(uint64_t)1;
    qatomic_set(&h->seq, seq + 1);
    smp_wmb();
    h->version = WSM_FRAME_SHM_VERSION;
    h->header_size = sizeof(WsmFrameShmHeader);
    h->pixels_offset = WSM_FRAME_SHM_PIXELS_OFFSET;
    h->mapping_size = WSM_FRAME_SHM_SIZE;
    h->max_width = WSM_FRAME_SHM_MAX_WIDTH;
    h->max_height = WSM_FRAME_SHM_MAX_HEIGHT;
    h->writer_pid = pid;
    h->display = display;
    h->writer_start = start_ms;
    h->width = 0;
    h->height = 0;
    h->stride = 0;
    h->format = WSM_FRAME_SHM_FORMAT_BGRX8888;
    for (i = 0; i < WSM_FRAME_SHM_HISTORY; i++) {
        h->frames[i].seq = 0;
        h->frames[i].flags = WSM_FRAME_SHM_FRAME_WHOLE;
        h->frames[i].rect_count = 0;
    }
    qatomic_set(&h->heartbeat_ms, start_ms);
    smp_wmb();
    qatomic_set(&h->seq, seq);
    smp_wmb();
    qatomic_set(&h->magic, WSM_FRAME_SHM_MAGIC);
}

/*
 * The rectangles of the bands that changed, into `rects`: bands next to
 * each other with the same columns make one. Returns how many, or
 * WSM_FRAME_SHM_MAX_RECTS + 1 where they would be more than that.
 */
static inline uint32_t reims_frame_shm_rects(const ReimsGraphicsDamageBand *bands,
                                             uint32_t height,
                                             WsmFrameShmRect *rects)
{
    uint32_t count = 0;
    uint32_t band;

    for (band = 0; band < reims_graphics_damage_bands(height); band++) {
        uint32_t x0 = bands[band].x0;
        uint32_t x1 = bands[band].x1;
        uint32_t y0 = band * REIMS_GRAPHICS_DAMAGE_BAND;
        uint32_t y1 = MIN(y0 + REIMS_GRAPHICS_DAMAGE_BAND, height);
        WsmFrameShmRect *last = count ? &rects[count - 1] : NULL;

        if (x1 <= x0) {
            continue;
        }
        if (last && last->x == x0 && last->w == x1 - x0 &&
            last->y + last->h == y0) {
            last->h += y1 - y0;
            continue;
        }
        if (count == WSM_FRAME_SHM_MAX_RECTS) {
            return WSM_FRAME_SHM_MAX_RECTS + 1;
        }
        rects[count++] = (WsmFrameShmRect) { x0, y0, x1 - x0, y1 - y0 };
    }
    return count;
}

/*
 * Writes a frame of `width` by `height` pixels, `src` with rows width * 4
 * bytes apart, into the mapping of header `h` and pixels `dst`: where
 * `bands` (reims_graphics_damage, against the frame written before) say it
 * changed, or all of it where `bands` is NULL, the size changed or no frame
 * was written yet. A frame larger than the mapping holds is written as no
 * frame (0 by 0), which readers take for none. Returns the frame's number.
 *
 * Only one thread writes at a time: the display's reads run one at a time.
 */
static inline uint64_t reims_frame_shm_write(WsmFrameShmHeader *h,
                                             uint8_t *dst, const uint8_t *src,
                                             uint32_t width, uint32_t height,
                                             const ReimsGraphicsDamageBand *bands)
{
    uint64_t seq = qatomic_read(&h->seq);
    uint64_t n = seq / 2 + 1;
    WsmFrameShmFrame *record = &h->frames[n % WSM_FRAME_SHM_HISTORY];
    size_t stride = (size_t)width * WSM_FRAME_SHM_BPP;
    bool fits = width <= WSM_FRAME_SHM_MAX_WIDTH &&
                height <= WSM_FRAME_SHM_MAX_HEIGHT;
    bool whole = !bands || !fits || h->width != width ||
                 h->height != height || h->width == 0;
    uint32_t count = 0;
    uint32_t i, y;

    qatomic_set(&h->seq, seq + 1);
    smp_wmb();
    if (!whole) {
        count = reims_frame_shm_rects(bands, height, record->rects);
        whole = count > WSM_FRAME_SHM_MAX_RECTS;
    }
    if (!fits) {
        h->width = 0;
        h->height = 0;
        h->stride = 0;
    } else if (whole) {
        h->width = width;
        h->height = height;
        h->stride = stride;
        h->format = WSM_FRAME_SHM_FORMAT_BGRX8888;
        memcpy(dst, src, stride * height);
    } else {
        for (i = 0; i < count; i++) {
            const WsmFrameShmRect *r = &record->rects[i];

            for (y = r->y; y < r->y + r->h; y++) {
                memcpy(dst + y * stride + (size_t)r->x * WSM_FRAME_SHM_BPP,
                       src + y * stride + (size_t)r->x * WSM_FRAME_SHM_BPP,
                       (size_t)r->w * WSM_FRAME_SHM_BPP);
            }
        }
    }
    record->flags = whole ? WSM_FRAME_SHM_FRAME_WHOLE : 0;
    record->rect_count = whole ? 0 : count;
    record->seq = n * 2;
    smp_wmb();
    qatomic_set(&h->seq, n * 2);
    return n;
}

/*
 * Whether reader slot `i` wants frames at `now_ms`: taken, and looked at
 * less than WSM_FRAME_SHM_ACTIVE_MS ago.
 */
static inline bool reims_frame_shm_reader_active(WsmFrameShmHeader *h,
                                                 uint32_t i, uint64_t now_ms)
{
    uint64_t active = qatomic_read(&h->readers[i].active_ms);

    /* The reader's clock is the same; it may have looked since now_ms. */
    return qatomic_read(&h->readers[i].pid) != 0 &&
           (active >= now_ms || now_ms - active < WSM_FRAME_SHM_ACTIVE_MS);
}

/* ------ The device's side, hw/display/reims-frame-shm.c ------ */

typedef struct ReimsFrameShm ReimsFrameShm;

/*
 * The mapping of display `display`, whose frames `con` shows, where the
 * environment's WSM_FRAMEBUFFER_SHM asks for one; NULL otherwise, or where it
 * could not be made (said with a warning: the device goes on without). Its
 * console listener reads the display while a reader wants frames. Under the
 * BQL, at realize.
 */
ReimsFrameShm *reims_frame_shm_new(uint32_t display, QemuConsole *con);

/*
 * A read's frame (see reims_frame_shm_write), from the read's thread. The
 * readers' events are set after it.
 */
void reims_frame_shm_publish(ReimsFrameShm *shm, const uint8_t *pixels,
                             uint32_t width, uint32_t height,
                             const ReimsGraphicsDamageBand *bands);

/* Ends the listener, under the BQL, before the console closes. */
void reims_frame_shm_detach(ReimsFrameShm *shm);

/* Frees the mapping, once no read runs (none publishes any more). */
void reims_frame_shm_free(ReimsFrameShm *shm);

#endif /* HW_DISPLAY_REIMS_FRAME_SHM_H */
