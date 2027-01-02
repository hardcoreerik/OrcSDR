#pragma once
#include <chrono>
#include <thread>
#include "FreeRTOS.h"
inline void vTaskDelay(TickType_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline void xTaskNotifyGive(TaskHandle_t) {}
inline uint32_t ulTaskNotifyTake(int, TickType_t) { vTaskDelay(1); return 0; }
inline int xTaskCreatePinnedToCore(void (*task)(void*), const char*, int, void* arg, int, TaskHandle_t* handle, int) {
  *handle = reinterpret_cast<TaskHandle_t>(1);
  std::thread(task, arg).detach();
  return pdPASS;
}
inline void vTaskDelete(TaskHandle_t) {}
