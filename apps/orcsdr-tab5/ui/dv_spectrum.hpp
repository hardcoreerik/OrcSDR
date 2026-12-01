#pragma once
// Digital Voice spectrum producer: the genuine RF spectrum of the raw 240 kS/s IQ stream the DV receiver already owns.
//
//   DSP task --raw_iq_tap--> tap() --> rf_analysis (its own low-priority worker on core 1, FFT 1024, about 10 frames a second)
//                                                  |
//                                      observer: max-pooled 256-bin Frame (seqlock, PSRAM)
//   UI task  --read()--> PlotData (digital_voice_app.cpp refresh_plot)
//
// The stream is centred 60 kHz BELOW the selected channel (dv_radio::tune_channel), so the selected channel sits at +60 kHz in this spectrum.
// Nothing here draws, allocates per frame or blocks the DSP task: tap() copies the block (rf_analysis' own non-blocking offer) and returns.
// rf_analysis is shared with the RF Visualizer, RF Lab and AM Finder: DV enables it only while a DV screen shows it and disables it on leave.
#include <cstddef>
#include <cstdint>

namespace orcsdr::dv_spectrum {

constexpr size_t kBins = 256;          // display bins across the 240 kHz span (937.5 Hz each)
constexpr size_t kIq = 256;            // I/Q points kept for the scope
constexpr int16_t kFloorTenths = -1600;  // "nothing measured" level, tenths of dBFS

struct Frame {
  uint32_t seq = 0;                    // moves with every new frame
  uint32_t epoch = 0;                  // dv_radio stream epoch the block belonged to
  uint32_t center_hz = 0;              // tuner centre (channel - 60 kHz)
  uint32_t channel_hz = 0;             // the selected channel
  uint32_t span_hz = 0;
  uint32_t t_ms = 0;                   // millis() when the frame was produced
  uint16_t fft_size = 0, rbw_hz = 0;
  int16_t live[kBins] = {};            // tenths of dBFS, low to high frequency
  int16_t avg[kBins] = {};
  int16_t peak[kBins] = {};
  int16_t noise_tenths = kFloorTenths;
  int16_t strongest_tenths = kFloorTenths;
  int32_t strongest_offset_hz = 0;     // from the tuner centre
  uint16_t clip_permille = 0;          // IQ samples at the 8-bit rails
  int16_t dc_i_milli = 0, dc_q_milli = 0;
  uint16_t iq_count = 0;
  int8_t iq_i[kIq] = {}, iq_q[kIq] = {};
};

bool start();                          // allocate (PSRAM) and bring the analyser up; idempotent
void set_active(bool on);              // enable or disable the analysis. Cheap when unchanged.
bool active();
void stop();                           // disable and hand the shared analyser back
// DSP task (dv_radio Hooks::raw_iq_tap). Never blocks, never allocates.
void tap(const uint8_t* cu8, size_t bytes, uint32_t epoch, uint32_t channel_hz);
bool read(Frame* out);                 // UI task: a consistent copy of the newest frame. False until the first frame.
uint32_t input_drops();                // blocks the analyser could not take (it was still busy)

}  // namespace orcsdr::dv_spectrum
