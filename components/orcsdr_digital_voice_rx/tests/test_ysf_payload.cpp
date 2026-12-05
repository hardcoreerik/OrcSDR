// Host tests: YSF data channel and V/D mode 2 voice, from bits and from IQ.
// SPDX-License-Identifier: AGPL-3.0-or-later
// The transmit side below follows the same specification text as the receiver;
// agreement here is not proof against a radio.
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"
#include "ysf_payload_frames.hpp"
#include <cstring>
#include <string>

using namespace ysf_test;
namespace {
void test_data_channel() {
    std::mt19937 gen(5);
    for (const std::string& text : {std::string("**********N0CALL    "), std::string("ALL       ")}) {
        const auto air = encode_dch(text);
        REQUIRE(air.size() == (text.size() == 20 ? ysf::kLongDchBits : ysf::kShortDchBits));
        std::uint8_t out[20] = {};
        REQUIRE(ysf::decode_dch(soft(air).data(), air.size(), out));
        REQUIRE(std::memcmp(out, text.data(), text.size()) == 0);
        auto hurt = air;
        for (std::size_t i = 3; i < hurt.size(); i += 37) hurt[i] ^= 1;
        REQUIRE(ysf::decode_dch(soft(hurt).data(), hurt.size(), out));
        REQUIRE(std::memcmp(out, text.data(), text.size()) == 0);
        REQUIRE(!ysf::decode_dch(soft(encode_dch(text, true)).data(), air.size(), out));
        REQUIRE(!ysf::decode_dch(soft(air).data(), 199, out));
    }
    unsigned accepted = 0;
    std::uint8_t out[20];
    for (int n = 0; n < 20000; ++n)
        if (ysf::decode_dch(soft(random_bits(gen, 200)).data(), 200, out)) ++accepted;
    REQUIRE(accepted <= 4);
}

void test_voice_block() {
    std::mt19937 gen(9);
    for (int n = 0; n < 50; ++n) {
        const auto params = random_bits(gen, 49);
        const auto air = encode_voice(params);
        ysf::VoiceFrame v;
        ysf::decode_vd2_voice(soft(air).data(), v);
        REQUIRE(std::memcmp(v.bits.data(), params.data(), 49) == 0 && v.disagreements == 0);
        // One copy of every repeated bit wrong: the other two win.
        auto s = soft(air);
        for (int i = 0; i < 27; ++i) {
            const int source = 3 * i + n % 3;
            const int wire = (source % 26) * 4 + source / 26;
            s[wire] = -s[wire];
        }
        ysf::decode_vd2_voice(s.data(), v);
        REQUIRE(std::memcmp(v.bits.data(), params.data(), 49) == 0 && v.disagreements == 27);
        // Two weak wrong copies lose to one strong right one.
        s = soft(air);
        for (int copy = 0; copy < 2; ++copy) {
            const int wire = (copy % 26) * 4 + copy / 26;
            s[wire] = -0.2F * s[wire];
        }
        ysf::decode_vd2_voice(s.data(), v);
        REQUIRE(v.bits[0] == params[0]);
    }
}

void test_from_iq(double snr_db) {
    std::mt19937 gen(21);
    std::vector<Bits> voice_sent;
    std::vector<Bits> frames;
    frames.push_back(long_frame(0, "**********N0CALL    ", "RPTDOWN   RPTUP     "));
    const char* fields[7] = {"**********", "N0CALL    ", "RPTDOWN   ", "RPTUP     ", "          ", "          ", "\x01\x02garbage "};
    for (unsigned n = 0; n < 14; ++n) {
        std::vector<Bits> voice;
        for (int i = 0; i < 5; ++i) voice.push_back(random_bits(gen, 49));
        voice_sent.insert(voice_sent.end(), voice.begin(), voice.end());
        frames.push_back(vd2_frame(n % 7, std::string(fields[n % 7], 10), voice));
    }
    frames.push_back(long_frame(2, "**********N0CALL    ", "RPTDOWN   RPTUP     "));
    Params p;
    p.frame_bits = &frames;
    p.snr_db = snr_db;
    p.cfo_hz = 700.0;
    const auto s = make(p);
    struct Got {
        ysf::PayloadDecoder decoder;
        std::vector<ysf::FramePayload> frames;
        ysf::Callsigns calls;
    } got;
    ysf::Frontend fe;
    REQUIRE(fe.feed(s.iq.data(), s.iq.size(), [](const ysf::FrontendSymbol& symbol, void* user) noexcept {
        auto& g = *static_cast<Got*>(user);
        ysf::FramePayload out{};
        if (g.decoder.push(symbol, out)) { g.frames.push_back(out); ysf::update_callsigns(out, g.calls); }
    }, &got));
    REQUIRE(got.frames.size() == 16);
    REQUIRE(got.frames.front().new_lock && !got.frames[1].new_lock);
    REQUIRE(got.frames.front().data_valid[0] && got.frames.front().data_valid[1]);
    REQUIRE(got.frames.back().data_valid[0] && got.frames.back().voice_count == 0);
    std::size_t at = 0;
    unsigned wrong = 0;
    for (const auto& f : got.frames) {
        if (!f.voice_count) continue;
        REQUIRE(f.voice_count == 5 && f.fich_valid && f.data_valid[0]);
        for (const auto& v : f.voice) {
            for (int i = 0; i < 49; ++i) wrong += v.bits[i] != voice_sent[at][i];
            ++at;
        }
    }
    REQUIRE(at == 70);
    std::printf("SNR %.0f dB: voice parameter bit errors %u of %zu\n", snr_db, wrong, at * 49);
    REQUIRE(snr_db < 1000.0 ? wrong < 10 : wrong == 0);
    REQUIRE(std::string(got.calls.destination.data()) == "**********");
    REQUIRE(std::string(got.calls.source.data()) == "N0CALL    ");
    REQUIRE(std::string(got.calls.downlink.data()) == "RPTDOWN   ");
    REQUIRE(std::string(got.calls.uplink.data()) == "RPTUP     ");
}
// A transmission that stops without a terminator, followed by noise: no voice from the noise.
void test_end_of_signal() {
    std::mt19937 gen(33);
    std::vector<Bits> frames;
    for (unsigned n = 0; n < 10; ++n) {
        std::vector<Bits> voice;
        for (int i = 0; i < 5; ++i) voice.push_back(random_bits(gen, 49));
        frames.push_back(vd2_frame(n % 7, "N0CALL    ", voice));
    }
    Params p;
    p.frame_bits = &frames;
    p.tail = 0;
    const auto s = make(p);
    for (std::uint32_t seed = 1; seed <= 5; ++seed) {
        auto iq = s.iq;
        const auto noise = noise_only(48000, 0.3, seed);
        iq.insert(iq.end(), noise.begin(), noise.end());
        struct Got { ysf::PayloadDecoder decoder; unsigned voice = 0; } got;
        ysf::Frontend fe;
        REQUIRE(fe.feed(iq.data(), iq.size(), [](const ysf::FrontendSymbol& symbol, void* user) noexcept {
            auto& g = *static_cast<Got*>(user);
            ysf::FramePayload out{};
            if (g.decoder.push(symbol, out)) g.voice += out.voice_count;
        }, &got));
        REQUIRE(got.voice == 50);
    }
}
// One frame given to the payload decoder symbol by symbol, as the front end would.
bool give(ysf::PayloadDecoder& decoder, const Bits& bits, bool matched, ysf::FramePayload& out) {
    bool done = false;
    for (std::size_t i = 0; i < bits.size() / 2; ++i) {
        ysf::FrontendSymbol s{};
        s.frame_symbol = static_cast<std::uint16_t>(i);
        s.dibit = static_cast<std::uint8_t>(bits[2 * i] * 2 + bits[2 * i + 1]);
        s.level = s.dibit == 0 ? 1.0F : s.dibit == 1 ? 3.0F : s.dibit == 2 ? -1.0F : -3.0F;
        s.sync_matched = matched;
        done = decoder.push(s, out);
    }
    return done;
}
// Frames whose sync was missed use up the carried FICH's life just as heard ones do.
void test_carried_fich_ages_while_coasting() {
    std::mt19937 gen(41);
    std::vector<Bits> voice;
    for (int i = 0; i < 5; ++i) voice.push_back(random_bits(gen, 49));
    const auto good = vd2_frame(0, "N0CALL    ", voice);
    auto bad = good;
    const auto junk = random_bits(gen, 200);
    std::copy(junk.begin(), junk.end(), bad.begin() + 40);
    for (int coasted : {0, 3, 4, 7}) {
        ysf::PayloadDecoder decoder;
        ysf::FramePayload out{};
        REQUIRE(give(decoder, good, true, out) && out.fich_valid);
        for (int n = 0; n < coasted; ++n) REQUIRE(!give(decoder, bad, false, out));
        unsigned carried = 0;
        for (int n = 0; n < 8; ++n) carried += give(decoder, bad, true, out);
        REQUIRE(carried == (coasted < 4 ? 4u - static_cast<unsigned>(coasted) : 0u));
    }
}
// Callsigns stay through a transmission's terminators and never reach the next one.
void test_callsigns_end_at_terminator() {
    ysf::FramePayload end{};
    end.fich_valid = true;
    end.fich.frame_type = 2;
    end.data_valid = {true, false};
    std::memcpy(end.data[0].data(), "ALL       N0CALL    ", 20);
    ysf::Callsigns calls;
    ysf::update_callsigns(end, calls);
    REQUIRE(std::string(calls.source.data()) == "N0CALL    ");
    ysf::FramePayload again = end;
    again.data_valid = {false, false};
    ysf::update_callsigns(again, calls);
    REQUIRE(std::string(calls.source.data()) == "N0CALL    ");
    ysf::FramePayload next{};
    next.fich_valid = true;
    next.fich.frame_type = 1;
    next.fich.data_type = 2;
    next.fich.frame_number = 2;
    next.data_valid = {true, false};
    std::memcpy(next.data[0].data(), "RPTDOWN   ", 10);
    REQUIRE(ysf::update_callsigns(next, calls));
    REQUIRE(calls.source[0] == 0 && calls.destination[0] == 0 && std::string(calls.downlink.data()) == "RPTDOWN   ");
}
} // namespace

int main() {
    test_carried_fich_ages_while_coasting();
    test_callsigns_end_at_terminator();
    test_data_channel();
    test_voice_block();
    test_from_iq(1000.0);
    test_from_iq(12.0);
    test_end_of_signal();
    std::puts("YSF payload tests passed");
    return 0;
}
