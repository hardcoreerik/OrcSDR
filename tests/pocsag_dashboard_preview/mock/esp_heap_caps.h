#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 0x01u
#define MALLOC_CAP_8BIT 0x02u
inline void* heap_caps_malloc(std::size_t size, uint32_t) { return std::malloc(size); }
inline void heap_caps_free(void* pointer) { std::free(pointer); }
