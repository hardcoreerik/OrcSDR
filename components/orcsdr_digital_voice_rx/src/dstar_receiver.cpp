// OrcSDR independent, receive-only D-STAR DV receiver.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// channel low pass -> phase discriminator -> low pass -> correlation with the
// header sync (bit sync + frame sync) or the data sync (offset, deviation,
// polarity, timing) -> one decision per bit, Gardner timing loop between syncs.
#include "orcsdr_digital_voice_rx/dstar_receiver.hpp"
#include <algorithm>
#include <cmath>

namespace orcsdr::digital_voice_rx::dstar {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr float kHzPerRadian = static_cast<float>(kChannelRateHz / (2.0 * kPi));
constexpr double kChannelCutoffHz = 5000.0;
constexpr double kPostCutoffHz = 2900.0;
constexpr unsigned kSps = kChannelRateHz / kSymbolRate; // 10
constexpr unsigned kHeaderRefBits = 25;
constexpr unsigned kDataRefBits = 24;
constexpr std::uint64_t kHeaderRef = (0x2AAULL << 15) | kFrameSync15; // 1010101010 + frame sync
constexpr std::uint64_t kWarmup = Receiver::kChannelTaps + Receiver::kPostTaps;
constexpr std::uint64_t kDelay = (Receiver::kChannelTaps - 1) / 2 + (Receiver::kPostTaps - 1) / 2;
constexpr float kAcquireQuality = 0.85F;
constexpr float kTakeoverQuality = 0.90F;
constexpr float kTrackQuality = 0.70F;
constexpr std::uint64_t kPeakWait = 5;
constexpr int kTrackWindow = 4;
constexpr std::uint8_t kMaxMissedSyncs = 2;
constexpr float kMinLevelHz = 400.0F; // a sync fits about 0.72 of the nominal deviation
constexpr float kMaxLevelHz = 2000.0F;
constexpr float kMaxOffsetHz = 3000.0F;
constexpr unsigned kEndPreambleBits = 32;
constexpr unsigned kEndBits = kEndPreambleBits + 15;
constexpr unsigned kEndErrorsAllowed = 4;

double bessel_i0(double x) noexcept {
    double sum = 1.0, term = 1.0;
    for (unsigned n = 1; n <= 24; ++n) {
        term *= (x * x) / (4.0 * n * n);
        sum += term;
    }
    return sum;
}

template <std::size_t N>
void low_pass(std::array<float, N>& taps, double cutoff_hz, double beta) noexcept {
    constexpr double middle = (N - 1) / 2.0;
    double sum = 0.0;
    for (std::size_t k = 0; k < N; ++k) {
        const double m = static_cast<double>(k) - middle;
        const double f = cutoff_hz / kChannelRateHz;
        const double ideal = m == 0.0 ? 2.0 * f : std::sin(2.0 * kPi * f * m) / (kPi * m);
        const double z = m / middle;
        taps[k] = static_cast<float>(ideal * bessel_i0(beta * std::sqrt(std::max(0.0, 1.0 - z * z))) / bessel_i0(beta));
        sum += taps[k];
    }
    for (float& t : taps) t = static_cast<float>(t / sum);
}

// Vertex of the parabola through three equally spaced correlation values.
float peak_offset(float before, float peak, float after) noexcept {
    const float curve = before - 2.0F * peak + after;
    if (before < 0.0F || after < 0.0F || curve > -1.0e-6F) return 0.0F;
    return std::clamp(0.5F * (before - after) / curve, -0.5F, 0.5F);
}
} // namespace

Receiver::Receiver() noexcept {
    low_pass(channel_taps_, kChannelCutoffHz, 6.0);
    low_pass(post_taps_, kPostCutoffHz, 4.0);
    reset();
}

void Receiver::reset() noexcept {
    hist_re_.fill(0.0F);
    hist_im_.fill(0.0F);
    hist_hz_.fill(0.0F);
    history_.fill(0.0F);
    channel_pos_ = post_pos_ = 0;
    processed_ = 0;
    previous_ = {};
    mode_ = Mode::search;
    candidate_ = {};
    last_quality_[0] = last_quality_[1] = 0.0F;
    clock_ = 0;
    due_ = 0.0F;
    offset_hz_ = 0.0F;
    level_hz_ = 1200.0F;
    inverted_ = false;
    previous_symbol_ = 0.0F;
    symbol_sample_ = 0;
    header_bits_.fill(0);
    frame_.fill(0);
    count_ = 0;
    sequence_ = weak_ = missed_ = 0;
    confirmed_ = late_ = false;
    stats_ = {};
}

// One IQ sample in, one filtered frequency sample (Hz) out.
float Receiver::filter(const IQSample& sample) noexcept {
    hist_re_[channel_pos_] = hist_re_[channel_pos_ + kChannelTaps] = sample.re;
    hist_im_[channel_pos_] = hist_im_[channel_pos_ + kChannelTaps] = sample.im;
    channel_pos_ = channel_pos_ + 1 == kChannelTaps ? 0 : channel_pos_ + 1;
    const float* re = hist_re_.data() + channel_pos_;
    const float* im = hist_im_.data() + channel_pos_;
    IQSample now{};
    for (std::size_t k = 0; k < kChannelTaps; ++k) {
        now.re += channel_taps_[k] * re[k];
        now.im += channel_taps_[k] * im[k];
    }
    float dot = now.re * previous_.re + now.im * previous_.im;
    float cross = now.im * previous_.re - now.re * previous_.im;
    if (std::abs(dot) + std::abs(cross) < 1.0e-30F) { // products of very small samples vanish: use unit-sized copies
        const float a = std::max(std::abs(now.re), std::abs(now.im));
        const float b = std::max(std::abs(previous_.re), std::abs(previous_.im));
        if (a > 0.0F && b > 0.0F) {
            const float re = now.re / a, im = now.im / a, was_re = previous_.re / b, was_im = previous_.im / b;
            dot = re * was_re + im * was_im;
            cross = im * was_re - re * was_im;
        }
    }
    previous_ = now;
    float hz = std::atan2(cross, dot) * kHzPerRadian;
    if (!std::isfinite(hz)) hz = 0.0F; // products of near-FLT_MAX input
    hist_hz_[post_pos_] = hist_hz_[post_pos_ + kPostTaps] = hz;
    post_pos_ = post_pos_ + 1 == kPostTaps ? 0 : post_pos_ + 1;
    const float* history = hist_hz_.data() + post_pos_;
    float out = 0.0F;
    for (std::size_t k = 0; k < kPostTaps; ++k) out += post_taps_[k] * history[k];
    return out;
}

// Least-squares fit of y = offset + level * (+1/-1) over a known bit pattern whose
// last bit is centred on sample `end`. reference bit 0 of the integer is the last bit.
Receiver::Fit Receiver::fit(std::uint64_t end, std::uint64_t reference, unsigned bits) const noexcept {
    float sum_y = 0.0F, sum_yy = 0.0F, sum_sy = 0.0F;
    int sum_s = 0;
    for (unsigned i = 0; i < bits; ++i) {
        const float y = at(end - i * kSps);
        const bool one = ((reference >> i) & 1U) != 0;
        sum_y += y;
        sum_yy += y * y;
        sum_sy += one ? y : -y;
        sum_s += one ? 1 : -1;
    }
    const float n = static_cast<float>(bits);
    const float mean_s = static_cast<float>(sum_s) / n;
    const float variance_s = n * (1.0F - mean_s * mean_s);
    const float variance_y = sum_yy - sum_y * sum_y / n;
    const float covariance = sum_sy - mean_s * sum_y;
    Fit result{};
    if (variance_y <= 0.0F) return result;
    const float level = covariance / variance_s;
    const float offset = sum_y / n - level * mean_s;
    if (std::abs(level) < kMinLevelHz || std::abs(level) > kMaxLevelHz || std::abs(offset) > kMaxOffsetHz) return result;
    result.quality = covariance * covariance / (variance_s * variance_y);
    result.level = level;
    result.offset = offset;
    result.inverted = level < 0.0F;
    return result;
}

// Look for a sync ending at the newest sample and wait for the correlation peak.
// While locked only a very good header sync can take over.
void Receiver::search(Sink sink, void* user) noexcept {
    (void)sink;
    (void)user;
    if (processed_ <= kWarmup + kHeaderRefBits * kSps + 1) return;
    const std::uint64_t end = processed_ - 1;
    const Fit header = fit(end, kHeaderRef, kHeaderRefBits);
    const Fit data = mode_ == Mode::search ? fit(end, kDataSync24, kDataRefBits) : Fit{};
    const float threshold = mode_ == Mode::search ? kAcquireQuality : kTakeoverQuality;
    const bool use_header = header.quality >= data.quality;
    const Fit& best = use_header ? header : data;
    if (best.quality >= threshold && (!candidate_.active || best.quality > candidate_.fit.quality)) {
        candidate_.active = true;
        candidate_.header = use_header;
        candidate_.end = end;
        candidate_.fit = best;
        candidate_.before = last_quality_[use_header ? 0 : 1];
        candidate_.after = -1.0F;
    } else if (candidate_.active && end == candidate_.end + 1) {
        candidate_.after = candidate_.header ? header.quality : data.quality;
    }
    last_quality_[0] = header.quality;
    last_quality_[1] = data.quality;
    if (candidate_.active && end >= candidate_.end + kPeakWait) {
        candidate_.active = false;
        lock(candidate_);
    }
}

void Receiver::lock(const Candidate& candidate) noexcept {
    const float fraction = peak_offset(candidate.before, candidate.fit.quality, candidate.after);
    offset_hz_ = candidate.fit.offset;
    level_hz_ = candidate.fit.level;
    inverted_ = candidate.fit.inverted;
    // The next bit centre is one bit after the sync's last bit.
    clock_ = candidate.end;
    due_ = static_cast<float>(kSps) + fraction;
    previous_symbol_ = (at(candidate.end) - offset_hz_) / level_hz_;
    count_ = 0;
    weak_ = 0;
    missed_ = 0;
    if (candidate.header) {
        mode_ = Mode::header;
        confirmed_ = true;
        late_ = false;
    } else {
        // The rest of this sync's frame has gone; the next frame is number 1.
        mode_ = Mode::voice;
        sequence_ = 1;
        confirmed_ = false;
        late_ = true;
    }
    stats_.inverted = inverted_;
    stats_.carrier_offset_hz = offset_hz_;
    stats_.deviation_hz = std::abs(level_hz_);
}

void Receiver::symbol(float hz, Sink sink, void* user) noexcept {
    const float soft = (hz - offset_hz_) / level_hz_;
    const std::uint8_t bit = soft > 0.0F ? 1 : 0;
    const float error = hz - offset_hz_ - (bit ? level_hz_ : -level_hz_);
    if (missed_ == 0 && std::abs(error) < 0.8F * std::abs(level_hz_)) {
        offset_hz_ = std::clamp(offset_hz_ + 0.004F * error, -kMaxOffsetHz, kMaxOffsetHz);
    }
    if (mode_ == Mode::header) header_bit(bit, sink, user);
    else voice_bit(bit, soft, sink, user);
}

void Receiver::header_bit(std::uint8_t bit, Sink sink, void* user) noexcept {
    header_bits_[count_++] = bit;
    if (count_ != kEncodedHeaderBits) return;
    count_ = 0;
    Event event{};
    if (!decode_header(header_bits_.data(), event.header)) {
        ++stats_.header_failures;
        mode_ = Mode::search;
        return;
    }
    ++stats_.headers;
    mode_ = Mode::voice;
    sequence_ = 0;
    weak_ = 0;
    event.kind = EventKind::header;
    emit(event, sink, user);
}

// At the end of a data sync frame: re-measure timing, offset and deviation.
void Receiver::check_sync() noexcept {
    std::array<Fit, 2 * kTrackWindow + 1> fits{};
    int best = 0;
    // The newest bit centre is symbol_sample_; history reaches a few samples past it.
    const std::uint64_t newest = processed_ - 1;
    for (int i = 0; i <= 2 * kTrackWindow; ++i) {
        const std::uint64_t end = symbol_sample_ + static_cast<std::uint64_t>(static_cast<std::int64_t>(i - kTrackWindow));
        if (end <= newest) fits[i] = fit(end, kDataSync24, kDataRefBits);
        if (fits[i].quality > fits[best].quality) best = i;
    }
    const Fit& found = fits[best];
    if (found.quality < kTrackQuality || found.inverted != inverted_) {
        ++stats_.syncs_missed;
        ++missed_;
        return;
    }
    ++stats_.syncs_matched;
    missed_ = 0;
    if (best > 0 && best < 2 * kTrackWindow) {
        const float error = static_cast<float>(best - kTrackWindow) +
                            peak_offset(fits[best - 1].quality, found.quality, fits[best + 1].quality);
        due_ += 0.5F * error;
    }
    offset_hz_ += 0.5F * (found.offset - offset_hz_);
    level_hz_ += 0.5F * (found.level - level_hz_);
    stats_.carrier_offset_hz = offset_hz_;
    stats_.deviation_hz = std::abs(level_hz_);
}

void Receiver::voice_bit(std::uint8_t bit, float soft, Sink sink, void* user) noexcept {
    frame_[count_] = bit;
    if (count_ < kVoiceBitCount && std::abs(std::abs(soft) - 1.0F) > 0.6F) ++weak_;
    ++count_;
    // End pattern: 32 bits of 1010... then 000100110101111, in place of a frame.
    if (count_ == kEndBits) {
        unsigned errors = 0;
        for (unsigned i = 0; i < kEndPreambleBits; ++i) errors += frame_[i] != ((i & 1U) ? 0U : 1U);
        for (unsigned i = 0; i < 15; ++i)
            errors += frame_[kEndPreambleBits + i] != ((kEndSync15 >> (14 - i)) & 1U);
        if (errors <= kEndErrorsAllowed) {
            mode_ = Mode::search;
            if (confirmed_) {
                ++stats_.ends;
                Event event{};
                event.kind = EventKind::end;
                emit(event, sink, user);
            }
            return;
        }
    }
    if (count_ != kVoiceFrameBits) return;
    count_ = 0;
    if (sequence_ == 0) {
        std::uint32_t data = 0;
        for (std::size_t i = kVoiceBitCount; i < kVoiceFrameBits; ++i) data = (data << 1) | frame_[i];
        unsigned errors = 0;
        for (std::uint32_t x = data ^ kDataSync24; x != 0; x &= x - 1) ++errors;
        check_sync();
        // A sync with few wrong bits counts even if the waveform fit is poor.
        if (missed_ != 0 && errors <= 2) {
            missed_ = 0;
            --stats_.syncs_missed;
            ++stats_.syncs_matched;
        }
        if (!confirmed_) {
            if (missed_ != 0) { // the single data sync we started from was a coincidence
                mode_ = Mode::search;
                return;
            }
            confirmed_ = true;
            ++stats_.late_entries;
        } else if (missed_ >= kMaxMissedSyncs) {
            mode_ = Mode::search;
            ++stats_.losses;
            Event event{};
            event.kind = EventKind::lost;
            emit(event, sink, user);
            return;
        }
    }
    if (confirmed_) {
        Event event{};
        event.kind = EventKind::voice;
        std::copy_n(frame_.begin(), kVoiceBitCount, event.voice.begin());
        std::copy_n(frame_.begin() + kVoiceBitCount, kDataBitCount, event.data.begin());
        event.sequence = sequence_;
        event.weak_bits = weak_;
        event.late_entry = late_;
        ++stats_.voice_frames;
        emit(event, sink, user);
    }
    weak_ = 0;
    sequence_ = static_cast<std::uint8_t>((sequence_ + 1U) % kFramesPerSync);
}

void Receiver::emit(Event& event, Sink sink, void* user) const noexcept {
    event.sample_index = symbol_sample_ > kDelay ? symbol_sample_ - kDelay : 0;
    if (sink) sink(event, user);
}

bool Receiver::feed(const IQSample* iq, std::size_t count, Sink sink, void* user) noexcept {
    if (!iq) return count == 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(iq[i].re) || !std::isfinite(iq[i].im)) return false;
        history_[processed_ % kHistory] = filter(iq[i]);
        ++processed_;
        ++stats_.samples;
        while (mode_ != Mode::search) {
            // Wait until a few samples past the bit centre exist, for the sync fit.
            const float whole = std::floor(due_);
            const std::uint64_t base = clock_ + static_cast<std::uint64_t>(static_cast<std::int32_t>(whole));
            if (base + kTrackWindow + 1 >= processed_) break;
            const float part = due_ - whole;
            const float here = at(base) + part * (at(base + 1) - at(base));
            const float middle = at(base - kSps / 2) + part * (at(base - kSps / 2 + 1) - at(base - kSps / 2));
            // Gardner: the sample half way between two different bits should sit on the offset.
            const float soft = (here - offset_hz_) / level_hz_;
            const float halfway = (middle - offset_hz_) / level_hz_;
            const float timing = std::clamp((soft - previous_symbol_) * halfway, -1.0F, 1.0F);
            previous_symbol_ = soft;
            symbol_sample_ = base + (part >= 0.5F ? 1U : 0U);
            clock_ = base;
            due_ = part + static_cast<float>(kSps) - 0.03F * timing;
            symbol(here, sink, user);
        }
        search(sink, user);
    }
    return true;
}

} // namespace orcsdr::digital_voice_rx::dstar
