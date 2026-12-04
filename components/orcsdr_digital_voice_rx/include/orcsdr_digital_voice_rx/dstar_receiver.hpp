// OrcSDR independent, receive-only D-STAR DV receiver: 48 kS/s complex IQ to header and voice frames.
// SPDX-License-Identifier: AGPL-3.0-or-later
// GMSK, 4800 bit/s. Frame layout per JARL STD: bit sync, 15-bit frame sync, 660-bit radio header, then 96-bit
// frames (72 voice, 24 slow data), with the data sync pattern in every 21st frame, and an end pattern.
// This produces the on-air voice bits. It does not run a vocoder, decode slow data, or handle DD mode.
#pragma once
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace orcsdr::digital_voice_rx::dstar {

using IQSample = ysf::IQSample;
inline constexpr std::uint8_t kWeakFrameLimit = 18;      // of 72 voice bits

inline constexpr std::size_t kVoiceBitCount = 72;
inline constexpr std::size_t kDataBitCount = 24;
inline constexpr std::size_t kVoiceFrameBits = kVoiceBitCount + kDataBitCount;
inline constexpr unsigned kFramesPerSync = 21;
inline constexpr std::uint32_t kDataSync24 = 0xAAB468;   // first bit on air is the most significant
inline constexpr std::uint16_t kEndSync15 = 0x09AF;      // 000100110101111, after 32 bits of 1010...

enum class EventKind : std::uint8_t {
    header, // a radio header passed its CRC
    voice,  // one 20 ms frame
    end,    // the end pattern was received
    lost,   // two expected data syncs in a row were not there
};

struct Event {
    EventKind kind = EventKind::lost;
    std::uint64_t sample_index = 0;       // approximate IQ sample at the end of the item
    Header header{};                      // kind == header
    std::array<std::uint8_t, kVoiceBitCount> voice{};   // kind == voice: on-air bits, 0/1
    std::array<std::uint8_t, kDataBitCount> data{};     // kind == voice: slow data or sync, still scrambled
    std::uint8_t sequence = 0;            // 0..20; 0 carries the data sync
    std::uint8_t weak_bits = 0;           // voice bits far from both nominal levels: above kWeakFrameLimit, treat as noise
    bool late_entry = false;              // this lock started at a data sync, not at a header
};

struct Stats {
    std::uint64_t samples = 0;
    std::uint32_t headers = 0, header_failures = 0, late_entries = 0, voice_frames = 0, ends = 0, losses = 0;
    std::uint32_t syncs_matched = 0, syncs_missed = 0;
    bool inverted = false;
    float carrier_offset_hz = 0.0F, deviation_hz = 0.0F; // deviation as fitted at a sync, below the peak
};

class Receiver final {
public:
    using Sink = void (*)(const Event& event, void* user) noexcept;

    Receiver() noexcept;
    void reset() noexcept;
    // False (and nothing consumed past that sample) on a non-finite input sample.
    [[nodiscard]] bool feed(const IQSample* iq, std::size_t count, Sink sink, void* user) noexcept;
    [[nodiscard]] const Stats& stats() const noexcept { return stats_; }

    static constexpr std::size_t kChannelTaps = 63;
    static constexpr std::size_t kPostTaps = 33;
    static constexpr std::size_t kHistory = 512;           // filtered samples; longer than a sync reference

private:
    enum class Mode : std::uint8_t { search, header, voice };
    struct Fit {
        float quality = 0.0F, offset = 0.0F, level = 0.0F;
        bool inverted = false;
    };
    struct Candidate {
        bool active = false, header = false;
        std::uint64_t end = 0;
        Fit fit{};
        float before = 0.0F, after = 0.0F;      // correlation either side of the peak
    };
    [[nodiscard]] float filter(const IQSample& sample) noexcept;
    [[nodiscard]] float at(std::uint64_t index) const noexcept { return history_[index % kHistory]; }
    [[nodiscard]] Fit fit(std::uint64_t end, std::uint64_t reference, unsigned bits) const noexcept;
    void search(Sink sink, void* user) noexcept;
    void lock(const Candidate& candidate) noexcept;
    void symbol(float hz, Sink sink, void* user) noexcept;
    void header_bit(std::uint8_t bit, Sink sink, void* user) noexcept;
    void voice_bit(std::uint8_t bit, float soft, Sink sink, void* user) noexcept;
    void check_sync() noexcept;
    void emit(Event& event, Sink sink, void* user) const noexcept;

    std::array<float, kChannelTaps> channel_taps_{};
    std::array<float, kPostTaps> post_taps_{};
    std::array<float, 2 * kChannelTaps> hist_re_{}, hist_im_{};
    std::array<float, 2 * kPostTaps> hist_hz_{};
    std::array<float, kHistory> history_{};
    std::size_t channel_pos_ = 0, post_pos_ = 0;
    std::uint64_t processed_ = 0;
    IQSample previous_{};

    Mode mode_ = Mode::search;
    Candidate candidate_{};
    float last_quality_[2] = {};
    // Bit clock: the next decision is `due_` samples after sample `clock_`.
    std::uint64_t clock_ = 0;
    float due_ = 0.0F;
    float offset_hz_ = 0.0F, level_hz_ = 1200.0F;
    bool inverted_ = false;
    float previous_symbol_ = 0.0F;
    std::uint64_t symbol_sample_ = 0;

    std::array<std::uint8_t, kEncodedHeaderBits> header_bits_{};
    std::array<std::uint8_t, kVoiceFrameBits> frame_{};
    std::uint16_t count_ = 0;
    std::uint8_t sequence_ = 0, weak_ = 0, missed_ = 0;
    bool confirmed_ = false, late_ = false;
    Stats stats_{};
};

} // namespace orcsdr::digital_voice_rx::dstar
