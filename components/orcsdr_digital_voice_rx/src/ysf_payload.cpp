// OrcSDR receive-only YSF frame payload.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"

namespace orcsdr::digital_voice_rx::ysf {
bool decode_dch(const float*, std::size_t, std::uint8_t*) noexcept { return false; }
void decode_vd2_voice(const float*, VoiceFrame&) noexcept {}
void PayloadDecoder::reset() noexcept {}
bool PayloadDecoder::push(const FrontendSymbol&, FramePayload&) noexcept { return false; }
bool update_callsigns(const FramePayload&, Callsigns&) noexcept { return false; }
} // namespace orcsdr::digital_voice_rx::ysf
