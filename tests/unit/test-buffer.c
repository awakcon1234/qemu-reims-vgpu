/*
 * WSM (local): a Buffer keeps its room while its use stays the same
 * (util/buffer.c's buffer_shrink), and gives it back once it has long been
 * much too large.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/buffer.h"

#define UPDATE (700 * 1024)

/* One VNC update: written into the buffer, then sent in two parts. */
static void update(Buffer *buffer, size_t length)
{
    static uint8_t data[4096];
    size_t left = length;

    while (left) {
        size_t n = MIN(left, sizeof(data));

        buffer_reserve(buffer, n);
        buffer_append(buffer, data, n);
        left -= n;
    }
    g_assert_cmpuint(buffer->offset, ==, length);
    buffer_advance(buffer, length / 2);
    buffer_advance(buffer, length - length / 2);
    g_assert_true(buffer_empty(buffer));
}

/* Updates of one size leave the buffer its room, at its place. */
static void test_keeps_its_room(void)
{
    Buffer buffer = {};
    uint8_t *at;
    size_t capacity;
    int i;

    buffer_init(&buffer, "test");
    update(&buffer, UPDATE);
    at = buffer.buffer;
    capacity = buffer.capacity;
    g_assert_cmpuint(capacity, >=, UPDATE);
    for (i = 0; i < 1000; i++) {
        update(&buffer, UPDATE);
        g_assert_cmpuint(buffer.capacity, ==, capacity);
        g_assert_true(buffer.buffer == at);
    }
    buffer_free(&buffer);
}

/* A buffer long used for an eighth of its room or less gives it back. */
static void test_shrinks_in_time(void)
{
    Buffer buffer = {};
    size_t capacity;
    int i;

    buffer_init(&buffer, "test");
    update(&buffer, 16 * UPDATE);
    capacity = buffer.capacity;
    update(&buffer, 1000);
    g_assert_cmpuint(buffer.capacity, ==, capacity);
    for (i = 0; i < 5000; i++) {
        update(&buffer, 1000);
    }
    g_assert_cmpuint(buffer.capacity, <, capacity / 8);
    /* And still takes a large update. */
    update(&buffer, 16 * UPDATE);
    buffer_free(&buffer);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/buffer/keeps-its-room", test_keeps_its_room);
    g_test_add_func("/buffer/shrinks-in-time", test_shrinks_in_time);
    return g_test_run();
}
