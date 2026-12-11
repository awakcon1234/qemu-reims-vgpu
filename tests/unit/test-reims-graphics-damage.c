/*
 * WSM (local): reims-graphics-pci's damage between two frames
 * (hw/display/reims-graphics-damage.h), which the device builds with only
 * where the library is, held on any host.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/display/reims-graphics-damage.h"

#define BAND REIMS_GRAPHICS_DAMAGE_BAND
#define BLOCK REIMS_GRAPHICS_DAMAGE_BLOCK

typedef struct Frames {
    uint32_t width, height;
    size_t a_stride, b_stride;
    uint8_t *a, *b;
    ReimsGraphicsDamageBand *bands;
} Frames;

/* Two frames with the same pixels and different padding past each row. */
static Frames frames_new(uint32_t width, uint32_t height, size_t a_pad,
                         size_t b_pad)
{
    Frames f = { .width = width, .height = height };
    uint32_t x, y;

    f.a_stride = (size_t)width * 4 + a_pad;
    f.b_stride = (size_t)width * 4 + b_pad;
    f.a = g_malloc(f.a_stride * height);
    f.b = g_malloc(f.b_stride * height);
    memset(f.a, 0xa5, f.a_stride * height);
    memset(f.b, 0x5a, f.b_stride * height);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width * 4; x++) {
            uint8_t v = g_test_rand_int_range(0, 256);

            f.a[y * f.a_stride + x] = v;
            f.b[y * f.b_stride + x] = v;
        }
    }
    f.bands = g_new(ReimsGraphicsDamageBand,
                    reims_graphics_damage_bands(height));
    return f;
}

static void frames_free(Frames *f)
{
    g_free(f->a);
    g_free(f->b);
    g_free(f->bands);
}

/* Changes one byte of pixel (x, y) in frame b. */
static void poke(Frames *f, uint32_t x, uint32_t y)
{
    f->b[y * f->b_stride + (size_t)x * 4 + (x + y) % 4] ^= 0x10;
}

static bool damage(Frames *f)
{
    return reims_graphics_damage(f->a, f->a_stride, f->b, f->b_stride,
                                 f->width, f->height, f->bands);
}

static void assert_band(Frames *f, uint32_t band, uint32_t x0, uint32_t x1)
{
    if (x1 <= x0) {
        g_assert_cmpuint(f->bands[band].x1, <=, f->bands[band].x0);
    } else {
        g_assert_cmpuint(f->bands[band].x0, ==, x0);
        g_assert_cmpuint(f->bands[band].x1, ==, x1);
    }
}

/* What the device does with the bands: b's changed columns go to a. */
static void apply(Frames *f)
{
    uint32_t band, y;

    for (band = 0; band < reims_graphics_damage_bands(f->height); band++) {
        uint32_t x0 = f->bands[band].x0, x1 = f->bands[band].x1;

        if (x1 <= x0) {
            continue;
        }
        g_assert_cmpuint(x1, <=, f->width);
        for (y = band * BAND; y < MIN((band + 1) * BAND, f->height); y++) {
            memcpy(f->a + y * f->a_stride + (size_t)x0 * 4,
                   f->b + y * f->b_stride + (size_t)x0 * 4,
                   (size_t)(x1 - x0) * 4);
        }
    }
}

static void assert_same_pixels(Frames *f)
{
    uint32_t y;

    for (y = 0; y < f->height; y++) {
        g_assert_cmpmem(f->a + y * f->a_stride, (size_t)f->width * 4,
                        f->b + y * f->b_stride, (size_t)f->width * 4);
    }
}

static void test_band_count(void)
{
    g_assert_cmpuint(reims_graphics_damage_bands(0), ==, 0);
    g_assert_cmpuint(reims_graphics_damage_bands(1), ==, 1);
    g_assert_cmpuint(reims_graphics_damage_bands(BAND), ==, 1);
    g_assert_cmpuint(reims_graphics_damage_bands(BAND + 1), ==, 2);
    g_assert_cmpuint(reims_graphics_damage_bands(1080), ==, 34);
}

/* The same pixels are no damage, whatever lies past each row's pixels. */
static void test_same(void)
{
    Frames f = frames_new(200, 70, 12, 0);
    uint32_t band;

    g_assert_false(damage(&f));
    for (band = 0; band < 3; band++) {
        assert_band(&f, band, 0, 0);
    }
    frames_free(&f);
}

/* One pixel is its block of its band, and no other band. */
static void test_one_pixel(void)
{
    Frames f = frames_new(200, 70, 0, 8);

    poke(&f, 70, 40);
    g_assert_true(damage(&f));
    assert_band(&f, 0, 0, 0);
    assert_band(&f, 1, BLOCK, 2 * BLOCK);
    assert_band(&f, 2, 0, 0);
    frames_free(&f);
}

/* The last block ends at the width, and the last band at the height. */
static void test_edges(void)
{
    Frames f = frames_new(200, 70, 0, 0);

    poke(&f, 199, 69);
    poke(&f, 0, 0);
    g_assert_true(damage(&f));
    assert_band(&f, 0, 0, BLOCK);
    assert_band(&f, 1, 0, 0);
    assert_band(&f, 2, 3 * BLOCK, 200);
    apply(&f);
    assert_same_pixels(&f);
    frames_free(&f);
}

/*
 * A band's columns span its rows' changes, whichever row comes first:
 * a later row widens them to the left and to the right, and a row that
 * changed only inside them leaves them.
 */
static void test_rows_of_a_band(void)
{
    Frames f = frames_new(640, 64, 4, 4);

    poke(&f, 300, 2);
    poke(&f, 130, 5);
    poke(&f, 500, 9);
    poke(&f, 310, 20);
    /* The second band: the right first, then the left. */
    poke(&f, 600, 33);
    poke(&f, 5, 63);
    g_assert_true(damage(&f));
    assert_band(&f, 0, 2 * BLOCK, 8 * BLOCK);
    assert_band(&f, 1, 0, 640);
    apply(&f);
    assert_same_pixels(&f);
    frames_free(&f);
}

/* A frame narrower than a block, and one row high. */
static void test_small(void)
{
    Frames f = frames_new(5, 1, 0, 0);

    g_assert_false(damage(&f));
    poke(&f, 4, 0);
    g_assert_true(damage(&f));
    assert_band(&f, 0, 0, 5);
    frames_free(&f);
}

/*
 * Whatever changed, copying the bands' columns makes the frames the same,
 * and the frames then show no damage.
 */
static void test_random(void)
{
    int round, i;

    for (round = 0; round < 200; round++) {
        uint32_t width = g_test_rand_int_range(1, 400);
        uint32_t height = g_test_rand_int_range(1, 150);
        Frames f = frames_new(width, height, g_test_rand_int_range(0, 3) * 4,
                              g_test_rand_int_range(0, 3) * 4);
        int pokes = g_test_rand_int_range(0, 12);

        for (i = 0; i < pokes; i++) {
            uint32_t x = g_test_rand_int_range(0, width);
            uint32_t y = g_test_rand_int_range(0, height);
            f.b[y * f.b_stride + (size_t)x * 4] += 1;
        }
        if (g_test_rand_bit()) {
            /* A filled rectangle too. */
            uint32_t x0 = g_test_rand_int_range(0, width);
            uint32_t y0 = g_test_rand_int_range(0, height);
            uint32_t x1 = g_test_rand_int_range(x0, width) + 1;
            uint32_t y1 = g_test_rand_int_range(y0, height) + 1;
            uint32_t y;

            for (y = y0; y < y1; y++) {
                memset(f.b + y * f.b_stride + (size_t)x0 * 4, round,
                       (size_t)(x1 - x0) * 4);
            }
        }
        damage(&f);
        apply(&f);
        assert_same_pixels(&f);
        g_assert_false(damage(&f));
        frames_free(&f);
    }
}

/*
 * A read is skipped only while the serial is the last good read's, counts
 * the display's changes, and that read is recent.
 */
static void test_read_skipped(void)
{
    /* The same serial, 99 ms on: skipped; at 100 ms it is read. */
    g_assert_true(reims_graphics_read_skipped(true, 7, 1000, 7, 1000, 100));
    g_assert_true(reims_graphics_read_skipped(true, 7, 1000, 7, 1099, 100));
    g_assert_false(reims_graphics_read_skipped(true, 7, 1000, 7, 1100, 100));
    /* A present moved the serial. */
    g_assert_false(reims_graphics_read_skipped(true, 7, 1000, 9, 1001, 100));
    /* The scanout: its changes are not counted. */
    g_assert_false(reims_graphics_read_skipped(true, 0, 1000, 0, 1001, 100));
    /* No read yet, or the last one failed. */
    g_assert_false(reims_graphics_read_skipped(false, 7, 1000, 7, 1001, 100));
    g_assert_false(reims_graphics_read_skipped(false, 0, 0, 0, 0, 100));
    /* The clock went back. */
    g_assert_false(reims_graphics_read_skipped(true, 7, 1000, 7, 999, 100));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/reims-graphics-damage/band-count", test_band_count);
    g_test_add_func("/reims-graphics-damage/same", test_same);
    g_test_add_func("/reims-graphics-damage/one-pixel", test_one_pixel);
    g_test_add_func("/reims-graphics-damage/edges", test_edges);
    g_test_add_func("/reims-graphics-damage/rows-of-a-band",
                    test_rows_of_a_band);
    g_test_add_func("/reims-graphics-damage/small", test_small);
    g_test_add_func("/reims-graphics-damage/random", test_random);
    g_test_add_func("/reims-graphics-damage/read-skipped", test_read_skipped);
    return g_test_run();
}
