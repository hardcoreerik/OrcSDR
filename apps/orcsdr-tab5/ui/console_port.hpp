#pragma once

#include <cstddef>

#include <freertos/FreeRTOS.h>

#if ORCSDR_BOARD_WS4B
#include <driver/uart.h>
#include <freertos/task.h>
#else
#include <driver/usb_serial_jtag.h>
#endif

// The serial command port. Tab5 and CoreP4X use the P4's USB Serial/JTAG; the
// Waveshare 4B's programming port is UART0 behind a CH343 bridge, at 115200.
// write() returns the bytes accepted within `wait`, as usb_serial_jtag does.
namespace orcsdr::console_port {

#if ORCSDR_BOARD_WS4B

inline bool installed() { return uart_is_driver_installed(UART_NUM_0); }

inline void install(size_t tx_bytes, size_t rx_bytes) {
  (void)uart_driver_install(UART_NUM_0, static_cast<int>(rx_bytes), static_cast<int>(tx_bytes), 0, nullptr, 0);
}

inline int read(void* data, size_t size, TickType_t wait) { return uart_read_bytes(UART_NUM_0, data, size, wait); }

inline int write(const void* data, size_t size, TickType_t wait) {
  // uart_write_bytes blocks until everything is queued, so hand it only what fits. The driver also puts a descriptor
  // and item headers in the same ring buffer, so kOverhead bytes of the reported free space are left for them.
  constexpr size_t kOverhead = 64;
  const uint8_t* const bytes = static_cast<const uint8_t*>(data);
  const TickType_t start = xTaskGetTickCount();
  size_t sent = 0;
  for (;;) {
    size_t room = 0;
    if (uart_get_tx_buffer_free_size(UART_NUM_0, &room) != ESP_OK) return -1;
    if (room > kOverhead) {
      const size_t left = size - sent;
      const size_t fits = room - kOverhead;
      const int queued = uart_write_bytes(UART_NUM_0, bytes + sent, left < fits ? left : fits);
      if (queued < 0) return -1;
      sent += static_cast<size_t>(queued);
    }
    if (sent >= size || xTaskGetTickCount() - start >= wait) return static_cast<int>(sent);
    vTaskDelay(1);
  }
}

#else

inline bool installed() { return usb_serial_jtag_is_driver_installed(); }

inline void install(size_t tx_bytes, size_t rx_bytes) {
  usb_serial_jtag_driver_config_t config = {
      .tx_buffer_size = static_cast<uint32_t>(tx_bytes),
      .rx_buffer_size = static_cast<uint32_t>(rx_bytes),
  };
  usb_serial_jtag_driver_install(&config);
}

inline int read(void* data, size_t size, TickType_t wait) {
  return usb_serial_jtag_read_bytes(data, size, wait);
}

inline int write(const void* data, size_t size, TickType_t wait) {
  return usb_serial_jtag_write_bytes(data, size, wait);
}

#endif

}  // namespace orcsdr::console_port
