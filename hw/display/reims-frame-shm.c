/*
 * WSM (local): a display's frames in shared memory, for WSM on the same
 * Windows host (hw/display/wsm-frame-shm.h holds the protocol).
 *
 * The mapping is made at realize where the environment's WSM_FRAMEBUFFER_SHM
 * names it. Each read of the display that found the frame changed writes
 * what changed into it on the read's pool thread, after the compare that
 * found it (reims_graphics_pci_do_read): what is copied there is what the
 * read's end then copies into the console's surface, so the main loop does
 * no more than before, and nothing at all for a reader that is not the VNC
 * server.
 *
 * Reads run at the refreshes of the console's listeners. The VNC server's
 * refreshes stop with its last client, so the mapping has a listener of its
 * own, which refreshes as the VNC server does (8 ms while frames change, up
 * to 100 ms while they do not) while a reader wants frames, and once a second
 * otherwise, for its heartbeat. A reader that starts wanting frames sets the
 * wake event, which brings the next refresh forward.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/main-loop.h"
#include "ui/console.h"
#include "hw/display/reims-frame-shm.h"

/* The refreshes, as the VNC server's (ui/vnc.c). */
#define REIMS_FRAME_SHM_REFRESH_BASE 8
#define REIMS_FRAME_SHM_REFRESH_INC 10
#define REIMS_FRAME_SHM_REFRESH_MAX 100
/* With no reader: the heartbeat's. */
#define REIMS_FRAME_SHM_REFRESH_IDLE 1000

#define REIMS_FRAME_SHM_ENV "WSM_FRAMEBUFFER_SHM"
#define REIMS_FRAME_SHM_NAME_MAX 64

#ifdef _WIN32

struct ReimsFrameShm {
    uint32_t display;
    HANDLE mapping;
    WsmFrameShmHeader *header;
    uint8_t *pixels;
    HANDLE events[WSM_FRAME_SHM_READERS];
    HANDLE wake;
    DisplayChangeListener dcl;
    bool listening;
    uint64_t refresh_seq; /* seq at the listener's last refresh */
};

/* The base name in the environment, checked; NULL where none is asked. */
static char *reims_frame_shm_base(void)
{
    const char *base = g_getenv(REIMS_FRAME_SHM_ENV);
    size_t i, n;

    if (!base || !*base) {
        return NULL;
    }
    n = strlen(base);
    for (i = 0; i < n; i++) {
        if (!g_ascii_isalnum(base[i]) && base[i] != '.' && base[i] != '_' &&
            base[i] != '-') {
            break;
        }
    }
    if (n > REIMS_FRAME_SHM_NAME_MAX || i < n) {
        warn_report("reims-graphics-pci: %s=%s: a name is 1 to %d of "
                    "A-Z a-z 0-9 . _ -: no frames in shared memory",
                    REIMS_FRAME_SHM_ENV, base, REIMS_FRAME_SHM_NAME_MAX);
        return NULL;
    }
    return g_strdup(base);
}

static void reims_frame_shm_close(ReimsFrameShm *shm)
{
    uint32_t i;

    if (shm->header) {
        UnmapViewOfFile(shm->header);
    }
    if (shm->mapping) {
        CloseHandle(shm->mapping);
    }
    for (i = 0; i < WSM_FRAME_SHM_READERS; i++) {
        if (shm->events[i]) {
            CloseHandle(shm->events[i]);
        }
    }
    if (shm->wake) {
        CloseHandle(shm->wake);
    }
    g_free(shm);
}

/* Whether process `pid` runs, other than this one. */
static bool reims_frame_shm_other_runs(uint32_t pid)
{
    HANDLE process;
    DWORD code = 0;
    bool runs;

    if (pid == 0 || pid == GetCurrentProcessId()) {
        return false;
    }
    process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return false;
    }
    runs = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return runs;
}

static bool reims_frame_shm_any_active(ReimsFrameShm *shm, uint64_t now)
{
    uint32_t i;

    for (i = 0; i < WSM_FRAME_SHM_READERS; i++) {
        if (reims_frame_shm_reader_active(shm->header, i, now)) {
            return true;
        }
    }
    return false;
}

static void reims_frame_shm_refresh(DisplayChangeListener *dcl)
{
    ReimsFrameShm *shm = container_of(dcl, ReimsFrameShm, dcl);
    uint64_t now = GetTickCount64();
    uint64_t seq;

    qatomic_set(&shm->header->heartbeat_ms, now);
    if (!reims_frame_shm_any_active(shm, now)) {
        dcl->update_interval = REIMS_FRAME_SHM_REFRESH_IDLE;
        return;
    }
    qemu_console_hw_update(dcl->con);
    seq = qatomic_read(&shm->header->seq);
    if (seq != shm->refresh_seq ||
        dcl->update_interval >= REIMS_FRAME_SHM_REFRESH_IDLE) {
        dcl->update_interval = REIMS_FRAME_SHM_REFRESH_BASE;
    } else {
        dcl->update_interval = MIN(dcl->update_interval +
                                   REIMS_FRAME_SHM_REFRESH_INC,
                                   REIMS_FRAME_SHM_REFRESH_MAX);
    }
    shm->refresh_seq = seq;
}

/* A reader started wanting frames: the next refresh is now. */
static void reims_frame_shm_woken(void *opaque)
{
    ReimsFrameShm *shm = opaque;

    if (shm->listening) {
        qemu_console_listener_set_refresh(&shm->dcl,
                                          REIMS_FRAME_SHM_REFRESH_BASE);
        qemu_display_refresh_now();
    }
}

static const DisplayChangeListenerOps reims_frame_shm_dcl_ops = {
    .dpy_name = "wsm-frame-shm",
    .dpy_refresh = reims_frame_shm_refresh,
};

ReimsFrameShm *reims_frame_shm_new(uint32_t display, QemuConsole *con)
{
    g_autofree char *base = reims_frame_shm_base();
    g_autofree char *name = NULL;
    g_autofree char *object = NULL;
    ReimsFrameShm *shm;
    uint64_t size = WSM_FRAME_SHM_SIZE;
    bool existed;
    uint32_t i;

    if (!base) {
        return NULL;
    }
    name = display ? g_strdup_printf("Local\\%s-d%u", base, display)
                   : g_strdup_printf("Local\\%s", base);
    shm = g_new0(ReimsFrameShm, 1);
    shm->display = display;
    shm->mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL,
                                      PAGE_READWRITE, (DWORD)(size >> 32),
                                      (DWORD)size, name);
    existed = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!shm->mapping) {
        warn_report("reims-graphics-pci: display %u: no mapping %s (%lu): no "
                    "frames in shared memory", display, name, GetLastError());
        goto fail;
    }
    /* A mapping kept by a reader is as large: the size never changes. */
    shm->header = MapViewOfFile(shm->mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!shm->header) {
        warn_report("reims-graphics-pci: display %u: %s does not map (%lu): "
                    "no frames in shared memory", display, name,
                    GetLastError());
        goto fail;
    }
    if (existed && qatomic_read(&shm->header->magic) == WSM_FRAME_SHM_MAGIC &&
        reims_frame_shm_other_runs(shm->header->writer_pid)) {
        warn_report("reims-graphics-pci: display %u: process %u writes %s: no "
                    "frames in shared memory", display,
                    shm->header->writer_pid, name);
        goto fail;
    }
    shm->pixels = (uint8_t *)shm->header + WSM_FRAME_SHM_PIXELS_OFFSET;
    for (i = 0; i < WSM_FRAME_SHM_READERS; i++) {
        object = g_strdup_printf("%s-ev%u", name, i);
        shm->events[i] = CreateEventA(NULL, FALSE, FALSE, object);
        if (!shm->events[i]) {
            warn_report("reims-graphics-pci: display %u: no event %s (%lu): "
                        "no frames in shared memory", display, object,
                        GetLastError());
            goto fail;
        }
        g_clear_pointer(&object, g_free);
    }
    object = g_strdup_printf("%s-wake", name);
    shm->wake = CreateEventA(NULL, FALSE, FALSE, object);
    if (!shm->wake) {
        warn_report("reims-graphics-pci: display %u: no event %s (%lu): no "
                    "frames in shared memory", display, object,
                    GetLastError());
        goto fail;
    }
    reims_frame_shm_init(shm->header, display, GetCurrentProcessId(),
                         GetTickCount64());
    shm->dcl.update_interval = REIMS_FRAME_SHM_REFRESH_IDLE;
    qemu_console_register_listener(con, &shm->dcl, &reims_frame_shm_dcl_ops);
    shm->listening = true;
    qemu_add_wait_object(shm->wake, reims_frame_shm_woken, shm);
    info_report("reims-graphics-pci: display %u: frames in shared memory %s",
                display, name);
    return shm;

fail:
    reims_frame_shm_close(shm);
    return NULL;
}

void reims_frame_shm_publish(ReimsFrameShm *shm, const uint8_t *pixels,
                             uint32_t width, uint32_t height,
                             const ReimsGraphicsDamageBand *bands)
{
    uint64_t now = GetTickCount64();
    uint32_t i;

    reims_frame_shm_write(shm->header, shm->pixels, pixels, width, height,
                          bands);
    qatomic_set(&shm->header->heartbeat_ms, now);
    for (i = 0; i < WSM_FRAME_SHM_READERS; i++) {
        if (qatomic_read(&shm->header->readers[i].pid)) {
            SetEvent(shm->events[i]);
        }
    }
}

void reims_frame_shm_detach(ReimsFrameShm *shm)
{
    if (!shm || !shm->listening) {
        return;
    }
    qemu_del_wait_object(shm->wake, reims_frame_shm_woken, shm);
    qemu_console_unregister_listener(&shm->dcl);
    shm->listening = false;
}

void reims_frame_shm_free(ReimsFrameShm *shm)
{
    if (!shm) {
        return;
    }
    reims_frame_shm_detach(shm);
    /* Readers see the writer gone at once, not at the heartbeat's age. */
    qatomic_set(&shm->header->heartbeat_ms, 0);
    reims_frame_shm_close(shm);
}

#else /* !_WIN32 */

ReimsFrameShm *reims_frame_shm_new(uint32_t display, QemuConsole *con)
{
    const char *base = g_getenv(REIMS_FRAME_SHM_ENV);

    if (base && *base && display == 0) {
        warn_report("reims-graphics-pci: %s: frames in shared memory are made "
                    "on Windows hosts only", REIMS_FRAME_SHM_ENV);
    }
    return NULL;
}

void reims_frame_shm_publish(ReimsFrameShm *shm, const uint8_t *pixels,
                             uint32_t width, uint32_t height,
                             const ReimsGraphicsDamageBand *bands)
{
}

void reims_frame_shm_detach(ReimsFrameShm *shm)
{
}

void reims_frame_shm_free(ReimsFrameShm *shm)
{
}

#endif /* _WIN32 */
