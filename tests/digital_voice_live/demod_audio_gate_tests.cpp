// The speaker batch handover: taking exclusive audio waits for a demodulator write already in progress and refuses new ones.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "demod_audio_gate.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define REQUIRE(x)                                                           \
  do {                                                                       \
    if (!(x)) {                                                              \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);      \
      std::exit(1);                                                          \
    }                                                                        \
  } while (0)

namespace {
void pause_1ms() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

void test_waits_for_writer_inside() {
  orcsdr::DemodAudioGate gate;
  REQUIRE(gate.enter());                      // a write is in progress
  std::atomic<bool> owned{false}, waiting{false};
  std::thread taker([&] {
    REQUIRE(gate.set(true, [&] { waiting = true; pause_1ms(); }, 5000));
    owned = true;
  });
  for (int i = 0; i < 4000 && !waiting; ++i) pause_1ms();
  REQUIRE(waiting && !owned);                 // inside the handover wait, not handed over while the write runs
  gate.leave();
  taker.join();
  REQUIRE(owned && !gate.enter());            // and no new write is let in
  REQUIRE(gate.set(false, pause_1ms) && gate.enter());
  gate.leave();
}

int g_batch = 0;                              // stands for the samples waiting in the speaker batch

void test_bounded_wait() {
  orcsdr::DemodAudioGate gate([] { g_batch = 0; });
  REQUIRE(gate.enter());
  g_batch = 100;                              // a demodulator write that outlasts the wait, leaving a part-batch
  int waits = 0;
  REQUIRE(!gate.set(true, [&] { ++waits; }, 7));
  REQUIRE(waits == 7 && !gate.enter());
  REQUIRE(!gate.owned() && g_batch == 100);   // gave up waiting: still not the owner's batch
  gate.leave();
  REQUIRE(gate.owned() && g_batch == 0);      // dropped before the owner writes
  g_batch = 5;                                // the owner's own samples
  REQUIRE(!gate.enter() && gate.owned() && g_batch == 5);
  REQUIRE(gate.set(false, pause_1ms) && !gate.owned() && g_batch == 5);
  REQUIRE(gate.set(true, pause_1ms) && g_batch == 0);   // and on every later take
}

// A writer that is inside never overlaps the owner after set() has returned.
void test_no_overlap() {
  orcsdr::DemodAudioGate gate;
  std::atomic<bool> stop{false};
  int batch = 0;                              // written without synchronisation of its own: the gate provides it
  std::thread writer([&] {
    while (!stop) {
      if (gate.enter()) {
        ++batch;
        gate.leave();
      }
    }
  });
  for (int round = 0; round < 2000; ++round) {
    REQUIRE(gate.set(true, [] { std::this_thread::yield(); }, 1000000));
    batch = 0;
    for (int i = 0; i < 20; ++i) ++batch;
    REQUIRE(batch == 20);
    gate.set(false, pause_1ms);
  }
  stop = true;
  writer.join();
}
}  // namespace

int main() {
  test_waits_for_writer_inside();
  test_bounded_wait();
  test_no_overlap();
  std::puts("Demodulator audio gate tests passed");
  return 0;
}
