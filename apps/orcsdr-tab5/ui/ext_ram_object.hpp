#pragma once

// PSRAM objects that have starting values.
//
// EXT_RAM_BSS_ATTR puts an object in .ext_ram.bss, which nothing loads: it boots
// as all zero bytes whatever its initialiser or default members say. So the
// attribute goes on plain bytes, and the object is built in them at startup
// (PSRAM is up before global constructors run).
//
//   ORCSDR_EXT_RAM_OBJECT(Snapshot, g_snapshot);           // default members apply
//   ORCSDR_EXT_RAM_OBJECT(Request[2], g_requests);         // arrays too
//
// Also works for function-local statics. tools/check_ext_ram_bss.py fails the
// build when an object with a starting value is declared without this.

#include <cstddef>
#include <new>
#include <type_traits>

#if __has_include("esp_attr.h")
#include "esp_attr.h"
#endif
#ifndef EXT_RAM_BSS_ATTR  // host tests
#define EXT_RAM_BSS_ATTR
#endif

namespace orcsdr {

template <typename T>
T& construct_in(void* storage) {
  if constexpr (std::is_array_v<T>) {
    using Element = std::remove_all_extents_t<T>;
    Element* element = static_cast<Element*>(storage);
    for (size_t i = 0; i < sizeof(T) / sizeof(Element); ++i) ::new (element + i) Element();
    return *std::launder(reinterpret_cast<T*>(storage));
  } else {
    return *::new (storage) T();
  }
}

}  // namespace orcsdr

// The reference itself is filled in at startup too, so it can also live in PSRAM.
#define ORCSDR_EXT_RAM_OBJECT(Type, name)                                         \
  EXT_RAM_BSS_ATTR alignas(std::remove_all_extents_t<Type>) static unsigned char \
      name##_storage[sizeof(Type)];                                              \
  EXT_RAM_BSS_ATTR static std::add_lvalue_reference_t<Type> name =               \
      ::orcsdr::construct_in<Type>(name##_storage)

// In PSRAM only on a board that is short of internal RAM: the ESP32-S31 has 512 KB, shared with Wi-Fi, where the ESP32-P4
// has 768 KB. Every other board keeps the object where it always was.
#if ORCSDR_BOARD_GUITION7
#define ORCSDR_SMALL_RAM_OBJECT(Type, name) ORCSDR_EXT_RAM_OBJECT(Type, name)
#else
#define ORCSDR_SMALL_RAM_OBJECT(Type, name) static Type name{}
#endif
