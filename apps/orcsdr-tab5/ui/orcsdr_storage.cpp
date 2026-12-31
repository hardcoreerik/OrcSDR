#include "orcsdr_storage.hpp"
#include "sd_benchmark_plan.hpp"
#include "sdmmc_dma_buffer.hpp"
#include "wifi_service.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include <driver/gpio.h>
#include <esp_vfs_fat.h>
#include <esp_cache.h>
#include <esp_private/esp_cache_private.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdmmc_cmd.h>
#include <sd_pwr_ctrl_by_on_chip_ldo.h>
#include <driver/sdmmc_default_configs.h>
#include <driver/sdmmc_host.h>
#if ORCSDR_BOARD_COREP4X
#include <driver/sdspi_host.h>
#include <driver/spi_master.h>
#include "board_corep4x.hpp"
#elif ORCSDR_BOARD_GUITION7
#include "board_guition7.hpp"
#elif ORCSDR_BOARD_CROWPANEL9
#include "board_crowpanel9.hpp"
#endif

namespace {
constexpr size_t kWriteBufferBytes = 32 * 1024;
constexpr size_t kKeptReadBufferBytes = 4 * 1024;
bool g_mounted = false;
sdmmc_card_t* g_card = nullptr;
sd_pwr_ctrl_handle_t g_sd_power = nullptr;
orcsdr::storage::FileSystem g_filesystem;
bool g_report_next_write_buffer = false;

bool sd_space(uint64_t* total, uint64_t* free) {
  *total = *free = 0;
  if (!g_mounted || esp_vfs_fat_info("/sd", total, free) != ESP_OK || *free > *total) {
    *total = *free = 0;
    return false;
  }
  return true;
}

std::string mounted_path(const char* path) {
  if (!path || strncmp(path, "/sd/", 4) == 0 || strcmp(path, "/sd") == 0) return path ? path : "";
  return std::string("/sd") + path;
}

// ESP-Hosted initializes SDMMC for the C6 on Slot 1.  The Tab5 card is Slot 0
// on the same controller, so do not reinitialize or deinitialize it here.
esp_err_t sdmmc_host_init_already_running() { return ESP_OK; }
esp_err_t sdmmc_host_deinit_already_running() { return ESP_OK; }

}

namespace orcsdr::storage {

struct File::State {
  ~State() {
    if (stream) fclose(stream);
    if (write_buffer) heap_caps_free(write_buffer);
    if (directory) closedir(directory);
  }
  FILE* stream = nullptr;
  uint8_t* write_buffer = nullptr;
  bool write_buffer_configured = false;
  DIR* directory = nullptr;
  std::string path;
};

File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return state_ && (state_->stream || state_->directory); }
size_t File::read(uint8_t* data, size_t size) { return !state_ || !state_->stream ? 0 : fread(data, 1, size, state_->stream); }
size_t File::read(char* data, size_t size) { return read(reinterpret_cast<uint8_t*>(data), size); }
size_t File::readBytes(char* data, size_t size) { return read(data, size); }
size_t File::readBytesUntil(char delimiter, char* data, size_t size) {
  if (!state_ || !state_->stream || data == nullptr || size == 0) return 0;
  size_t count = 0;
  for (; count < size; ++count) { const int c = fgetc(state_->stream); if (c == EOF || c == delimiter) break; data[count] = static_cast<char>(c); }
  return count;
}
size_t File::write(const uint8_t* data, size_t size) { return !state_ || !state_->stream ? 0 : fwrite(data, 1, size, state_->stream); }
size_t File::printf(const char* format, ...) { if (!state_ || !state_->stream) return 0; va_list args; va_start(args, format); const int result = vfprintf(state_->stream, format, args); va_end(args); return result > 0 ? static_cast<size_t>(result) : 0; }
size_t File::print(const char* value) { return value ? write(reinterpret_cast<const uint8_t*>(value), strlen(value)) : 0; }
bool File::available() const { if (!state_ || !state_->stream) return false; const long here = ftell(state_->stream); fseek(state_->stream, 0, SEEK_END); const long end = ftell(state_->stream); fseek(state_->stream, here, SEEK_SET); return here < end; }
size_t File::size() const { if (!state_ || !state_->stream) return 0; const long here = ftell(state_->stream); fseek(state_->stream, 0, SEEK_END); const long end = ftell(state_->stream); fseek(state_->stream, here, SEEK_SET); return end > 0 ? static_cast<size_t>(end) : 0; }
size_t File::position() const { return !state_ || !state_->stream ? 0 : static_cast<size_t>(ftell(state_->stream)); }
bool File::seek(size_t position) { return state_ && state_->stream && fseek(state_->stream, static_cast<long>(position), SEEK_SET) == 0; }
bool File::flush() { return !state_ || !state_->stream || fflush(state_->stream) == 0; }
bool File::sync() {
  return state_ && state_->stream && fflush(state_->stream) == 0 &&
         fsync(fileno(state_->stream)) == 0;
}
bool File::truncate(size_t length) {
  if(!state_||!state_->stream||length>static_cast<size_t>(LONG_MAX)||
      !sync()||length>size())return false;
  return ftruncate(fileno(state_->stream),static_cast<off_t>(length))==0&&
      fseek(state_->stream,0,SEEK_END)==0;
}
bool File::close() {
  if (!state_) return true;
  bool ok = true;
  if (state_->stream) {
    ok = fclose(state_->stream) == 0;
    state_->stream = nullptr;
  }
  if (state_->write_buffer) {
    heap_caps_free(state_->write_buffer);
    state_->write_buffer = nullptr;
  }
  if (state_->directory) {
    ok = closedir(state_->directory) == 0 && ok;
    state_->directory = nullptr;
  }
  state_.reset();
  return ok;
}
bool File::isDirectory() const { return state_ && state_->directory != nullptr; }
const char* File::name() const { return state_ ? state_->path.c_str() : ""; }
uint64_t File::getLastWrite() const { struct stat info{}; const std::string path = state_ ? mounted_path(state_->path.c_str()) : ""; return state_ && stat(path.c_str(), &info) == 0 ? static_cast<uint64_t>(info.st_mtime) : 0; }
File File::openNextFile() {
  if (!state_ || !state_->directory) return {};
  while (dirent* entry = readdir(state_->directory)) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
    std::string path = state_->path + (state_->path.back() == '/' ? "" : "/") + entry->d_name;
    return FileSystem{}.open(path.c_str(), FILE_READ);
  }
  return {};
}

File FileSystem::open(const char* path, const char* mode, bool) const {
  if (!path || !orcsdr::storage::mounted()) return {};
  const std::string mounted = mounted_path(path);
  struct stat info{};
  // A kept reader ("rk") names a file: it skips the directory test, a second walk of the path.
  const bool kept_reader_mode = mode && strchr(mode, 'k');
  if (!kept_reader_mode && stat(mounted.c_str(), &info) == 0 && S_ISDIR(info.st_mode)) {
    auto state = std::make_shared<File::State>(); state->directory = opendir(mounted.c_str()); state->path = path; return File{std::move(state)};
  }
  auto state = std::make_shared<File::State>();
  const bool appending = mode && mode[0] == 'a';   // FILE_APPEND: keep the existing content, create the file if missing
  const bool updating = mode && strchr(mode, '+');
  const bool truncating = mode && mode[0] == 'w';
  const bool writing = truncating || appending || updating;
  const char* native_mode = appending ? (updating ? "a+b" : "ab")
      : truncating ? (updating ? "w+b" : "wb")
      : updating ? "r+b" : "rb";
  state->stream = fopen(mounted.c_str(), native_mode);
  // "rk": a reader that stays open (the SD database pack). Its stdio buffer goes to PSRAM too,
  // so a long-lived handle costs no internal RAM.
  const bool kept_reader = !writing && mode && strchr(mode, 'k');
  const size_t buffer_bytes = writing ? kWriteBufferBytes : kKeptReadBufferBytes;
  if (state->stream && (writing || kept_reader)) {
    state->write_buffer = static_cast<uint8_t*>(heap_caps_malloc(
        buffer_bytes,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_CACHE_ALIGNED));
    if (state->write_buffer) {
      state->write_buffer_configured =
          setvbuf(state->stream, reinterpret_cast<char*>(state->write_buffer), _IOFBF,
                  buffer_bytes) == 0;
      if (!state->write_buffer_configured) {
        heap_caps_free(state->write_buffer);
        state->write_buffer = nullptr;
      }
    }
  }
  if (writing && g_report_next_write_buffer) {
    g_report_next_write_buffer = false;
    size_t alignment = 0;
    const bool alignment_ok =
        esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &alignment) == ESP_OK && alignment > 0;
    printf("RTL_SD_BUFFER bytes=%u alignment=%u ptr_aligned=%d size_aligned=%d "
           "psram=%d setvbuf=%d\n",
           static_cast<unsigned>(kWriteBufferBytes), static_cast<unsigned>(alignment),
           state->write_buffer && alignment_ok &&
                   reinterpret_cast<uintptr_t>(state->write_buffer) % alignment == 0,
           alignment_ok && kWriteBufferBytes % alignment == 0,
           state->write_buffer && esp_ptr_external_ram(state->write_buffer),
           state->write_buffer_configured ? 1 : 0);
  }
  state->path = path;
  return File{std::move(state)};
}
bool FileSystem::exists(const char* path) const { const std::string mounted = mounted_path(path); struct stat info{}; return path && stat(mounted.c_str(), &info) == 0; }
bool FileSystem::mkdir(const char* path) const { const std::string mounted = mounted_path(path); return path && (::mkdir(mounted.c_str(), 0775) == 0 || errno == EEXIST); }
bool FileSystem::remove(const char* path) const { const std::string mounted = mounted_path(path); return path && unlink(mounted.c_str()) == 0; }
EntryStatus FileSystem::status(const char* path) const {
  if(!path||!mounted())return EntryStatus::error;
  struct stat info{};
  if(::stat(mounted_path(path).c_str(),&info)==0)
    return S_ISDIR(info.st_mode)?EntryStatus::directory:EntryStatus::file;
  return errno==ENOENT?EntryStatus::missing:EntryStatus::error;
}
bool FileSystem::rename(const char* from, const char* to) const { const std::string source = mounted_path(from); const std::string destination = mounted_path(to); return from && to && ::rename(source.c_str(), destination.c_str()) == 0; }

}  // namespace orcsdr::storage

namespace orcsdr::storage {

bool mount_tab5_sd() {
  if (g_mounted) return true;
  esp_vfs_fat_sdmmc_mount_config_t mount = {.format_if_mount_failed = false, .max_files = 8, .allocation_unit_size = 16 * 1024, .disk_status_check_enable = false, .use_one_fat = false};
#if ORCSDR_BOARD_COREP4X
  // CoreP4X microSD is SPI mode by design (SDMMC slot 1 belongs to the C6
  // add-on): SPI3, CS50 MOSI7 MISO8 SCK10, 20 MHz cap, mount point /sd.
  // Card power is the L3B rail, already on from board bring-up. An absent
  // card is a normal state, not an error path.
  if (!orcsdr::board_corep4x::sd_card_detected()) {
    ESP_LOGI("orcsdr_storage", "SDSPI no card (IO13 high)");
    return false;
  }
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI3_HOST;
  host.max_freq_khz = 20000;
  spi_bus_config_t bus{};
  bus.mosi_io_num = GPIO_NUM_7;
  bus.miso_io_num = GPIO_NUM_8;
  bus.sclk_io_num = GPIO_NUM_10;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 2048;
  static bool spi_bus_ready = false;
  if (!spi_bus_ready) {
    const esp_err_t bus_result =
        spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO);
    if (bus_result != ESP_OK && bus_result != ESP_ERR_INVALID_STATE) {
      ESP_LOGE("orcsdr_storage", "SDSPI bus init failed: %s",
               esp_err_to_name(bus_result));
      return false;
    }
    spi_bus_ready = true;
  }
  sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot.gpio_cs = GPIO_NUM_50;
  slot.host_id = SPI3_HOST;
  const esp_err_t mount_result =
      esp_vfs_fat_sdspi_mount("/sd", &host, &slot, &mount, &g_card);
  g_mounted = mount_result == ESP_OK;
  if (g_mounted) sdmmc_card_print_info(stdout, g_card);
  else ESP_LOGE("orcsdr_storage", "SDSPI mount failed: %s", esp_err_to_name(mount_result));
  return g_mounted;
#elif ORCSDR_BOARD_GUITION7
  g_mounted = orcsdr::board_guition7::mount_card("/sd", mount, &sdmmc_dma_buffer_aligned, &g_card);
  return g_mounted;
#elif ORCSDR_BOARD_CROWPANEL9
  g_mounted = orcsdr::board_crowpanel9::mount_card("/sd", mount, &sdmmc_dma_buffer_aligned,
                                                   orcsdr::wifi::hosted_transport_ready(), &g_card);
  return g_mounted;
#else
  // M5Stack's Tab5 reference uses native SDMMC Slot 0 for the card. ESP-Hosted
  // owns Slot 1 for the C6, so both devices use their intended slots.
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.check_buffer_alignment = &sdmmc_dma_buffer_aligned;
  host.slot = SDMMC_HOST_SLOT_0;
  host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
  if (orcsdr::wifi::hosted_transport_ready()) {
    host.init = &sdmmc_host_init_already_running;
    host.deinit = &sdmmc_host_deinit_already_running;
  }
  if (!g_sd_power) {
    const sd_pwr_ctrl_ldo_config_t ldo = {.ldo_chan_id = 4};
    const esp_err_t power_result = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &g_sd_power);
    if (power_result != ESP_OK) {
      ESP_LOGE("orcsdr_storage", "SD LDO4 init failed: %s", esp_err_to_name(power_result));
      return false;
    }
  }
  host.pwr_ctrl_handle = g_sd_power;
#if ORCSDR_BOARD_WS4B
  // The card slot's power switch is GPIO45, low = on. Nothing else on this board drives it.
  (void)gpio_reset_pin(GPIO_NUM_45);
  (void)gpio_set_direction(GPIO_NUM_45, GPIO_MODE_OUTPUT);
  (void)gpio_set_level(GPIO_NUM_45, 0);
  vTaskDelay(pdMS_TO_TICKS(20));
#endif
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 4;
  slot.clk = GPIO_NUM_43;
  slot.cmd = GPIO_NUM_44;
  slot.d0 = GPIO_NUM_39;
  slot.d1 = GPIO_NUM_40;
  slot.d2 = GPIO_NUM_41;
  slot.d3 = GPIO_NUM_42;
  const esp_err_t mount_result = esp_vfs_fat_sdmmc_mount("/sd", &host, &slot, &mount, &g_card);
  g_mounted = mount_result == ESP_OK;
  if (g_mounted) sdmmc_card_print_info(stdout, g_card);
  else ESP_LOGE("orcsdr_storage", "SDMMC Slot0 mount failed: %s", esp_err_to_name(mount_result));
  return g_mounted;
#endif
}

bool mounted() { return g_mounted; }
FileSystem& filesystem() { return g_filesystem; }
uint64_t total_bytes() { uint64_t total, free; return sd_space(&total, &free) ? total : 0; }
uint64_t used_bytes() { uint64_t total, free; return sd_space(&total, &free) ? total - free : 0; }
uint64_t free_bytes() { uint64_t total, free; return sd_space(&total, &free) ? free : 0; }
bool query_free_bytes(uint64_t* available) {
  if(!available)return false;
  uint64_t total=0;return sd_space(&total,available);
}

bool run_file_semantics_check() {
  if (!mount_tab5_sd() || !g_filesystem.mkdir("/orcsdr")) return false;
  constexpr const char* kPath = "/orcsdr/sdcheck.bin";
  constexpr const char* kRenamed = "/orcsdr/sdcheck.renamed";
  constexpr uint8_t kPayload[] = "OrcSDR storage semantics check";
  if (g_filesystem.exists(kPath)) (void)g_filesystem.remove(kPath);
  if (g_filesystem.exists(kRenamed)) (void)g_filesystem.remove(kRenamed);

  File file = g_filesystem.open(kPath, FILE_WRITE, true);
  const bool create_ok = static_cast<bool>(file);
  const bool write_ok = create_ok && file.write(kPayload, sizeof(kPayload)) == sizeof(kPayload);
  const bool flush_ok = write_ok && file.flush();
  const bool sync_ok = flush_ok && file.sync();
  // Check committed metadata without a duplicate open of a writable FAT file.
  struct stat committed{};
  const bool synced_metadata_ok = sync_ok &&
      stat(mounted_path(kPath).c_str(), &committed) == 0 &&
      committed.st_size == sizeof(kPayload);
  const bool write_close_ok = create_ok && file.close();

  uint8_t actual[sizeof(kPayload)]{};
  File reader = write_close_ok ? g_filesystem.open(kPath, FILE_READ) : File{};
  const bool read_ok = reader && reader.read(actual, sizeof(actual)) == sizeof(actual) &&
                       memcmp(actual, kPayload, sizeof(kPayload)) == 0;
  const bool close_ok = write_close_ok && reader.close();
  const bool rename_ok = read_ok && close_ok && g_filesystem.rename(kPath, kRenamed);
  const bool remove_ok = rename_ok && g_filesystem.remove(kRenamed);
  const bool pass = create_ok && write_ok && flush_ok && sync_ok && synced_metadata_ok && close_ok && read_ok && rename_ok &&
                    remove_ok;
  if (g_filesystem.exists(kPath)) (void)g_filesystem.remove(kPath);
  if (g_filesystem.exists(kRenamed)) (void)g_filesystem.remove(kRenamed);
  printf("RTL_SD_SELF_CHECK_RESULT create=%d write=%d flush=%d sync=%d synced_metadata=%d close=%d read=%d "
         "rename=%d remove=%d pass=%d\n",
         create_ok, write_ok, flush_ok, sync_ok, synced_metadata_ok, close_ok, read_ok, rename_ok, remove_ok, pass);
  fflush(stdout);
  return pass;
}

bool run_write_benchmark(uint32_t file_mib) {
  if (file_mib < 4 || file_mib > 64) {
    printf("RTL_SD_BENCH_ERROR reason=file_size\n");
    fflush(stdout);
    return false;
  }
  if (!mount_tab5_sd()) {
    printf("RTL_SD_BENCH_ERROR reason=sd_mount\n");
    fflush(stdout);
    return false;
  }
  constexpr const char* kDirectory = "/orcsdr";
  constexpr const char* kPath = "/orcsdr/sdbench.bin";
  constexpr size_t kMaxChunk = 128 * 1024;
  const uint64_t total_bytes = static_cast<uint64_t>(file_mib) * 1024u * 1024u;
  if (!g_filesystem.mkdir(kDirectory)) {
    printf("RTL_SD_BENCH_ERROR reason=mkdir\n");
    fflush(stdout);
    return false;
  }
  size_t cache_alignment = 0;
  if (esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &cache_alignment) != ESP_OK ||
      cache_alignment == 0) {
    printf("RTL_SD_BENCH_ERROR reason=cache_alignment\n");
    fflush(stdout);
    return false;
  }
  uint8_t* buffer = static_cast<uint8_t*>(heap_caps_malloc(
      kMaxChunk, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_CACHE_ALIGNED));
  if (!buffer) {
    printf("RTL_SD_BENCH_ERROR reason=psram_buffer bytes=%u\n",
           static_cast<unsigned>(kMaxChunk));
    fflush(stdout);
    return false;
  }
  for (size_t i = 0; i < kMaxChunk; ++i)
    buffer[i] = static_cast<uint8_t>((i * 131u + 17u) & 0xffu);

  printf("RTL_SD_BENCH_BEGIN file_mib=%lu bytes=%llu path=%s buffering=production "
         "cache_alignment=%u address_aligned=%d\n",
         static_cast<unsigned long>(file_mib),
         static_cast<unsigned long long>(total_bytes), kPath,
         static_cast<unsigned>(cache_alignment),
         reinterpret_cast<uintptr_t>(buffer) % cache_alignment == 0 ? 1 : 0);
  sdmmc_card_print_info(stdout, g_card);
  bool pass = true;
  g_report_next_write_buffer = true;
  for (const size_t chunk : benchmark::kChunkBytes) {
    double loop_sum = 0.0;
    double durable_sum = 0.0;
    const size_t runs = benchmark::repetitions(chunk);
    for (size_t iteration = 1; iteration <= runs; ++iteration) {
      File file = g_filesystem.open(kPath, FILE_WRITE, true);
      uint64_t written = 0;
      const int64_t started_us = esp_timer_get_time();
      while (file && written < total_bytes) {
        const size_t request = static_cast<size_t>(
            std::min<uint64_t>(chunk, total_bytes - written));
        const size_t wrote = file.write(buffer, request);
        if (wrote != request) {
          printf("RTL_SD_BENCH_ERROR chunk=%u iteration=%u wrote=%u expected=%u\n",
                 static_cast<unsigned>(chunk), static_cast<unsigned>(iteration),
                 static_cast<unsigned>(wrote), static_cast<unsigned>(request));
          pass = false;
          break;
        }
        written += wrote;
        if ((written & ((1u << 20) - 1u)) == 0) vTaskDelay(1);
      }
      const uint64_t loop_us = static_cast<uint64_t>(esp_timer_get_time() - started_us);
      const bool flush_ok = file.flush();
      const bool close_ok = file.close();
      const uint64_t durable_us = static_cast<uint64_t>(esp_timer_get_time() - started_us);
      const bool remove_ok = !g_filesystem.exists(kPath) || g_filesystem.remove(kPath);
      const double loop_rate = benchmark::mib_per_second(written, loop_us);
      const double durable_rate = benchmark::mib_per_second(written, durable_us);
      printf("RTL_SD_BENCH_RUN chunk=%u iteration=%u bytes=%llu loop_us=%llu "
             "durable_us=%llu loop_mib_s=%.3f durable_mib_s=%.3f "
             "flush=%d close=%d remove=%d pass=%d\n",
             static_cast<unsigned>(chunk), static_cast<unsigned>(iteration),
             static_cast<unsigned long long>(written),
             static_cast<unsigned long long>(loop_us),
             static_cast<unsigned long long>(durable_us), loop_rate, durable_rate,
             flush_ok ? 1 : 0, close_ok ? 1 : 0, remove_ok ? 1 : 0,
             pass && written == total_bytes && flush_ok && close_ok && remove_ok ? 1 : 0);
      fflush(stdout);
      if (!pass || written != total_bytes || !flush_ok || !close_ok || !remove_ok) {
        pass = false;
        break;
      }
      loop_sum += loop_rate;
      durable_sum += durable_rate;
    }
    if (!pass) break;
    printf("RTL_SD_BENCH_SUMMARY chunk=%u runs=%u loop_avg_mib_s=%.3f "
           "durable_avg_mib_s=%.3f\n",
           static_cast<unsigned>(chunk), static_cast<unsigned>(runs),
           loop_sum / runs, durable_sum / runs);
    fflush(stdout);
  }
  heap_caps_free(buffer);
  if (g_filesystem.exists(kPath)) (void)g_filesystem.remove(kPath);
  printf("RTL_SD_BENCH_DONE pass=%d\n", pass ? 1 : 0);
  fflush(stdout);
  return pass;
}

}  // namespace orcsdr::storage
