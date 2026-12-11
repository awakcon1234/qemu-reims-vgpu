/*
 * WSM (local): a display's frames in shared memory: the layout WSM relies on
 * (hw/display/wsm-frame-shm.h) and the writer's side
 * (hw/display/reims-frame-shm.h), against a reader that follows the
 * protocol, held on any host.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/display/reims-frame-shm.h"

#define BAND REIMS_GRAPHICS_DAMAGE_BAND

/* The offsets WSM's copy of the header has: a change here is a new version. */
static void test_layout(void)
{
    g_assert_cmpuint(WSM_FRAME_SHM_MAGIC, ==, 0x4D534657u);
    g_assert_cmpuint(WSM_FRAME_SHM_VERSION, ==, 2);
    g_assert_cmpuint(sizeof(WsmFrameShmRect), ==, 16);
    g_assert_cmpuint(sizeof(WsmFrameShmReader), ==, 16);
    g_assert_cmpuint(sizeof(WsmFrameShmFrame), ==, 4112);
    g_assert_cmpuint(sizeof(WsmFrameShmHeader), ==, 33280);
    g_assert_cmpuint(WSM_FRAME_SHM_HEADER_SIZE_V1, ==, 33152);
    g_assert_cmpuint(sizeof(WsmFrameShmGpuSlot), ==, 24);
    g_assert_cmpuint(sizeof(WsmFrameShmGpu), ==, 128);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, magic), ==, 0);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, version), ==, 4);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, header_size), ==, 8);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, pixels_offset), ==, 12);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, mapping_size), ==, 16);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, max_width), ==, 24);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, max_height), ==, 28);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, writer_pid), ==, 32);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, display), ==, 36);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, writer_start), ==, 40);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, seq), ==, 48);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, width), ==, 56);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, height), ==, 60);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, stride), ==, 64);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, format), ==, 68);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, heartbeat_ms), ==, 72);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, readers), ==, 128);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, readers[1].active_ms), ==,
                     152);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, frames), ==, 256);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, frames[1].rects[2].h), ==,
                     256 + 4112 + 16 + 2 * 16 + 12);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu), ==, 33152);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.caps), ==, 33152 + 8);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.imported), ==, 33152 + 12);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.import_status), ==,
                     33152 + 16);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.consumer_pid), ==,
                     33152 + 24);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.generation), ==,
                     33152 + 28);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.width), ==, 33152 + 32);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.bind_flags), ==,
                     33152 + 44);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.active_ms), ==,
                     33152 + 48);
    g_assert_cmpuint(offsetof(WsmFrameShmHeader, gpu.slots[2].handle), ==,
                     33152 + 56 + 2 * 24 + 16);
    g_assert_cmpuint(WSM_FRAME_SHM_PIXELS_OFFSET, ==, 65536);
    g_assert_cmpuint(WSM_FRAME_SHM_SIZE, ==, 65536ull + 4096 * 2160 * 4);
}

/* A mapping in memory, of frames up to max_w by max_h. */
typedef struct Shm {
    WsmFrameShmHeader *h;
    uint8_t *pixels;
    uint32_t max_w, max_h;
} Shm;

static Shm shm_new(void)
{
    Shm m;

    m.h = g_malloc0(sizeof(WsmFrameShmHeader));
    m.pixels = g_malloc0((size_t)WSM_FRAME_SHM_MAX_WIDTH *
                         WSM_FRAME_SHM_MAX_HEIGHT * 4);
    reims_frame_shm_init(m.h, 0, 1234, 5000);
    return m;
}

static void shm_free(Shm *m)
{
    g_free(m->h);
    g_free(m->pixels);
}

static void test_init(void)
{
    Shm m = shm_new();

    g_assert_cmpuint(m.h->magic, ==, WSM_FRAME_SHM_MAGIC);
    g_assert_cmpuint(m.h->version, ==, WSM_FRAME_SHM_VERSION);
    g_assert_cmpuint(m.h->header_size, ==, sizeof(WsmFrameShmHeader));
    g_assert_cmpuint(m.h->pixels_offset, ==, WSM_FRAME_SHM_PIXELS_OFFSET);
    g_assert_cmpuint(m.h->mapping_size, ==, WSM_FRAME_SHM_SIZE);
    g_assert_cmpuint(m.h->writer_pid, ==, 1234);
    g_assert_cmpuint(m.h->writer_start, ==, 5000);
    g_assert_cmpuint(m.h->heartbeat_ms, ==, 5000);
    g_assert_cmpuint(m.h->seq, ==, 2);
    g_assert_cmpuint(m.h->width, ==, 0);

    /* A writer after another: the numbers go on, the records are gone. */
    m.h->seq = 41; /* the last one stopped in a frame */
    m.h->frames[3].seq = 40;
    m.h->frames[3].flags = 0;
    m.h->gpu.caps = WSM_FRAME_SHM_GPU_EXPORTS;
    m.h->gpu.generation = 5;
    m.h->gpu.imported = 5;
    m.h->gpu.consumer_pid = 77;
    m.h->gpu.slots[1].state = WSM_FRAME_SHM_SLOT_READY;
    m.h->gpu.slots[1].handle = 0x1234;
    reims_frame_shm_init(m.h, 0, 99, 7000);
    /* The last writer's textures were its own: none, and the adapter asked. */
    g_assert_cmpuint(m.h->gpu.caps, ==, 0);
    g_assert_cmpuint(m.h->gpu.generation, ==, 0);
    g_assert_cmpuint(m.h->gpu.imported, ==, 0);
    g_assert_cmpuint(m.h->gpu.slots[1].state, ==, WSM_FRAME_SHM_SLOT_FREE);
    g_assert_cmpuint(m.h->gpu.slots[1].handle, ==, 0);
    g_assert_cmpuint(m.h->gpu.consumer_pid, ==, 77);
    g_assert_cmpuint(m.h->seq, ==, 42);
    g_assert_cmpuint(m.h->frames[3].seq, ==, 0);
    g_assert_cmpuint(m.h->frames[3].flags, ==, WSM_FRAME_SHM_FRAME_WHOLE);
    g_assert_cmpuint(m.h->writer_pid, ==, 99);
    shm_free(&m);
}

/* Bands next to each other with the same columns make one rectangle. */
static void test_rects(void)
{
    ReimsGraphicsDamageBand bands[6] = {
        { 64, 128 }, { 64, 128 }, { 10, 0 }, { 0, 640 }, { 0, 640 },
        { 0, 64 },
    };
    WsmFrameShmRect rects[WSM_FRAME_SHM_MAX_RECTS];
    uint32_t n = reims_frame_shm_rects(bands, 5 * BAND + 7, rects);

    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpuint(rects[0].x, ==, 64);
    g_assert_cmpuint(rects[0].y, ==, 0);
    g_assert_cmpuint(rects[0].w, ==, 64);
    g_assert_cmpuint(rects[0].h, ==, 2 * BAND);
    g_assert_cmpuint(rects[1].y, ==, 3 * BAND);
    g_assert_cmpuint(rects[1].h, ==, 2 * BAND);
    g_assert_cmpuint(rects[1].w, ==, 640);
    /* The last band is short. */
    g_assert_cmpuint(rects[2].y, ==, 5 * BAND);
    g_assert_cmpuint(rects[2].h, ==, 7);
    g_assert_cmpuint(rects[2].w, ==, 64);
}

/* More rectangles than a record holds: the frame is whole. */
static void test_rects_overflow(void)
{
    uint32_t count = WSM_FRAME_SHM_MAX_RECTS + 1;
    ReimsGraphicsDamageBand *bands = g_new(ReimsGraphicsDamageBand, count);
    WsmFrameShmRect *rects = g_new(WsmFrameShmRect, WSM_FRAME_SHM_MAX_RECTS);
    uint32_t i;

    for (i = 0; i < count; i++) {
        bands[i].x0 = i % 2 ? 0 : 64;
        bands[i].x1 = 128;
    }
    g_assert_cmpuint(reims_frame_shm_rects(bands, count * BAND, rects), ==,
                     WSM_FRAME_SHM_MAX_RECTS + 1);
    g_assert_cmpuint(reims_frame_shm_rects(bands, (count - 1) * BAND, rects),
                     ==, WSM_FRAME_SHM_MAX_RECTS);
    g_free(bands);
    g_free(rects);
}

/* Fills frame k's change into a width by height frame. */
static void change(uint8_t *frame, uint32_t width, uint32_t height,
                   uint64_t k)
{
    GRand *rand = g_rand_new_with_seed((guint32)k * 2654435761u + 1);
    uint32_t x0 = g_rand_int_range(rand, 0, width);
    uint32_t y0 = g_rand_int_range(rand, 0, height);
    uint32_t x1 = g_rand_int_range(rand, x0, width) + 1;
    uint32_t y1 = MIN(g_rand_int_range(rand, y0, height) + 1,
                      y0 + 1 + g_rand_int_range(rand, 0, BAND * 2));
    uint32_t value = (uint32_t)k * 0x9e3779b1u;
    uint32_t x, y;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            memcpy(frame + ((size_t)y * width + x) * 4, &value, 4);
        }
    }
    g_rand_free(rand);
}

/*
 * Frames written after the first copy only what changed, and record it: the
 * pixels are the frame's after each, and a new size is whole.
 */
static void test_write(void)
{
    Shm m = shm_new();
    uint32_t w = 300, h = 100;
    uint8_t *surface = g_malloc0((size_t)w * h * 4);
    uint8_t *frame = g_malloc0((size_t)w * h * 4);
    ReimsGraphicsDamageBand bands[4];
    WsmFrameShmFrame *record;
    uint64_t n;
    uint32_t k;

    change(frame, w, h, 1);
    n = reims_frame_shm_write(m.h, m.pixels, frame, w, h, bands);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpuint(m.h->seq, ==, 4);
    g_assert_cmpuint(m.h->width, ==, w);
    g_assert_cmpuint(m.h->stride, ==, w * 4);
    record = &m.h->frames[n % WSM_FRAME_SHM_HISTORY];
    g_assert_cmpuint(record->seq, ==, 4);
    g_assert_cmpuint(record->flags, ==, WSM_FRAME_SHM_FRAME_WHOLE);
    g_assert_cmpmem(m.pixels, w * h * 4, frame, w * h * 4);
    memcpy(surface, frame, (size_t)w * h * 4);

    for (k = 2; k < 50; k++) {
        /* Pixels outside the changes stay as they were. */
        change(frame, w, h, k);
        g_assert_true(reims_graphics_damage(surface, w * 4, frame, w * 4, w,
                                            h, bands));
        n = reims_frame_shm_write(m.h, m.pixels, frame, w, h, bands);
        record = &m.h->frames[n % WSM_FRAME_SHM_HISTORY];
        g_assert_cmpuint(record->seq, ==, n * 2);
        g_assert_cmpuint(record->flags, ==, 0);
        g_assert_cmpuint(record->rect_count, >=, 1);
        g_assert_cmpuint(record->rect_count, <=, 4);
        g_assert_cmpmem(m.pixels, w * h * 4, frame, w * h * 4);
        memcpy(surface, frame, (size_t)w * h * 4);
    }

    /* A new size: whole. */
    n = reims_frame_shm_write(m.h, m.pixels, frame, h, w, bands);
    record = &m.h->frames[n % WSM_FRAME_SHM_HISTORY];
    g_assert_cmpuint(record->flags, ==, WSM_FRAME_SHM_FRAME_WHOLE);
    g_assert_cmpuint(m.h->width, ==, h);
    g_assert_cmpuint(m.h->stride, ==, h * 4);

    /* Too large for the mapping: no frame, and nothing written. */
    n = reims_frame_shm_write(m.h, m.pixels, NULL,
                              WSM_FRAME_SHM_MAX_WIDTH + 1, 10, NULL);
    g_assert_cmpuint(m.h->width, ==, 0);
    g_assert_cmpuint(m.h->height, ==, 0);
    g_assert_cmpuint(m.h->seq, ==, n * 2);
    g_free(surface);
    g_free(frame);
    shm_free(&m);
}

static void test_reader_active(void)
{
    Shm m = shm_new();

    g_assert_false(reims_frame_shm_reader_active(m.h, 0, 10000));
    m.h->readers[0].pid = 5;
    m.h->readers[0].active_ms = 9500;
    g_assert_true(reims_frame_shm_reader_active(m.h, 0, 10000));
    g_assert_true(reims_frame_shm_reader_active(m.h, 0, 9000));
    g_assert_false(reims_frame_shm_reader_active(m.h, 0, 10500));
    m.h->readers[0].pid = 0;
    g_assert_false(reims_frame_shm_reader_active(m.h, 0, 10000));
    shm_free(&m);
}

/*
 * The writer takes a free slot first, then a READY one that is not the
 * newest; never a slot the consumer reads, nor the newest frame. A read
 * that exported nothing frees its slot.
 */
static void test_gpu_slots(void)
{
    WsmFrameShmGpu g = { 0 };
    int a, b, c;

    a = reims_frame_shm_slot_take(&g);
    g_assert_cmpint(a, ==, 0);
    reims_frame_shm_slot_done(&g, a, true, 10);
    g_assert_cmpuint(g.slots[0].state, ==, WSM_FRAME_SHM_SLOT_READY);
    g_assert_cmpuint(g.slots[0].frame, ==, 10);
    b = reims_frame_shm_slot_take(&g);
    g_assert_cmpint(b, ==, 1);
    reims_frame_shm_slot_done(&g, b, true, 11);
    c = reims_frame_shm_slot_take(&g);
    g_assert_cmpint(c, ==, 2);
    reims_frame_shm_slot_done(&g, c, false, 12);
    g_assert_cmpuint(g.slots[2].state, ==, WSM_FRAME_SHM_SLOT_FREE);
    c = reims_frame_shm_slot_take(&g);
    g_assert_cmpint(c, ==, 2);
    reims_frame_shm_slot_done(&g, c, true, 12);

    /* The consumer reads frame 12; frame 11 is not the newest READY one. */
    g.slots[2].state = WSM_FRAME_SHM_SLOT_READING;
    a = reims_frame_shm_slot_take(&g);
    g_assert_cmpint(a, ==, 0);
    reims_frame_shm_slot_done(&g, a, true, 13);
    /* READY: 0 (13, newest) and 1 (11); READING: 2. */
    b = reims_frame_shm_slot_take(&g);
    g_assert_cmpint(b, ==, 1);
    /* WRITING 1, READY 0 (newest), READING 2: none to take. */
    g_assert_cmpint(reims_frame_shm_slot_take(&g), ==, -1);
    reims_frame_shm_slot_done(&g, b, true, 14);
    g.slots[2].state = WSM_FRAME_SHM_SLOT_READY;
    /* The newest is 1 (14): 0 (13) or 2 (12) may go. */
    a = reims_frame_shm_slot_take(&g);
    g_assert_true(a == 0 || a == 2);
}

static void test_gpu_wanted(void)
{
    WsmFrameShmGpu g = { 0 };

    g.consumer_pid = 5;
    g.generation = 3;
    g.imported = 3;
    g.active_ms = 9500;
    g_assert_true(reims_frame_shm_gpu_wanted(&g, 3, 10000));
    g_assert_false(reims_frame_shm_gpu_wanted(&g, 3, 10500)); /* idle */
    g_assert_false(reims_frame_shm_gpu_wanted(&g, 0, 10000));
    g.import_status = 1;
    g_assert_false(reims_frame_shm_gpu_wanted(&g, 3, 10000)); /* refused */
    g.import_status = 0;
    g.imported = 2;
    g_assert_false(reims_frame_shm_gpu_wanted(&g, 3, 10000)); /* not yet */
    g.imported = 3;
    g.consumer_pid = 0;
    g_assert_false(reims_frame_shm_gpu_wanted(&g, 3, 10000));
}

/* ------ A writer and a reader at once ------ */

#define RACE_W 256u
#define RACE_H 96u
#define RACE_FRAMES 20000u

typedef struct Race {
    Shm m;
    bool done;
    uint64_t last; /* the writer's last frame number */
} Race;

/* The reader of the protocol (wsm-frame-shm.h), as WSM's. */
typedef struct Reader {
    uint64_t last;
    uint32_t w, h;
    uint8_t *copy;
    uint64_t retries, wholes, takes;
} Reader;

static void reader_copy(Reader *r, const uint8_t *pixels, uint32_t stride,
                        const WsmFrameShmRect *rc)
{
    uint32_t y;

    if (rc->x + rc->w > r->w || rc->y + rc->h > r->h) {
        return; /* torn: the seq check says so */
    }
    for (y = rc->y; y < rc->y + rc->h; y++) {
        memcpy(r->copy + ((size_t)y * r->w + rc->x) * 4,
               pixels + (size_t)y * stride + (size_t)rc->x * 4,
               (size_t)rc->w * 4);
    }
}

/* Takes the newest frame into r->copy: its number, or 0 for none new. */
static uint64_t reader_take(WsmFrameShmHeader *h, const uint8_t *pixels,
                            Reader *r)
{
    for (;;) {
        uint64_t s1 = qatomic_load_acquire(&h->seq);
        uint64_t n = s1 / 2;
        uint32_t w, hh, stride;
        bool whole;
        uint64_t k;

        if (s1 & 1) {
            g_thread_yield();
            continue;
        }
        if (n == r->last) {
            return 0;
        }
        w = qatomic_read(&h->width);
        hh = qatomic_read(&h->height);
        stride = qatomic_read(&h->stride);
        if (w == 0 || hh == 0) {
            /* No frame: none yet, or one larger than the mapping. */
            smp_rmb();
            if (qatomic_read(&h->seq) == s1) {
                r->last = n;
                r->w = r->h = 0;
                return 0;
            }
            continue;
        }
        whole = r->last == 0 || w != r->w || hh != r->h ||
                n - r->last > WSM_FRAME_SHM_HISTORY;
        if (w > RACE_W || hh > RACE_H || stride != w * 4) {
            r->retries++;
            continue;
        }
        if (w != r->w || hh != r->h) {
            r->w = w;
            r->h = hh;
            r->last = 0;
        }
        for (k = r->last + 1; !whole && k <= n; k++) {
            const WsmFrameShmFrame *f = &h->frames[k % WSM_FRAME_SHM_HISTORY];
            uint32_t count = qatomic_read(&f->rect_count);
            uint32_t i;

            if (qatomic_read(&f->seq) != k * 2 ||
                (qatomic_read(&f->flags) & WSM_FRAME_SHM_FRAME_WHOLE) ||
                count > WSM_FRAME_SHM_MAX_RECTS) {
                whole = true;
                break;
            }
            for (i = 0; i < count; i++) {
                WsmFrameShmRect rc = f->rects[i];

                reader_copy(r, pixels, stride, &rc);
            }
        }
        if (whole) {
            WsmFrameShmRect all = { 0, 0, w, hh };

            reader_copy(r, pixels, stride, &all);
        }
        smp_rmb();
        if (qatomic_read(&h->seq) != s1) {
            r->retries++;
            continue;
        }
        r->wholes += whole;
        r->takes++;
        r->last = n;
        return n;
    }
}

static gpointer race_writer(gpointer opaque)
{
    Race *race = opaque;
    uint8_t *surface = g_malloc0(RACE_W * RACE_H * 4);
    uint8_t *frame = g_malloc0(RACE_W * RACE_H * 4);
    ReimsGraphicsDamageBand bands[RACE_H / BAND + 1];
    uint64_t k;

    for (k = 1; k <= RACE_FRAMES; k++) {
        change(frame, RACE_W, RACE_H, k);
        g_assert_true(reims_graphics_damage(surface, RACE_W * 4, frame,
                                            RACE_W * 4, RACE_W, RACE_H,
                                            bands));
        race->last = reims_frame_shm_write(race->m.h, race->m.pixels, frame,
                                           RACE_W, RACE_H,
                                           k == 1 ? NULL : bands);
        memcpy(surface, frame, RACE_W * RACE_H * 4);
        if (k % 64 == 0) {
            g_usleep(100);
        }
    }
    qatomic_store_release(&race->done, true);
    g_free(surface);
    g_free(frame);
    return NULL;
}

/*
 * Whatever the reader catches, each frame it takes is the writer's frame of
 * that number, whole: never part of one and part of another.
 */
static void test_race(void)
{
    Race race = { .m = shm_new() };
    Reader r = { 0 };
    uint8_t *truth = g_malloc0(RACE_W * RACE_H * 4);
    uint64_t truth_k = 0; /* the writer's frames in truth */
    uint64_t first = race.m.h->seq / 2 + 1; /* frame k is number first+k-1 */
    GThread *writer;
    bool done = false;

    r.copy = g_malloc0(RACE_W * RACE_H * 4);
    writer = g_thread_new("writer", race_writer, &race);
    while (!done) {
        uint64_t n;

        done = qatomic_load_acquire(&race.done);
        n = reader_take(race.m.h, race.m.pixels, &r);
        if (!n) {
            continue;
        }
        /* Each frame's change is new pixels: every frame is written. */
        g_assert_cmpuint(n, >=, first);
        while (first + truth_k <= n) {
            truth_k++;
            change(truth, RACE_W, RACE_H, truth_k);
        }
        g_assert_cmpmem(r.copy, RACE_W * RACE_H * 4, truth,
                        RACE_W * RACE_H * 4);
    }
    g_thread_join(writer);
    g_assert_cmpuint(r.last, ==, race.last);
    g_test_message("%" PRIu64 " frames taken, %" PRIu64 " whole, %" PRIu64
                   " retries", r.takes, r.wholes, r.retries);
    g_free(r.copy);
    g_free(truth);
    shm_free(&race.m);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/reims-frame-shm/layout", test_layout);
    g_test_add_func("/reims-frame-shm/init", test_init);
    g_test_add_func("/reims-frame-shm/rects", test_rects);
    g_test_add_func("/reims-frame-shm/rects-overflow", test_rects_overflow);
    g_test_add_func("/reims-frame-shm/write", test_write);
    g_test_add_func("/reims-frame-shm/reader-active", test_reader_active);
    g_test_add_func("/reims-frame-shm/gpu-slots", test_gpu_slots);
    g_test_add_func("/reims-frame-shm/gpu-wanted", test_gpu_wanted);
    g_test_add_func("/reims-frame-shm/race", test_race);
    return g_test_run();
}
