// SPDX-License-Identifier: AGPL-3.0-or-later
#include "voice_gate.hpp"
#include <algorithm>

namespace orcsdr::nxdn::voice {
namespace {
unsigned value(const uint8_t* bits, unsigned count) noexcept {
    unsigned result = 0;
    for (unsigned i = 0; i < count; ++i) result = (result << 1U) | bits[i];
    return result;
}
bool same(const Call& a, const Call& b) noexcept {
    return a.source == b.source && a.destination == b.destination &&
           a.type == b.type && a.option == b.option && a.cipher == b.cipher &&
           a.key == b.key && a.privacy == b.privacy;
}
// Layout corroborated by TS 1-A v2.0 public text (VCALL and tables 6.5-9/10/25/26).
// Restricted to known half-duplex EHR modes and recognized call types.
// Nonzero CC options are not supported by this narrow lab gate. A
// nonzero key remains muted even when the cipher field says non-ciphered.
Call parse(const uint8_t* bytes, bool rate96) noexcept {
    Call c{};
    if (bytes[0] != 1) return c;
    c.source = static_cast<uint16_t>((bytes[3] << 8U) | bytes[4]);
    c.destination = static_cast<uint16_t>((bytes[5] << 8U) | bytes[6]);
    c.type = bytes[2] >> 5U;
    c.option = bytes[2] & 31U;
    c.cipher = bytes[7] >> 6U;
    c.key = bytes[7] & 63U;
    if (c.cipher || c.key) c.privacy = Privacy::protected_voice;
    else if (bytes[1] != 0 || c.option != (rate96 ? 2 : 0) || !c.source ||
             (c.type != 0 && c.type != 1 && c.type != 4))
        c.privacy = Privacy::unsupported;
    else c.privacy = Privacy::clear;
    return c;
}
} // namespace

Frame from_observation(const FrameObservation& observation, uint32_t epoch) noexcept {
    Frame f{};
    f.start = observation.frame_start_dibit;
    f.epoch = epoch;
    f.rate96 = observation.mode == Mode::nxdn96;
    f.lich_valid = observation.fsw_symbol_errors == 0 &&
                   (observation.mode == Mode::nxdn48 || observation.mode == Mode::nxdn96);
    f.sacch_valid = observation.sacch_crc_valid;
    f.rfct = observation.rf_channel;
    f.function = observation.functional_channel;
    f.steal = observation.steal_option;
    f.direction = observation.direction;
    f.ran = observation.ran;
    f.structure = observation.structure;
    f.fragment = observation.sacch_fragment_bits;
    for (std::size_t i = 0; i < observation.information_dibits.size(); ++i) {
        const auto d = observation.information_dibits[i];
        if (d > 3) f.lich_valid = false;
        f.body[2*i] = d >> 1U;
        f.body[2*i+1] = d & 1U;
    }
    return f;
}
void Gate::clear_call() noexcept {
    call_ = {};
    control_ = {};
    parts_ = held_n_ = 0;
    prev_voice96_ = false;
}
void Gate::invalidate() noexcept {
    // Speech is only ever released for an open clear call, so only breaking one off revokes released speech.
    if (call_.privacy == Privacy::clear) ++fence_epoch_;
    clear_call();
    ++call_epoch_;
    ++stats_.resets;
}
// TX_REL (message type 8) from the same unit to the same destination in the same call type. Everything else, including
// a release naming anybody else or carrying unexpected bits, is treated like any other unknown message.
bool Gate::releases_call(const Payload& m) const noexcept {
    return call_.privacy == Privacy::clear && m[0] == 8 && m[1] == 0 && (m[2] >> 5U) == call_.type &&
           static_cast<uint16_t>((m[3] << 8U) | m[4]) == call_.source &&
           static_cast<uint16_t>((m[5] << 8U) | m[6]) == call_.destination && !m[7] && !m[8] && !m[9];
}
// Normal end: unreleased words are dropped, released ones may finish playing. The next transmission starts a new
// stream, so its discontinuity does not revoke them.
void Gate::end_call(Output& out) noexcept {
    clear_call();
    have_ = false;
    ++stats_.ends;
    out.ended = true;
}
void Gate::reset() noexcept {
    invalidate();
    have_ = false;
}

void Gate::refuse(const Call& next) noexcept {
    // Protected or unsupported voice discards released speech at once, even after a normal end.
    if (next.privacy == Privacy::protected_voice || next.privacy == Privacy::unsupported) ++fence_epoch_;
    invalidate();
    call_ = next;
}

Output Gate::consume(const Frame& f) noexcept {
    Output out{};
    auto finish = [&]() {
        out.call = call_;
        out.call_epoch = call_epoch_;
        out.fence_epoch = fence_epoch_;
        stats_.accepted += out.count;
        return out;
    };
    if (!f.lich_valid || !f.sacch_valid || (f.rfct != 1 && f.rfct != 2) ||
        (f.function != 0 && f.function != 2) || f.direction > 1 ||
        f.steal > 3 || f.ran > 63 || f.structure > 3) {
        reset();
        return finish();
    }
    for (auto bit : f.body) if (bit > 1) { reset(); return finish(); }
    for (auto bit : f.fragment) if (bit > 1) { reset(); return finish(); }

    if (!have_ || f.epoch != epoch_ || f.rate96 != rate96_ ||
        f.rfct != rfct_ || f.ran != ran_ || f.direction != direction_ ||
        f.start <= prev_ || f.start - prev_ != kFrameDibits) reset();
    have_ = true;
    epoch_ = f.epoch;
    prev_ = f.start;
    rate96_ = f.rate96;
    rfct_ = f.rfct;
    ran_ = f.ran;
    direction_ = f.direction;

    // Initial narrow scope: never qualify mixed FACCH/VCH stealing.
    if (f.steal == 1 || f.steal == 2) {
        invalidate();
        return finish();
    }
    if (f.steal == 0) {
        Payload first{}, second{};
        uint8_t first_distance = 0, second_distance = 0;
        const bool first_ok = facch(f.body.data(), first, first_distance);
        const bool second_ok = facch(f.body.data()+144, second, second_distance);
        stats_.facch_ok += unsigned(first_ok) + unsigned(second_ok);
        stats_.facch_bad += unsigned(!first_ok) + unsigned(!second_ok);
        if (!first_ok || !second_ok || first != second) {
            invalidate();
            return finish();
        }
        if (releases_call(first)) {
            end_call(out);
            return finish();
        }
        const auto next = parse(first.data(), f.rate96);
        if (next.privacy != Privacy::clear) {
            refuse(next);
            return finish();
        }
        // NXDN96 EHR: require identical clear VCALL on both sides of the
        // buffered voice RF frame before delivering its four 20 ms words.
        if (f.rate96 && prev_voice96_ && held_n_ == 4 && same(next, call_) && first == control_) {
            out.frames = held_;
            out.count = 4;
            out.first_dibit = held_start_;
        }
        if (!same(next, call_) || first != control_) {
            invalidate();
            call_ = next;
        }
        control_ = first;
        prev_voice96_ = false;
        parts_ = held_n_ = 0;
        return finish();
    }

    if (f.function != 2) { invalidate(); return finish(); }
    std::array<Wire, 4> words{};
    for (unsigned j = 0; j < words.size(); ++j)
        for (unsigned i = 0; i < words[j].size(); ++i)
            words[j][i] = static_cast<uint8_t>(value(f.body.data()+j*72+i*8, 8));

    if (f.rate96) {
        if (prev_voice96_) { invalidate(); return finish(); }
        prev_voice96_ = true;
        if (call_.privacy == Privacy::clear) {
            held_start_ = f.start;
            held_n_ = 4;
            std::copy(words.begin(), words.end(), held_.begin());
            stats_.held += 4;
        }
        return finish();
    }

    // NXDN48: a complete descending SACCH superframe is required for every
    // released batch; do not borrow a clear state across the next batch.
    if (f.structure == 3) {
        if (parts_) invalidate();   // a batch cut short is a broken stream, like any other missing part
        parts_ = held_n_ = 0;
        held_start_ = f.start;
    }
    if (f.structure != 3-parts_ || held_n_ > 12) {
        invalidate();
        return finish();
    }
    for (unsigned i = 0; i < f.fragment.size(); ++i)
        l3_[parts_*18+i] = f.fragment[i];
    ++parts_;
    for (const auto& word : words) held_[held_n_++] = word;
    stats_.held += 4;
    if (parts_ != 4) return finish();

    std::array<uint8_t, 9> message{};
    for (unsigned i = 0; i < message.size(); ++i)
        message[i] = static_cast<uint8_t>(value(l3_.data()+8*i, 8));
    Payload release{};              // the same layer 3 message; the octet SACCH has no room for is zero
    std::copy(message.begin(), message.end(), release.begin());
    if (releases_call(release)) {
        end_call(out);
        return finish();
    }
    const auto next = parse(message.data(), false);
    if (next.privacy != Privacy::clear) {
        refuse(next);
        return finish();
    }
    if (!same(next, call_)) {
        if (call_.privacy == Privacy::clear) ++fence_epoch_;    // replaced without a release
        call_ = next;
        ++call_epoch_;
        ++stats_.late_calls;
    }
    out.frames = held_;
    out.count = held_n_;
    out.first_dibit = held_start_;
    parts_ = held_n_ = 0;
    return finish();
}
} // namespace orcsdr::nxdn::voice
