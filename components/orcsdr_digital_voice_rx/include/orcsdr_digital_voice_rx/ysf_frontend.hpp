// OrcSDR receive-only YSF C4FM front end: 48 kS/s complex IQ -> on-air hard dibits.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace orcsdr::digital_voice_rx::ysf {

// Caller-owned channelized complex IQ at 48,000 samples/s. Any amplitude
// scaling: only the phase is used.
struct IQSample {
    float re = 0.0F;
    float im = 0.0F;
};

// One hard decision. The two on-air bits are (dibit >> 1) then (dibit & 1),
// which is the order Scanner::push() expects.
struct FrontendSymbol {
    std::uint64_t sample_index = 0; // approximate IQ sample of the symbol centre since reset()
    float error_hz = 0.0F;          // slicer residual; NOT a bit-error probability
    float level = 0.0F;             // slicer input in symbol units, nominal -3, -1, +1, +3
    std::uint16_t frame_symbol = 0; // 0..479 within the 100 ms frame; 0..19 is the sync
    std::uint8_t dibit = 0;         // 00 +900 Hz, 01 +2700, 10 -900, 11 -2700
    bool acquired = false;          // first symbol after a new lock: reset any bit-stream consumer here
    bool sync_matched = false;      // this frame's sync correlated (false: coasting on the previous one)
};
using SymbolSink = void (*)(const FrontendSymbol&, void* user) noexcept;

struct FrontendStats {
    std::uint64_t samples = 0;
    std::uint64_t symbols = 0;
    std::uint64_t acquisitions = 0;
    std::uint64_t syncs_tracked = 0;
    std::uint64_t syncs_missed = 0;
    std::uint64_t losses = 0;
    bool locked = false;
    bool inverted = false;               // spectrum/polarity inversion was detected and undone
    float carrier_offset_hz = 0.0F;      // as seen at the input, before polarity correction
    float outer_deviation_hz = 0.0F;     // fitted +/-3 level
    float symbol_period_samples = 10.0F; // 10.0 nominal
    float sync_quality = 0.0F;           // 0..1 squared correlation; NOT CRC evidence
};

// Fixed memory, no allocation, single-precision signal path. Emits nothing until
// a frame sync correlates, then every symbol of each 480-symbol frame, sync
// included, sliced from measured samples. A lock is NOT a decoded frame: only
// the FICH CRC in metadata.hpp is evidence. reset() on every retune or gap in IQ.
class Frontend final {
public:
    Frontend() noexcept;
    void reset() noexcept;
    // False (nothing consumed) on a null pointer or any non-finite sample.
    [[nodiscard]] bool feed(const IQSample* iq, std::size_t count,
                            SymbolSink sink, void* user = nullptr) noexcept;
    [[nodiscard]] const FrontendStats& stats() const noexcept { return stats_; }

    static constexpr std::size_t kChannelTaps = 63;
    static constexpr std::size_t kPulseTaps = 81;
    static constexpr std::size_t kHistory = 512; // power of two, filtered discriminator samples

private:
    struct Fit {
        float quality = 0.0F;
        float offset_hz = 0.0F;
        float level_hz = 0.0F; // per unit level, negative when inverted
    };
    [[nodiscard]] float filter(const IQSample& sample) noexcept;
    [[nodiscard]] float at(std::uint64_t index) const noexcept;
    [[nodiscard]] float between(std::uint64_t base, float offset) const noexcept;
    [[nodiscard]] Fit fit_sync(std::uint64_t base, float offset, float period) const noexcept;
    void search(SymbolSink sink, void* user) noexcept;
    void run(SymbolSink sink, void* user) noexcept;
    void emit(SymbolSink sink, void* user) noexcept;
    [[nodiscard]] bool track_sync() noexcept;
    void drop_lock() noexcept;

    std::array<float, kChannelTaps> channel_taps_{};
    std::array<float, kPulseTaps> pulse_taps_{};
    // Histories are stored twice so each filter reads one contiguous run.
    std::array<float, 2 * kChannelTaps> hist_re_{};
    std::array<float, 2 * kChannelTaps> hist_im_{};
    std::array<float, 2 * kPulseTaps> hist_hz_{};
    std::array<float, kHistory> filtered_{};
    std::size_t channel_pos_ = 0;
    std::size_t pulse_pos_ = 0;
    std::uint64_t processed_ = 0;
    IQSample previous_{};

    // Acquisition candidate.
    bool candidate_ = false;
    std::uint64_t candidate_end_ = 0;
    Fit candidate_fit_{};
    float quality_before_ = 0.0F;
    float quality_after_ = 0.0F;
    float last_quality_ = 0.0F;

    // Lock. The next symbol centre is next_base_ + next_offset_.
    std::uint64_t next_base_ = 0;
    float next_offset_ = 0.0F;
    float period_ = 10.0F;
    float offset_hz_ = 0.0F;
    float level_hz_ = 900.0F;
    std::uint16_t frame_symbol_ = 0;
    std::uint8_t missed_ = 0;
    bool frame_checked_ = false;
    bool frame_matched_ = false;
    bool announce_ = false;
    FrontendStats stats_{};
};

struct FramedFich {
    Fich fich{};                    // CRC and FEC valid
    std::uint64_t sample_index = 0; // approximate IQ sample of the frame's first symbol
    bool sync_matched = false;      // false: found in a frame the front end coasted into
};

// Takes the FICH from the front end's own frame position, so a wrong sync bit
// does not cost the frame the way Scanner's exact 40-bit match does. Evidence is
// the same: decode_fich() or nothing. Feed it every symbol in order.
class FrameDecoder final {
public:
    void reset() noexcept;
    [[nodiscard]] bool push(const FrontendSymbol& symbol, FramedFich& out) noexcept;

private:
    std::array<std::uint8_t, kFichBits> bits_{};
    std::uint64_t start_sample_ = 0;
    std::uint16_t expected_ = 0;
    bool collecting_ = false;
};

} // namespace orcsdr::digital_voice_rx::ysf
