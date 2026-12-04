// OrcSDR independent, receive-only YSF C4FM front end.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// channel low pass -> phase discriminator -> root raised cosine (roll-off 0.2)
// -> 20-symbol frame sync fit (offset, deviation, polarity, timing) -> slicer.
// The sync recurs every 100 ms and is the reference for offset, level and the
// symbol clock; slow decision-directed loops follow offset and level between.
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include <algorithm>
#include <cmath>

namespace orcsdr::digital_voice_rx::ysf {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr float kHzPerRadian = static_cast<float>(kChannelRateHz / (2.0 * kPi));
constexpr double kChannelCutoffHz = 7500.0;
constexpr double kRolloff = 0.2;
constexpr std::size_t kSyncSymbols = 20;
constexpr std::uint16_t kFrameSymbols = kFrameBits / 2;
constexpr float kNominalPeriod = static_cast<float>(kChannelRateHz / kSymbolRate);
constexpr float kSyncSpan = (kSyncSymbols - 1) * kNominalPeriod;
// Samples before the filtered history holds only measured signal.
constexpr std::uint64_t kWarmup = Frontend::kChannelTaps + Frontend::kPulseTaps;
// Channel and pulse filter group delay plus half a sample of discriminator.
constexpr std::uint64_t kDelay = (Frontend::kChannelTaps - 1) / 2 + (Frontend::kPulseTaps - 1) / 2;
constexpr float kAcquireQuality = 0.80F;
constexpr float kTakeoverQuality = 0.90F;
constexpr float kTrackQuality = 0.65F;
constexpr std::uint64_t kPeakWait = 5;
constexpr int kTrackWindow = 6;
constexpr std::uint8_t kMaxMissedSyncs = 4;
constexpr float kMinLevelHz = 550.0F;
constexpr float kMaxLevelHz = 1400.0F;
constexpr float kMaxOffsetHz = 4500.0F;

constexpr float dibit_symbol(unsigned dibit) noexcept {
    return dibit == 0 ? 1.0F : dibit == 1 ? 3.0F : dibit == 2 ? -1.0F : -3.0F;
}
struct SyncReference {
    std::array<float, kSyncSymbols> centred{};
    float mean = 0.0F;
    float energy = 0.0F;
};
constexpr SyncReference make_sync_reference() noexcept {
    SyncReference r{};
    for (std::size_t i = 0; i < kSyncSymbols; ++i) {
        r.centred[i] = dibit_symbol(static_cast<unsigned>((kFrameSync40 >> (38 - 2 * i)) & 3U));
        r.mean += r.centred[i] / static_cast<float>(kSyncSymbols);
    }
    for (std::size_t i = 0; i < kSyncSymbols; ++i) {
        r.centred[i] -= r.mean;
        r.energy += r.centred[i] * r.centred[i];
    }
    return r;
}
constexpr SyncReference kSync = make_sync_reference();

double bessel_i0(double x) noexcept {
    double sum = 1.0, term = 1.0;
    for (unsigned n = 1; n <= 24; ++n) {
        term *= (x * x) / (4.0 * n * n);
        sum += term;
    }
    return sum;
}
double root_raised_cosine(double t) noexcept {
    constexpr double a = kRolloff;
    if (std::abs(t) < 1e-9) return 1.0 + a * (4.0 / kPi - 1.0);
    if (std::abs(std::abs(t) - 1.0 / (4.0 * a)) < 1e-9)
        return a / std::sqrt(2.0) * ((1.0 + 2.0 / kPi) * std::sin(kPi / (4.0 * a)) +
                                     (1.0 - 2.0 / kPi) * std::cos(kPi / (4.0 * a)));
    return (std::sin(kPi * t * (1.0 - a)) + 4.0 * a * t * std::cos(kPi * t * (1.0 + a))) /
           (kPi * t * (1.0 - 16.0 * a * a * t * t));
}
// base + a small signed whole number of samples. The conversion goes through 32
// bits because float <-> 64-bit integer is a library call on the ESP32-P4.
std::uint64_t moved(std::uint64_t base, float whole) noexcept {
    return base + static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(whole)));
}
template <std::size_t N>
void normalize(std::array<float, N>& taps) noexcept {
    double sum = 0.0;
    for (float t : taps) sum += t;
    for (float& t : taps) t = static_cast<float>(t / sum);
}
// Vertex of the parabola through three equally spaced correlation values.
float peak_offset(float before, float peak, float after) noexcept {
    const float curve = before - 2.0F * peak + after;
    if (before < 0.0F || after < 0.0F || curve > -1.0e-6F) return 0.0F;
    return std::clamp(0.5F * (before - after) / curve, -0.5F, 0.5F);
}
} // namespace

Frontend::Frontend() noexcept {
    constexpr double beta = 6.0;
    constexpr double middle = (kChannelTaps - 1) / 2.0;
    for (std::size_t k = 0; k < kChannelTaps; ++k) {
        const double m = static_cast<double>(k) - middle;
        const double f = kChannelCutoffHz / kChannelRateHz;
        const double ideal = m == 0.0 ? 2.0 * f : std::sin(2.0 * kPi * f * m) / (kPi * m);
        const double z = m / middle;
        channel_taps_[k] = static_cast<float>(ideal * bessel_i0(beta * std::sqrt(std::max(0.0, 1.0 - z * z))) /
                                              bessel_i0(beta));
    }
    normalize(channel_taps_);
    for (std::size_t k = 0; k < kPulseTaps; ++k)
        pulse_taps_[k] = static_cast<float>(root_raised_cosine(
            (static_cast<double>(k) - (kPulseTaps - 1) / 2.0) / kNominalPeriod));
    normalize(pulse_taps_);
    reset();
}

void Frontend::reset() noexcept {
    hist_re_.fill(0.0F);
    hist_im_.fill(0.0F);
    hist_hz_.fill(0.0F);
    filtered_.fill(0.0F);
    channel_pos_ = pulse_pos_ = 0;
    processed_ = 0;
    previous_ = {};
    candidate_ = false;
    candidate_end_ = 0;
    candidate_fit_ = {};
    quality_before_ = quality_after_ = last_quality_ = 0.0F;
    next_base_ = 0;
    next_offset_ = 0.0F;
    period_ = kNominalPeriod;
    offset_hz_ = 0.0F;
    level_hz_ = 900.0F;
    frame_symbol_ = 0;
    missed_ = 0;
    frame_checked_ = frame_matched_ = announce_ = false;
    stats_ = {};
}

// One IQ sample in, one matched-filtered frequency sample (Hz) out.
float Frontend::filter(const IQSample& sample) noexcept {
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
    hist_hz_[pulse_pos_] = hist_hz_[pulse_pos_ + kPulseTaps] = hz;
    pulse_pos_ = pulse_pos_ + 1 == kPulseTaps ? 0 : pulse_pos_ + 1;
    const float* history = hist_hz_.data() + pulse_pos_;
    float out = 0.0F;
    for (std::size_t k = 0; k < kPulseTaps; ++k) out += pulse_taps_[k] * history[k];
    return out;
}

float Frontend::at(std::uint64_t index) const noexcept {
    return filtered_[static_cast<std::size_t>(index) & (kHistory - 1)];
}

float Frontend::between(std::uint64_t base, float offset) const noexcept {
    const float whole = std::floor(offset);
    const float part = offset - whole;
    const auto i = moved(base, whole);
    const float a = at(i);
    return a + part * (at(i + 1) - a);
}

// Least-squares fit of y = offset + level * symbol over the 20 sync symbols.
Frontend::Fit Frontend::fit_sync(std::uint64_t base, float offset, float period) const noexcept {
    std::array<float, kSyncSymbols> y{};
    float mean = 0.0F;
    for (std::size_t i = 0; i < kSyncSymbols; ++i) {
        y[i] = between(base, offset + static_cast<float>(i) * period);
        mean += y[i];
    }
    mean /= static_cast<float>(kSyncSymbols);
    float covariance = 0.0F, variance = 0.0F;
    for (std::size_t i = 0; i < kSyncSymbols; ++i) {
        const float d = y[i] - mean;
        covariance += kSync.centred[i] * d;
        variance += d * d;
    }
    Fit fit{};
    const float level = covariance / kSync.energy;
    const float centre = mean - level * kSync.mean;
    if (variance <= 0.0F || std::abs(level) < kMinLevelHz || std::abs(level) > kMaxLevelHz ||
        std::abs(centre) > kMaxOffsetHz)
        return fit;
    fit.quality = covariance * covariance / (kSync.energy * variance);
    fit.level_hz = level;
    fit.offset_hz = centre;
    return fit;
}

// Look for a sync ending at the newest sample, wait for the correlation peak,
// then lock to it. While coasting, a clearly better sync elsewhere takes over.
void Frontend::search(SymbolSink sink, void* user) noexcept {
    constexpr auto span = static_cast<std::uint64_t>(kSyncSpan);
    if (processed_ <= kWarmup + span + 1) return;
    const std::uint64_t end = processed_ - 1;
    const Fit fit = fit_sync(end - span, 0.0F, kNominalPeriod);
    const float previous_quality = last_quality_;
    last_quality_ = fit.quality;
    if (fit.quality >= kAcquireQuality && (!candidate_ || fit.quality > candidate_fit_.quality)) {
        candidate_ = true;
        candidate_end_ = end;
        candidate_fit_ = fit;
        quality_before_ = previous_quality;
        quality_after_ = -1.0F;
        return;
    }
    if (!candidate_) return;
    if (end == candidate_end_ + 1) quality_after_ = fit.quality;
    if (end < candidate_end_ + kPeakWait) return;
    candidate_ = false;
    const std::uint64_t base = candidate_end_ - span;
    if (stats_.locked) {
        if (candidate_fit_.quality < kTakeoverQuality) return;
        // A peak on the present frame grid is left to track_sync().
        // The lock is at most a few frames old, so the distance fits 32 bits.
        const auto distance = static_cast<std::int32_t>(static_cast<std::int64_t>(base - next_base_));
        const float from_start = static_cast<float>(distance) - next_offset_ +
                                 static_cast<float>(frame_symbol_) * period_;
        if (std::abs(std::remainder(from_start, period_ * kFrameSymbols)) <= 2.0F * kNominalPeriod) return;
        ++stats_.losses;
    }
    const float fraction = peak_offset(quality_before_, candidate_fit_.quality, quality_after_);
    next_base_ = fraction < 0.0F ? base - 1 : base;
    next_offset_ = fraction < 0.0F ? fraction + 1.0F : fraction;
    period_ = kNominalPeriod;
    offset_hz_ = candidate_fit_.offset_hz;
    level_hz_ = candidate_fit_.level_hz;
    frame_symbol_ = 0;
    missed_ = 0;
    frame_checked_ = frame_matched_ = true;
    announce_ = true;
    ++stats_.acquisitions;
    stats_.locked = true;
    stats_.inverted = level_hz_ < 0.0F;
    stats_.sync_quality = candidate_fit_.quality;
    run(sink, user);
}

void Frontend::drop_lock() noexcept {
    stats_.locked = false;
    candidate_ = false;
    ++stats_.losses;
}

// At each expected frame start: re-measure timing, offset and deviation.
bool Frontend::track_sync() noexcept {
    std::array<Fit, 2 * kTrackWindow + 1> fits{};
    int best = 0;
    for (int i = 0; i <= 2 * kTrackWindow; ++i) {
        fits[i] = fit_sync(next_base_, next_offset_ + static_cast<float>(i - kTrackWindow), period_);
        if (fits[i].quality > fits[best].quality) best = i;
    }
    const Fit& fit = fits[best];
    frame_checked_ = true;
    frame_matched_ = fit.quality >= kTrackQuality && (fit.level_hz < 0.0F) == (level_hz_ < 0.0F) &&
                     best > 0 && best < 2 * kTrackWindow;
    if (!frame_matched_) {
        ++stats_.syncs_missed;
        if (++missed_ >= kMaxMissedSyncs) {
            drop_lock();
            return false;
        }
        return true;
    }
    const float error = static_cast<float>(best - kTrackWindow) +
                        peak_offset(fits[best - 1].quality, fit.quality, fits[best + 1].quality);
    const float elapsed = static_cast<float>((missed_ + 1) * kFrameSymbols);
    period_ = std::clamp(period_ + 0.35F * error / elapsed, 0.999F * kNominalPeriod, 1.001F * kNominalPeriod);
    next_offset_ += 0.75F * error;
    const float whole = std::floor(next_offset_);
    next_base_ = moved(next_base_, whole);
    next_offset_ -= whole;
    offset_hz_ += 0.5F * (fit.offset_hz - offset_hz_);
    level_hz_ += 0.5F * (fit.level_hz - level_hz_);
    missed_ = 0;
    stats_.sync_quality = fit.quality;
    ++stats_.syncs_tracked;
    return true;
}

void Frontend::emit(SymbolSink sink, void* user) noexcept {
    const float observed = between(next_base_, next_offset_);
    const float scaled = (observed - offset_hz_) / level_hz_;
    const std::uint8_t dibit = scaled >= 2.0F ? 1 : scaled >= 0.0F ? 0 : scaled >= -2.0F ? 2 : 3;
    const float symbol = dibit_symbol(dibit);
    const float error = observed - (offset_hz_ + level_hz_ * symbol);
    // Frozen while coasting so noise cannot walk the references away.
    if (missed_ == 0 && std::abs(error) < 0.8F * std::abs(level_hz_)) {
        offset_hz_ = std::clamp(offset_hz_ + 0.005F * error, -kMaxOffsetHz, kMaxOffsetHz);
        if (dibit == 1 || dibit == 3) {
            const float magnitude = std::clamp(std::abs(level_hz_ + 0.002F * error / symbol), kMinLevelHz, kMaxLevelHz);
            level_hz_ = std::copysign(magnitude, level_hz_);
        }
    }
    FrontendSymbol out{};
    const std::uint64_t centre = next_base_ + (next_offset_ >= 0.5F ? 1 : 0);
    out.sample_index = centre > kDelay ? centre - kDelay : 0;
    out.error_hz = error;
    out.level = scaled;
    out.frame_symbol = frame_symbol_;
    out.dibit = dibit;
    out.acquired = announce_;
    out.sync_matched = frame_matched_;
    announce_ = false;
    next_offset_ += period_;
    const float whole = std::floor(next_offset_);
    next_base_ = moved(next_base_, whole);
    next_offset_ -= whole;
    if (++frame_symbol_ == kFrameSymbols) {
        frame_symbol_ = 0;
        frame_checked_ = false;
    }
    ++stats_.symbols;
    stats_.carrier_offset_hz = offset_hz_;
    stats_.outer_deviation_hz = 3.0F * std::abs(level_hz_);
    stats_.symbol_period_samples = period_;
    if (sink) sink(out, user);
}

// Emit every symbol the history can now supply.
void Frontend::run(SymbolSink sink, void* user) noexcept {
    while (stats_.locked) {
        const bool check = frame_symbol_ == 0 && !frame_checked_;
        const float reach = check ? static_cast<float>(kSyncSymbols - 1) * period_ + kTrackWindow + 1 : 0.0F;
        const auto needed = moved(next_base_, next_offset_ + reach) + 1;
        if (needed >= processed_) return;
        if (check) {
            if (!track_sync()) return;
        } else {
            emit(sink, user);
        }
    }
}

bool Frontend::feed(const IQSample* iq, std::size_t count, SymbolSink sink, void* user) noexcept {
    if (!iq) return count == 0;
    for (std::size_t i = 0; i < count; ++i)
        if (!std::isfinite(iq[i].re) || !std::isfinite(iq[i].im)) return false;
    for (std::size_t i = 0; i < count; ++i) {
        filtered_[static_cast<std::size_t>(processed_) & (kHistory - 1)] = filter(iq[i]);
        ++processed_;
        ++stats_.samples;
        if (stats_.locked) run(sink, user);
        if (!stats_.locked || missed_ != 0) {
            search(sink, user);
        } else {
            candidate_ = false; // a peak half seen while coasting is stale now
            last_quality_ = -1.0F;
        }
    }
    return true;
}

void FrameDecoder::reset() noexcept { *this = FrameDecoder{}; }

bool FrameDecoder::push(const FrontendSymbol& symbol, FramedFich& out) noexcept {
    constexpr std::uint16_t first = kSyncSymbols, end = kSyncSymbols + kFichBits / 2;
    if (symbol.acquired || symbol.frame_symbol == 0) {
        collecting_ = symbol.frame_symbol == 0;
        expected_ = 0;
        start_sample_ = symbol.sample_index;
    }
    if (!collecting_) return false;
    if (symbol.frame_symbol != expected_ || symbol.dibit > 3) { // a gap: not one frame
        collecting_ = false;
        return false;
    }
    if (expected_ >= first) {
        const std::size_t at = 2U * (expected_ - first);
        bits_[at] = static_cast<std::uint8_t>(symbol.dibit >> 1U);
        bits_[at + 1] = static_cast<std::uint8_t>(symbol.dibit & 1U);
    }
    if (++expected_ != end) return false;
    collecting_ = false;
    if (!decode_fich(bits_.data(), out.fich)) return false;
    out.sample_index = start_sample_;
    out.sync_matched = symbol.sync_matched;
    return true;
}

} // namespace orcsdr::digital_voice_rx::ysf
