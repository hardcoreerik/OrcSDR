#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_RETUNE_BENCH_TAB5
#include "utility/PI4IOE5V6408_Class.hpp"
#endif
extern "C" bool bench_enable_power(void) {
#if CONFIG_RETUNE_BENCH_TAB5
    if (!m5::In_I2C.begin(I2C_NUM_1, GPIO_NUM_31, GPIO_NUM_32)) return false;
    m5::PI4IOE5V6408_Class io(0x44);
    if (!io.begin()) return false;
    io.digitalWrite(3,true);
    io.setHighImpedance(3,false);
    io.setPullMode(3,true);
    io.enablePull(3,true);
    io.setDirection(3,false);
    vTaskDelay(pdMS_TO_TICKS(350));
    return io.getWriteValue(3);
#else
    return true; // external board supplies VBUS, not verified
#endif
}
