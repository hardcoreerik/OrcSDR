// Host replay: CU8 240 kS/s file (channel 60 kHz above the capture centre, as the Tab5 stream is laid out) through the
// production dv_radio chain. Prints every verified event and the final counters. Real captures: no synthetic data.
// usage: dv_replay <file.cu8> <channel_hz> [mask 1..63] [file for D-STAR voice bits, one 72-character line per frame]
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <vector>

#include "dv_dstar.hpp"
#include "dv_radio.hpp"
#include "dv_ysf.hpp"

using namespace orcsdr;
static uint32_t g_now = 1000;
static bool ready() { return true; }
static bool tune(uint32_t, uint32_t) { return true; }
static void release() {}
static uint32_t now() { return g_now; }
static uint32_t us() { return g_now * 1000u; }
static uint64_t lost() { return 0; }

int main(int argc, char** argv) {
  if (argc < 3) { std::puts("usage: dv_replay file.cu8 channel_hz [mask]"); return 2; }
  FILE* f = std::fopen(argv[1], "rb");
  if (!f) { std::puts("cannot open"); return 2; }
  dv_radio::Hooks h; h.device_ready = ready; h.tune = tune; h.release = release; h.now_ms = now; h.micros = us; h.lost_samples = lost;
  dv_radio::install(h);
  if (!dv_radio::start()) return 3;
  dv_radio::set_voice_queue_enabled(true);
  if (argc > 3) dv_radio::set_protocol_mask(static_cast<uint8_t>(std::atoi(argv[3])));
  dv_radio::tune_channel(static_cast<uint32_t>(std::strtoul(argv[2], nullptr, 10)));
  g_now += 700;
  FILE* bits = nullptr;
  if (argc > 4) {
    std::error_code ec;
    if (std::filesystem::equivalent(argv[1], argv[4], ec)) { std::puts("the bits file is the input capture"); return 2; }
    if (!(bits = std::fopen(argv[4], "w"))) { std::puts("cannot write the bits file"); return 2; }
  }
  std::vector<uint8_t> buf(16384);
  size_t n, total = 0;
  unsigned shown = 0;
  while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0) {
    dv_radio::offer_iq(buf.data(), n, 240000);
    total += n / 2;
    g_now += static_cast<uint32_t>(n / 2 * 1000 / 240000);   // real-time spacing: no false gap resets
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) {
      if (shown++ < 40)
        std::printf("  t=%6.2fs %s ev=%s ran=%u%s cc=%u%s slot=%u%s src=%u%s dst=%u%s grp=%d rf=%u\n", total / 240000.0,
                    digital_voice_ui::protocol_name(e.protocol), digital_voice_ui::evidence_name(e.evidence), e.ran,
                    e.ran_valid ? "(v)" : "", e.colour_code, e.colour_code_valid ? "(v)" : "", e.slot, e.slot_valid ? "(v)" : "(unk)",
                    e.source_id, e.has_source ? "(v)" : "", e.destination_id, e.has_destination ? "(v)" : "", e.group_call,
                    e.nxdn_rf_channel);
      if (e.ysf_fich_valid && shown <= 40) std::printf("      fich=%08X source='%s' destination='%s'\n", unsigned(e.ysf_fich_raw), e.ysf_source, e.ysf_destination);
      if (e.dstar_header_valid && shown <= 40) std::printf("      my='%s' ur='%s' rpt1='%s' rpt2='%s'\n", e.dstar_my, e.dstar_ur, e.dstar_rpt1, e.dstar_rpt2);
    }
    dv_dstar::VoiceMsg dm;
    while (dv_dstar::pop_voice(&dm)) {
      if (!bits || dm.end) continue;
      for (auto b : dm.bits) std::fputc('0' + b, bits);
      std::fputc('\n', bits);
    }
    dv_ysf::VoiceMsg vm;
    while (dv_ysf::pop_voice(&vm)) {}
  }
  const bool read_failed = std::ferror(f) != 0;
  std::fclose(f);
  if (read_failed) { std::puts("reading the capture failed"); return 3; }
  if (bits) {
    const bool failed = std::ferror(bits) != 0;
    if (std::fclose(bits) != 0 || failed) { std::puts("cannot write the bits file"); return 3; }
  }
  const auto d = dv_dstar::stats();
  std::printf("dstar headers=%u late=%u ends=%u losses=%u voice=%u noisy=%u dropped=%u\n", d.headers, d.late_entries, d.ends, d.losses, d.voice_frames, d.noisy_frames, d.voice_dropped);
  const auto y = dv_ysf::stats();
  std::printf("ysf acq=%u frames=%u fich=%u calls=%u voice=%u dropped=%u\n", y.acquisitions, y.frames, y.fich_frames, y.calls, y.voice_frames, y.voice_dropped);
  char line[700]; dv_radio::format_status(line, sizeof(line));
  std::printf("%s\nshown %u events (first 40 printed)\n", line, shown);
  dv_radio::stop();
  return 0;
}
