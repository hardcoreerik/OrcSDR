#pragma once
// OrcSDR's side of the driver's acquisition metadata: configures it at install, carries each block's metadata from the USB
// callback to the DSP task, collects retune timing and answers RTL_DV ACQ. Serial syntax and numbers: rtl_acq_config.hpp.
// Lab settings are stored in NVS (namespace rtl_acq) until RTL_DV ACQ DEFAULT. As a guard against a setting that stops
// the board coming up, they are dropped after three boots with no RTL_DV ACQ STATUS.
#include <cstddef>
#include <cstdint>

#include "dv_acq_gate.hpp"
#include "esp_rtl_sdr.h"
#include "esp_rtl_sdr_acquisition.h"
#include "rtl_acq_config.hpp"

namespace orcsdr::rtl_acq {

void before_install(esp_rtl_sdr_config_t& cfg);          // USB transfer shape and drain grace
void after_install(esp_rtl_sdr_handle_t handle);         // acquisition metadata and settling guard, before the first start
uint32_t min_interval_ms();                              // between retunes in the receive session
void note_request();                                     // the application asked for a retune (any task)
void note_apply(uint32_t frequency_hz);                  // the session is about to call esp_rtl_sdr_retune_hz

// USB callback. The one IQ block event to process: the extended one while metadata is on, the plain one otherwise. nullptr:
// ignore this event. A returned block is described by the following stamp().
const esp_rtl_sdr_iq_block_t* block(esp_rtl_sdr_event_t event, const void* payload);
void stamp(uint8_t slot);                                // the block just returned was queued in this ring slot
void stamp_none(uint8_t slot);                           // a block without metadata (rtl_tcp) took this slot
void select(uint8_t slot);                               // DSP task: the block about to be processed
bool current(dv_acq::BlockInfo* out);                    // DSP task: its metadata; false = none
bool guard_configured();
uint32_t applied_center(uint32_t requested_hz);          // as the driver reports it

using WriteLine = void (*)(const char*);
bool command(const char* arg, WriteLine write);          // after "RTL_DV ACQ"

}  // namespace orcsdr::rtl_acq
