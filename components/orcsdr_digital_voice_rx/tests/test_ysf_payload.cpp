// Host tests: YSF data channel and V/D mode 2 voice, from bits and from IQ.
// SPDX-License-Identifier: AGPL-3.0-or-later
// The transmit side below follows the same specification text as the receiver;
// agreement here is not proof against a radio.
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"
#include "ysf_modulator.hpp"
#include <cstring>
#include <string>

using namespace ysf_test;
namespace {
using Bits = std::vector<std::uint8_t>;

// PN(9,5) from a shift register, initial S08..S00 = 111001001.
Bits pn(std::size_t count) {
    unsigned reg = 0x1C9;
    Bits out;
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(reg & 1U);
        const unsigned feedback = (reg ^ (reg >> 4)) & 1U;
        reg = (reg >> 1) | (feedback << 8);
    }
    return out;
}
Bits encode_dch(const std::string& text, bool bad_crc = false) {
    std::vector<std::uint8_t> bytes(text.begin(), text.end());
    const auto white = pn(bytes.size() * 8);
    for (std::size_t i = 0; i < white.size(); ++i) bytes[i / 8] ^= static_cast<std::uint8_t>(white[i] << (7 - i % 8));
    std::uint16_t crc = ysf_oracle::ccitt_msb(bytes.data(), bytes.size());
    if (bad_crc) crc ^= 1;
    bytes.push_back(static_cast<std::uint8_t>(crc >> 8));
    bytes.push_back(static_cast<std::uint8_t>(crc));
    Bits plain;
    for (auto b : bytes)
        for (int j = 7; j >= 0; --j) plain.push_back((b >> j) & 1);
    plain.insert(plain.end(), 4, 0);
    Bits coded;
    unsigned memory = 0;
    for (auto bit : plain) {
        coded.push_back((bit ^ (memory >> 2) ^ (memory >> 3)) & 1);
        coded.push_back((bit ^ memory ^ (memory >> 1) ^ (memory >> 3)) & 1);
        memory = ((memory << 1) | bit) & 15;
    }
    const std::size_t dibits = coded.size() / 2, width = dibits / 20;
    Bits air(coded.size());
    std::size_t at = 0;
    for (std::size_t column = 0; column < width; ++column)
        for (std::size_t row = 0; row < 20; ++row) {
            const std::size_t source = row * width + column;
            air[at++] = coded[2 * source];
            air[at++] = coded[2 * source + 1];
        }
    return air;
}
Bits encode_voice(const Bits& params) {
    Bits s;
    for (int i = 0; i < 27; ++i) s.insert(s.end(), 3, params[i]);
    s.insert(s.end(), params.begin() + 27, params.end());
    s.push_back(0);
    const auto white = pn(104);
    for (int i = 0; i < 104; ++i) s[i] ^= white[i];
    Bits air;
    for (int column = 0; column < 26; ++column)
        for (int row = 0; row < 4; ++row) air.push_back(s[row * 26 + column]);
    return air;
}
std::vector<float> soft(const Bits& bits) {
    std::vector<float> out;
    for (auto b : bits) out.push_back(b ? -1.0F : 1.0F);
    return out;
}
Bits random_bits(std::mt19937& gen, std::size_t count) {
    Bits out;
    for (std::size_t i = 0; i < count; ++i) out.push_back(gen() & 1);
    return out;
}
Bits frame_head(unsigned fi, unsigned fn) {
    Bits bits;
    for (int i = 39; i >= 0; --i) bits.push_back((ysf::kFrameSync40 >> i) & 1U);
    const std::uint32_t info = (fi << 30) | (2U << 28) | (fn << 19) | (6U << 16) | (2U << 8);
    const auto fich = ysf_oracle::fich_encoded(info);
    bits.insert(bits.end(), fich.begin(), fich.end());
    return bits;
}
Bits long_frame(unsigned fi, const std::string& csd1, const std::string& csd2) {
    auto bits = frame_head(fi, 0);
    const auto a = encode_dch(csd1), b = encode_dch(csd2);
    for (int i = 0; i < 5; ++i) {
        bits.insert(bits.end(), a.begin() + 72 * i, a.begin() + 72 * (i + 1));
        bits.insert(bits.end(), b.begin() + 72 * i, b.begin() + 72 * (i + 1));
    }
    return bits;
}
Bits vd2_frame(unsigned fn, const std::string& field, const std::vector<Bits>& voice) {
    auto bits = frame_head(1, fn);
    const auto d = encode_dch(field);
    for (int i = 0; i < 5; ++i) {
        bits.insert(bits.end(), d.begin() + 40 * i, d.begin() + 40 * (i + 1));
        const auto v = encode_voice(voice[i]);
        bits.insert(bits.end(), v.begin(), v.end());
    }
    return bits;
}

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
} // namespace

int main() {
    test_data_channel();
    test_voice_block();
    test_from_iq(1000.0);
    test_from_iq(12.0);
    test_end_of_signal();
    std::puts("YSF payload tests passed");
    return 0;
}
