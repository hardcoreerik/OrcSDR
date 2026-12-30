#pragma once

#include <cstddef>

#include <freertos/FreeRTOS.h>

#define ORCSDR_UART_CONSOLE (ORCSDR_BOARD_WS4B || ORCSDR_BOARD_GUITION10 || ORCSDR_BOARD_CROWPANEL9)

#if ORCSDR_UART_CONSOLE
#include <driver/uart.h>
#include <freertos/semphr.h>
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

// Every write to UART0's ring buffer goes through here, so holding this lock means the free space measured below can
// only grow before the enqueue. It also keeps one task's line from landing inside another's.
inline SemaphoreHandle_t write_lock() {
  static SemaphoreHandle_t lock = xSemaphoreCreateMutex();
  return lock;
}

inline int write_locked(const void* data, size_t size, TickType_t start, TickType_t wait) {
  // uart_write_bytes blocks until everything is queued, so hand it only what fits in one piece. The reported free
  // space adds up both ends of a wrapped ring buffer while each chunk must sit in one of them, so at most half is
  // sure to fit. kOverhead leaves room for the driver's descriptor and item headers.
  constexpr size_t kOverhead = 64;
  const uint8_t* const bytes = static_cast<const uint8_t*>(data);
  size_t sent = 0;
  for (;;) {
    size_t room = 0;
    if (uart_get_tx_buffer_free_size(UART_NUM_0, &room) != ESP_OK) return -1;
    if (room > kOverhead + 1) {
      const size_t left = size - sent;
      const size_t fits = (room - kOverhead) / 2;
      const int queued = uart_write_bytes(UART_NUM_0, bytes + sent, left < fits ? left : fits);
      if (queued < 0) return -1;
      sent += static_cast<size_t>(queued);
    }
    if (sent >= size || xTaskGetTickCount() - start >= wait) return static_cast<int>(sent);
    vTaskDelay(1);
  }
}

inline int write(const void* data, size_t size, TickType_t wait) {
  const TickType_t start = xTaskGetTickCount();   // the wait for the lock counts against the same deadline
  if (xSemaphoreTake(write_lock(), wait) != pdTRUE) return 0;
  const int sent = write_locked(data, size, start, wait);
  xSemaphoreGive(write_lock());
  return sent;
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
