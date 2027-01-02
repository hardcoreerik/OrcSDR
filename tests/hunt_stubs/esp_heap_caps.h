#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 0
inline void* heap_caps_malloc(size_t n, int) { return std::malloc(n); }
inline void* heap_caps_aligned_alloc(size_t align, size_t n, int) { return std::aligned_alloc(align, (n + align - 1) / align * align); }
inline void heap_caps_free(void* p) { std::free(p); }
