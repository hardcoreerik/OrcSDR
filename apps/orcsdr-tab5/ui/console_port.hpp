#pragma once

#include <cstddef>

#include <freertos/FreeRTOS.h>

#define ORCSDR_UART_CONSOLE (ORCSDR_BOARD_WS4B || ORCSDR_BOARD_GUITION10)

#if ORCSDR_UART_CONSOLE
#include <driver/uart.h>
#include <freertos/task.h>
#else
#include <driver/usb_serial_jtag.h>
#endif

// The serial command port. Tab5, CoreP4X and Guition 7" use the chip's USB Serial/JTAG; the Waveshare 4B
// and Guition 10.1" programming ports are UART0 behind a USB-serial bridge, at 115200.
// write() returns the bytes accepted within `wait`, as usb_serial_jtag does.
namespace orcsdr::console_port {

#if ORCSDR_UART_CONSOLE

inline bool installed() { return uart_is_driver_installed(UART_NUM_0); }

inline void install(size_t tx_bytes, size_t rx_bytes) {
  (void)uart_driver_install(UART_NUM_0, static_cast<int>(rx_bytes), static_cast<int>(tx_bytes), 0, nullptr, 0);
}

inline int read(void* data, size_t size, TickType_t wait) { return uart_read_bytes(UART_NUM_0, data, size, wait); }

inline int write(const void* data, size_t size, TickType_t wait) {
  // uart_write_bytes blocks until everything is queued, so hand it only what fits.
  const TickType_t start = xTaskGetTickCount();
  for (;;) {
    size_t room = 0;
    if (uart_get_tx_buffer_free_size(UART_NUM_0, &room) != ESP_OK) return -1;
    if (room > 0) return uart_write_bytes(UART_NUM_0, data, size < room ? size : room);
    if (xTaskGetTickCount() - start >= wait) return 0;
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
