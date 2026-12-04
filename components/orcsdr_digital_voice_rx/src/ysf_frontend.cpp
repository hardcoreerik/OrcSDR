// OrcSDR receive-only YSF C4FM front end. Stub: no demodulation yet.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"

namespace orcsdr::digital_voice_rx::ysf {
Frontend::Frontend() noexcept = default;
void Frontend::reset() noexcept { stats_ = {}; }
bool Frontend::feed(const IQSample* iq, std::size_t count, SymbolSink, void*) noexcept {
    return iq != nullptr || count == 0;
}
} // namespace orcsdr::digital_voice_rx::ysf
