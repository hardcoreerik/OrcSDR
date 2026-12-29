// Signal Hunt capture: a saved pair is complete or reported failed, and an earlier recording is never overwritten.
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include <freertos/task.h>

#include "fake_storage.hpp"
#include "hunt_capture.hpp"

using namespace orcsdr::hunt_capture;

static Status record(uint32_t sequence) {
  Request request;
  request.slug = "acars";
  request.center_hz = 131550000;
  request.sample_rate = 1000;
  request.seconds = 40;   // 80 000 bytes
  assert(start(request, sequence));
  const std::vector<uint8_t> block(4096, 127);
  for (int i = 0; i < 25; ++i) offer(block.data(), block.size());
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

  end();
  assert(ring_bytes() == 0);
  std::puts("hunt_capture_tests ok");
}
