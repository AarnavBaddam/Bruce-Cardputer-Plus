// SPDX-License-Identifier: GPL-3.0-or-later
// Derived from ProtoPirate and Flipper Zero; see THIRD_PARTY.md.
#if !defined(LITE_VERSION)
#include <setjmp.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
    void *p;
    size_t n;
} Allocation;
// Heap-allocated only while a decode runs (begin..finish); saves 4 KB of static RAM.
static Allocation *allocated;
static size_t used, total;
static int active;
static jmp_buf escape;
void rf_stream_memory_begin(void) {
    used = 0;
    total = 0;
    active = 1;
    // begin runs before the caller's setjmp, so it must not longjmp: on failure leave NULL and let
    // the first tracked allocation fail through the normal path.
    allocated = calloc(512, sizeof *allocated);
}
jmp_buf *rf_stream_memory_jump(void) { return &escape; }
void rf_stream_memory_fail(void) {
    if (active) longjmp(escape, 1);
    abort();
}
static void track(void *p, size_t n) {
    if (!active) return;
    if (!allocated) {
        free(p);
        rf_stream_memory_fail();
    }
    if (!p || used == 512 || n > 1048576 - total) {
        free(p);
        rf_stream_memory_fail();
    }
    allocated[used++] = (Allocation){p, n};
    total += n;
}
void *rf_stream_malloc(size_t n) {
    if (!n) n = 1;
    if (active && !allocated) rf_stream_memory_fail();
    if (active && (used == 512 || n > 1048576 - total)) rf_stream_memory_fail();
    void *p = calloc(1, n);
    if (!p) rf_stream_memory_fail();
    track(p, n);
    return p;
}
void *rf_stream_calloc(size_t n, size_t size) {
    if (size && n > SIZE_MAX / size) rf_stream_memory_fail();
    return rf_stream_malloc(n * size);
}
void rf_stream_free(void *p) {
    if (!p) return;
    if (active) {
        for (size_t i = 0; i < used; i++)
            if (allocated[i].p == p) {
                total -= allocated[i].n;
                allocated[i] = allocated[--used];
                break;
            }
    }
    free(p);
}
void *rf_stream_realloc(void *p, size_t n) {
    if (!p) return rf_stream_malloc(n);
    if (active && !allocated) rf_stream_memory_fail();
    size_t i = 0;
    while (i < used && allocated[i].p != p) i++;
    size_t old = active && i < used ? allocated[i].n : 0;
    if (active && n > 1048576 - total + old) rf_stream_memory_fail();
    void *q = realloc(p, n ? n : 1);
    if (!q) rf_stream_memory_fail();
    if (active && i < used) {
        allocated[i].p = q;
        allocated[i].n = n;
        total = total - old + n;
    } else track(q, n);
    return q;
}
void rf_stream_memory_finish(void *keep) {
    for (size_t i = 0; i < used; i++)
        if (allocated[i].p != keep) free(allocated[i].p);
    free(allocated);
    allocated = NULL;
    used = total = 0;
    active = 0;
}

#endif
