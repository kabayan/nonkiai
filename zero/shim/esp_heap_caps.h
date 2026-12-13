// Linux: caps は見ない（どれも普通のヒープ）。空きの大きさを聞く関数は「十分ある」と答える
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#define MALLOC_CAP_EXEC (1 << 0)
#define MALLOC_CAP_32BIT (1 << 1)
#define MALLOC_CAP_8BIT (1 << 2)
#define MALLOC_CAP_DMA (1 << 3)
#define MALLOC_CAP_SPIRAM (1 << 10)
#define MALLOC_CAP_INTERNAL (1 << 11)
#define MALLOC_CAP_DEFAULT (1 << 12)
static inline void *heap_caps_malloc(size_t n, uint32_t caps) { (void)caps; return malloc(n); }
static inline void *heap_caps_calloc(size_t n, size_t s, uint32_t caps) { (void)caps; return calloc(n, s); }
static inline void *heap_caps_realloc(void *p, size_t n, uint32_t caps) { (void)caps; return realloc(p, n); }
static inline void *heap_caps_aligned_alloc(size_t a, size_t n, uint32_t caps) {
    (void)caps;
    return aligned_alloc(a, (n + a - 1) / a * a);   // aligned_alloc は大きさが a の倍数であることを求める
}
static inline void *heap_caps_aligned_calloc(size_t a, size_t n, size_t s, uint32_t caps) {
    void *p = heap_caps_aligned_alloc(a, n * s, caps);
    if (p) { unsigned char *b = (unsigned char *)p; for (size_t i = 0; i < n * s; ++i) b[i] = 0; }
    return p;
}
static inline void heap_caps_free(void *p) { free(p); }
static inline size_t heap_caps_get_free_size(uint32_t caps) { (void)caps; return 64u << 20; }
static inline size_t heap_caps_get_total_size(uint32_t caps) { (void)caps; return 64u << 20; }
static inline size_t heap_caps_get_largest_free_block(uint32_t caps) { (void)caps; return 64u << 20; }
static inline size_t heap_caps_get_minimum_free_size(uint32_t caps) { (void)caps; return 64u << 20; }
