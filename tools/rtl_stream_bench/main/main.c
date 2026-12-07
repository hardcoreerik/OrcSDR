/* Sustained single-receiver throughput through esp_rtl_sdr_read_ex. Receive only.
 * One serial command per boot:  STREAM <rate_sps> <transfer_bytes> <transfer_count> <seconds>
 * Host-observed counters only: they cannot prove that no sample was lost on the way from the tuner. */
#include "esp_rtl_sdr_acquisition.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

extern bool bench_enable_power(void);
static uint8_t iq[32768];

static void idle_time(uint32_t idle[2], uint32_t *total)
{
    static TaskStatus_t tasks[48];
    const UBaseType_t n = uxTaskGetSystemState(tasks, 48, total);
    idle[0] = idle[1] = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        if (!strncmp(tasks[i].pcTaskName, "IDLE", 4)) idle[tasks[i].pcTaskName[4] == '1'] = tasks[i].ulRunTimeCounter;
    }
}

static void stream(unsigned rate, unsigned size, unsigned count, unsigned seconds)
{
    esp_rtl_sdr_config_t cfg;
    esp_rtl_sdr_config_default(&cfg);
    cfg.delivery_mode = ESP_RTL_SDR_DELIVERY_READ;
    cfg.transfer_bytes = size;
    cfg.transfer_count = count;
    esp_rtl_sdr_handle_t h = NULL;
    esp_err_t e = esp_rtl_sdr_install(&cfg, &h);
    if (e != ESP_OK) { printf("STREAM ERROR install=%d\n", (int)e); return; }
    esp_rtl_sdr_acquisition_config_t acq;
    esp_rtl_sdr_acquisition_config_default(&acq);
    acq.enabled = true;
    e = esp_rtl_sdr_configure_acquisition(h, &acq);
    if (e != ESP_OK) { printf("STREAM ERROR configure=%d\n", (int)e); return; }
    vTaskDelay(pdMS_TO_TICKS(3000));
    e = esp_rtl_sdr_start_hz(h, 453000000, rate);
    if (e != ESP_OK) { printf("STREAM ERROR start=%d\n", (int)e); return; }
    uint64_t bytes = 0, known = 0, gaps = 0, errors = 0, epochs = 0, last_epoch = 0, epoch_gaps = 0, sum = 0;
    uint32_t flags = 0, programmed = 0;
    esp_rtl_sdr_sample_meta_t m;
    size_t n = 0;
    /* One second of warm-up is read and not counted. */
    int64_t until = esp_timer_get_time() + 1000000;
    while (esp_timer_get_time() < until) {
        esp_rtl_sdr_sample_meta_default(&m);
        (void)esp_rtl_sdr_read_ex(h, iq, sizeof(iq), 100, &n, &m);
    }
    esp_rtl_sdr_metrics_t before, after;
    esp_rtl_sdr_get_metrics(h, &before);
    uint32_t idle0[2], idle1[2], total0, total1;
    idle_time(idle0, &total0);
    const int64_t start = esp_timer_get_time();
    int64_t tick = start + 10000000;
    uint64_t tick_bytes = 0;
    while (esp_timer_get_time() - start < (int64_t)seconds * 1000000) {
        esp_rtl_sdr_sample_meta_default(&m);
        n = 0;
        e = esp_rtl_sdr_read_ex(h, iq, sizeof(iq), 100, &n, &m);
        if (e != ESP_OK) { errors++; if (e != ESP_RTL_SDR_ERR_TIMEOUT) { printf("STREAM ERROR read=%d\n", (int)e); break; } continue; }
        bytes += n;
        for (size_t i = 0; i < n; i += 64) sum += iq[i];       /* touch the data */
        known += m.known_lost_samples;
        flags |= m.flags;
        programmed = m.programmed_rate_sps;
        if (m.epoch != last_epoch) { last_epoch = m.epoch; epochs++; epoch_gaps = 0; }
        if (m.unknown_gap_count > epoch_gaps) { gaps += m.unknown_gap_count - epoch_gaps - (epoch_gaps == 0 ? 1 : 0); epoch_gaps = m.unknown_gap_count; }
        const int64_t now = esp_timer_get_time();
        if (now >= tick) {
            printf("STREAM TICK s=%" PRId64 " bytes_per_s=%" PRIu64 " known_lost=%" PRIu64 " gaps=%" PRIu64 " internal_free=%u\n",
                   (now - start) / 1000000, (bytes - tick_bytes) / 10, known, gaps,
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            tick += 10000000;
            tick_bytes = bytes;
        }
    }
    const int64_t elapsed = esp_timer_get_time() - start;
    idle_time(idle1, &total1);
    esp_rtl_sdr_get_metrics(h, &after);
    const double span = (double)(total1 - total0);
    printf("STREAM END rate=%u programmed=%" PRIu32 " bytes=%u count=%u elapsed_us=%" PRId64 " read_bytes=%" PRIu64
           " read_sps=%" PRIu64 " usb_bytes=%" PRIu64 " known_lost=%" PRIu64 " gaps=%" PRIu64 " read_errors=%" PRIu64
           " short=%" PRIu32 " overruns=%" PRIu32 " slot_starve=%" PRIu32 " ring_overrun_blocks=%" PRIu32
           " lock_miss=%" PRIu32 " ring_high=%" PRIu32 " flags=0x%05" PRIx32 " cpu0_idle_pct=%.1f cpu1_idle_pct=%.1f"
           " internal_free=%u psram_free=%u sum=%" PRIu64 "\n",
           rate, programmed, size, count, elapsed, bytes, bytes / 2 * 1000000 / (uint64_t)elapsed, after.bytes_total - before.bytes_total,
           known, gaps, errors, after.short_transfers - before.short_transfers, after.overruns - before.overruns,
           after.slot_starve_blocks - before.slot_starve_blocks, after.ring_overrun_blocks - before.ring_overrun_blocks,
           after.pull_lock_miss_blocks - before.pull_lock_miss_blocks, after.ring_high_water, flags,
           span > 0 ? 100.0 * (idle1[0] - idle0[0]) / span : -1, span > 0 ? 100.0 * (idle1[1] - idle0[1]) / span : -1,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), sum);
    (void)esp_rtl_sdr_uninstall(h);
}

void app_main(void)
{
    char line[120];
    size_t used = 0;
    bool ran = false;
    puts("STREAM READY");
    if (!bench_enable_power()) { puts("STREAM ERROR Tab5 USB power"); return; }
    for (;;) {
        const int c = getchar();
        if (c == EOF) { clearerr(stdin); vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (c == '\r' || c == '\n') {
            line[used] = 0;
            unsigned rate, size, count, seconds;
            if (used && !strcmp(line, "PING")) puts("STREAM PONG");
            else if (used && sscanf(line, "STREAM %u %u %u %u", &rate, &size, &count, &seconds) == 4 && !ran &&
                     esp_rtl_sdr_is_rate_supported(rate) && size >= 512 && size <= 32768 && size % 512 == 0 && count >= 2 &&
                     count <= 8 && seconds >= 1 && seconds <= 7200) { ran = true; stream(rate, size, count, seconds); puts("STREAM DONE"); }
            else if (used) puts("STREAM ERROR bad command or already ran");
            used = 0;
        } else if (used + 1 < sizeof(line)) line[used++] = (char)c;
    }
}
