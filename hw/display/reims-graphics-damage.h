/*
 * WSM (local): what changed between two frames of a display, as rectangles.
 *
 * reims-graphics-pci reads each display back whole. It used to copy every
 * frame read into the console's surface and report the whole surface
 * updated, under the BQL, so each read cost the main loop a copy of the
 * frame and the VNC server a compare of it, whatever had changed. Measured
 * on a 1920x1080 guest at 120 Hz with 8% of the screen changing per frame
 * (117 reads a second): QEMU's main thread ran at 36% of a core.
 *
 * The frame is cut into bands of REIMS_GRAPHICS_DAMAGE_BAND rows. Each band
 * that changed gives one rectangle: the band's rows, and the columns from
 * the first to the last changed pixel of any of its rows, widened to
 * REIMS_GRAPHICS_DAMAGE_BLOCK pixels. Only those rectangles are copied and
 * reported.
 *
 * The file also holds the rule by which a read of a display is skipped
 * (reims_graphics_read_skipped).
 *
 * All of it is inline, with no dependency on QEMU's device model, so that
 * tests/unit/test-reims-graphics-damage.c holds it on any host.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_REIMS_GRAPHICS_DAMAGE_H
#define HW_DISPLAY_REIMS_GRAPHICS_DAMAGE_H

/* Rows in a band. */
#define REIMS_GRAPHICS_DAMAGE_BAND 32
/* Pixels a rectangle's left and right edges are widened to. */
#define REIMS_GRAPHICS_DAMAGE_BLOCK 64
/* Bytes in a pixel: x8r8g8b8. */
#define REIMS_GRAPHICS_DAMAGE_BPP 4

/* A band's changed columns, [x0, x1): none where x1 <= x0. */
typedef struct ReimsGraphicsDamageBand {
    uint32_t x0;
    uint32_t x1;
} ReimsGraphicsDamageBand;

/* How many bands a frame of `height` rows has. */
static inline uint32_t reims_graphics_damage_bands(uint32_t height)
{
    return height / REIMS_GRAPHICS_DAMAGE_BAND +
           (height % REIMS_GRAPHICS_DAMAGE_BAND ? 1 : 0);
}

/*
 * The first pixel of the block holding the first difference between the
 * pixels [from, to) of rows a and b, or `to` where they are the same.
 * Blocks are counted from pixel 0.
 */
static inline uint32_t reims_graphics_damage_first(const uint8_t *a,
                                                   const uint8_t *b,
                                                   uint32_t from, uint32_t to)
{
    const uint32_t bpp = REIMS_GRAPHICS_DAMAGE_BPP;
    uint32_t x = from;

    if (from >= to ||
        !memcmp(a + (size_t)from * bpp, b + (size_t)from * bpp,
                (size_t)(to - from) * bpp)) {
        return to;
    }
    while (x < to) {
        uint32_t start = x - x % REIMS_GRAPHICS_DAMAGE_BLOCK;
        uint32_t end = MIN(start + REIMS_GRAPHICS_DAMAGE_BLOCK, to);

        if (memcmp(a + (size_t)x * bpp, b + (size_t)x * bpp,
                   (size_t)(end - x) * bpp)) {
            return MAX(start, from);
        }
        x = end;
    }
    return to;
}

/*
 * The end of the block holding the last difference between the pixels
 * [from, to) of rows a and b, at most `width`, or `from` where they are the
 * same.
 */
static inline uint32_t reims_graphics_damage_last(const uint8_t *a,
                                                  const uint8_t *b,
                                                  uint32_t from, uint32_t to,
                                                  uint32_t width)
{
    const uint32_t bpp = REIMS_GRAPHICS_DAMAGE_BPP;
    uint32_t x = to;

    if (from >= to ||
        !memcmp(a + (size_t)from * bpp, b + (size_t)from * bpp,
                (size_t)(to - from) * bpp)) {
        return from;
    }
    while (x > from) {
        uint32_t start = MAX((x - 1) - (x - 1) % REIMS_GRAPHICS_DAMAGE_BLOCK,
                             from);

        if (memcmp(a + (size_t)start * bpp, b + (size_t)start * bpp,
                   (size_t)(x - start) * bpp)) {
            return MIN(start - start % REIMS_GRAPHICS_DAMAGE_BLOCK +
                       REIMS_GRAPHICS_DAMAGE_BLOCK, width);
        }
        x = start;
    }
    return from;
}

/*
 * What differs between frames a and b, of `width` by `height` pixels with
 * rows a_stride and b_stride bytes apart: bands[i] takes band i's changed
 * columns, for each of reims_graphics_damage_bands(height) bands. Returns
 * whether any band changed.
 *
 * A row that did not change costs one compare of it. A row of a band whose
 * columns [x0, x1) are known to have changed is compared only outside them.
 */
static inline bool reims_graphics_damage(const uint8_t *a, size_t a_stride,
                                         const uint8_t *b, size_t b_stride,
                                         uint32_t width, uint32_t height,
                                         ReimsGraphicsDamageBand *bands)
{
    bool any = false;
    uint32_t y;

    for (y = 0; y < height; y++) {
        ReimsGraphicsDamageBand *band = &bands[y / REIMS_GRAPHICS_DAMAGE_BAND];
        const uint8_t *ra = a + (size_t)y * a_stride;
        const uint8_t *rb = b + (size_t)y * b_stride;

        if (y % REIMS_GRAPHICS_DAMAGE_BAND == 0) {
            band->x0 = width;
            band->x1 = 0;
        }
        if (band->x1 <= band->x0) {
            /* Nothing of the band changed so far: the whole row counts. */
            uint32_t first = reims_graphics_damage_first(ra, rb, 0, width);

            if (first < width) {
                band->x0 = first;
                band->x1 = reims_graphics_damage_last(ra, rb, first, width,
                                                      width);
                any = true;
            }
        } else {
            band->x0 = reims_graphics_damage_first(ra, rb, 0, band->x0);
            band->x1 = reims_graphics_damage_last(ra, rb, band->x1, width,
                                                  width);
        }
    }
    return any;
}

/*
 * Whether a display needs no read at `now_ms`: its last read ended well
 * (`known`), the display's serial (rvg_graphics_device_display_serial_at)
 * is the one taken before that read and counts the display's changes (it
 * is not 0), and that read started less than `max_age_ms` ago. A clock
 * that went back reads.
 */
static inline bool reims_graphics_read_skipped(bool known,
                                               uint64_t read_serial,
                                               int64_t read_ms,
                                               uint64_t serial,
                                               int64_t now_ms,
                                               int64_t max_age_ms)
{
    return known && serial != 0 && serial == read_serial &&
           now_ms >= read_ms && now_ms - read_ms < max_age_ms;
}

#endif /* HW_DISPLAY_REIMS_GRAPHICS_DAMAGE_H */
