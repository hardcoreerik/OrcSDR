// Signal Hunt capture: a saved pair is complete or reported failed, and an earlier recording is never overwritten.
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include <freertos/task.h>

#include "fake_storage.hpp"
#include "hunt_capture.hpp"

using namespace orcsdr::hunt_capture;

static int g_gain = kGainAuto;
static uint32_t g_lost = 0;   // what the receiver says it has lost

static Status record(uint32_t sequence, int lost_during = 0) {
  Request request;
  request.slug = "acars";
  request.center_hz = 131550000;
  request.sample_rate = 1000;
  request.seconds = 40;   // 80 000 bytes
  request.gain_tenth_db = g_gain;
  request.lost_blocks = [] { return g_lost; };
  assert(start(request, sequence));
  const std::vector<uint8_t> block(4096, 127);
  for (int i = 0; i < 25; ++i) {
    if (i == 5) g_lost += static_cast<uint32_t>(lost_during);
    offer(block.data(), block.size());
  }
  for (int i = 0; i < 2000 && status().state != State::done && status().state != State::failed; ++i) vTaskDelay(1);
  const Status s = status();
  acknowledge();
  return s;
}

int main() {
  assert(begin());

  Status s = record(1);
  assert(s.state == State::done && s.sequence == 1 && s.written_bytes == 80000);
  assert(fake::files.at("/orcsdr/hunt/0001_acars.sigmf-data").size() == 80000);
  assert(fake::files.at("/orcsdr/hunt/0001_acars.sigmf-meta").find("131550000") != std::string::npos);

  // The caller's count restarted (card inserted late, log line lost): the next free number is used instead.
  fake::files["/orcsdr/hunt/0001_acars.sigmf-data"] = "keep me";
  fake::files["/orcsdr/hunt/0002_acars.sigmf-meta"] = "keep me too";
  s = record(1);
  assert(s.state == State::done && s.sequence == 3);
  assert(fake::files.at("/orcsdr/hunt/0001_acars.sigmf-data") == "keep me");
  assert(fake::files.at("/orcsdr/hunt/0002_acars.sigmf-meta") == "keep me too");

  // A description that cannot be written is a failed recording, and no cut-off file is left behind.
  fake::fail_suffix = ".sigmf-meta";
  s = record(4);
  assert(s.state == State::failed && std::string(s.error) == "metadata write failed");
  assert(!fake::files.count("/orcsdr/hunt/0004_acars.sigmf-meta"));

  fake::fail_suffix = ".sigmf-data";
  s = record(5);
  assert(s.state == State::failed && std::string(s.error) == "card write failed");

  // Automatic gain is described as automatic, never as 0 dB; a manual gain keeps its value.
  const auto meta_has = [](const char* path, const char* what) { return fake::files.at(path).find(what) != std::string::npos; };
  assert(meta_has("/orcsdr/hunt/0003_acars.sigmf-meta", "\"orcsense:gain_mode\":\"auto\","));
  assert(!meta_has("/orcsdr/hunt/0003_acars.sigmf-meta", "gain_tenth_db"));
  fake::fail_suffix.clear();
  g_gain = 297;
  s = record(9);
  assert(s.state == State::done && meta_has("/orcsdr/hunt/0009_acars.sigmf-meta", "\"orcsense:gain_tenth_db\":297,"));
  g_gain = 0;
  s = record(10);
  assert(s.state == State::done && meta_has("/orcsdr/hunt/0010_acars.sigmf-meta", "\"orcsense:gain_tenth_db\":0,"));

  // Blocks the receiver lost before offer() are in the status and in the description; earlier losses are not.
  fake::fail_suffix.clear();
  g_lost = 7;
  s = record(6);
  assert(s.state == State::done && s.dropped_blocks == 0);
  assert(fake::files.at("/orcsdr/hunt/0006_acars.sigmf-meta").find("\"orcsense:dropped_blocks\":0}") != std::string::npos);
  s = record(7, 3);
  assert(s.state == State::done && s.dropped_blocks == 3);
  assert(fake::files.at("/orcsdr/hunt/0007_acars.sigmf-meta").find("\"orcsense:dropped_blocks\":3}") != std::string::npos);
  s = record(8, -5);   // the stream restarted and its count with it
  assert(s.dropped_blocks == 1);

  end();
  assert(ring_bytes() == 0);
  std::puts("hunt_capture_tests ok");
}
