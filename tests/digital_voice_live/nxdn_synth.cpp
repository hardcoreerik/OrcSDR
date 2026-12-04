// Re-uses the NXDN host suite's synthetic frame builder (same TU trick). Synthetic IQ only.
#define main nxdn_decoder_test_main
#include "../../components/orcsdr_nxdn/tests/test_decoder.cpp"
#undef main
#include <cmath>
#include <vector>
std::vector<float> dv_test_nxdn_iq48(bool nxdn96, unsigned ran) {
  std::vector<std::uint8_t> dibits;
  for(unsigned i=0;i<120;++i)dibits.insert(dibits.end(),{1,1,3,3});
  for (unsigned i = 0; i < 8; i++) {
    auto f = make_frame(static_cast<std::uint8_t>(ran));
    std::uint16_t pn = 0xe4;
    for (unsigned k = 0; k < 182; ++k) {
      auto bit = pn & 1U;
      auto fb = ((pn >> 4U) ^ pn) & 1U;
      pn = static_cast<std::uint16_t>((pn >> 1U) | (fb << 8U));
      if (k >= 38 && bit) f[10 + k] ^= 2U;
    }
    dibits.insert(dibits.end(), f.begin(), f.end());
  }
  const auto iq=shaped_nxdn_iq(nxdn96?Mode::nxdn96:Mode::nxdn48,dibits);
  std::vector<float> out;
  out.reserve(iq.size()*2);
  for(const auto& sample:iq){out.push_back(sample.re);out.push_back(sample.im);}
  return out;
}
