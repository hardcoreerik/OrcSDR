// Offline kit verification. Never connects to a radio or creates PCM.
#include "p25_phase2_framing.hpp"
#include "p25_phase2_payload.hpp"
#include "p25_phase2_vch.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace framing = p25::phase2;
namespace payload = orcsdr::p25phase2::payload;
namespace vch = orcsdr::p25phase2::vch;

template <std::size_t N>
void hex(const std::array<uint8_t, N>& bytes) {
  for (const auto b : bytes) std::printf("%02x", static_cast<unsigned>(b));
}

bool integer(const char* str, uint32_t max, uint32_t& val) {
  if (*str == '-' || *str == '+') return false;
  char* end = nullptr;
  const auto n = std::strtoul(str, &end, 0);
  if (end == str || *end != '\0' || n > max) return false;
  val = static_cast<uint32_t>(n);
  return true;
}

int main(int argc, char** argv) {
  uint32_t wacn, system, nac;
  if (argc != 5 || !integer(argv[2], 0xfffff, wacn) ||
      !integer(argv[3], 0xfff, system) || !integer(argv[4], 0xfff, nac)) return 2;
  std::FILE* fp = std::fopen(argv[1], "rb");
  if (!fp) return 2;
  const payload::ScramblerIdentity id{wacn, static_cast<uint16_t>(system), static_cast<uint16_t>(nac)};
  framing::Framer rx;
  framing::Burst frame;
  std::array<bool, 2> clear{};
  constexpr std::array<unsigned, 4> offsets{21, 58, 106, 143};
  uint32_t aligned = 0, losses = 0, rejected = 0;
  for (int dibit; (dibit = std::fgetc(fp)) != EOF;) {
    const bool locked = rx.locked();
    const bool accepted = rx.push(static_cast<uint8_t>(dibit), frame);
    if (!rx.locked()) {
      clear = {};
      if (locked) ++losses;
    }
    if (!accepted) continue;
    ++aligned;
    if (frame.lch > 1) return 3;
    const auto& d = frame.dibits;
    const unsigned cw = (d[20] << 6) | (d[57] << 4) | (d[142] << 2) | d[179];
    if (cw == 0xff || cw == 0x9a) {  // exact DUID 0xf / 0x9, no correction in kit
      payload::FacchMac mac{};
      const auto status = payload::check_outbound_facch(d, frame.index,
                                                         static_cast<uint8_t>(cw >> 4), id, mac);
      if (status != payload::FacchStatus::verified) {
        clear[frame.lch] = false;
        ++rejected;
        continue;
      }
      const uint8_t opcode = mac[0] >> 5;
      if (opcode == 1) clear[frame.lch] = mac[10] == 0x80;
      if (opcode == 2) clear[frame.lch] = false;
      std::printf("M %u %u ", frame.index, frame.lch);
      hex(mac);
      std::puts("");
    } else if ((cw == 0 || cw == 0x65) && clear[frame.lch]) {
      const auto duid = static_cast<uint8_t>(cw >> 4);
      auto normalized = d;
      if (!payload::descramble_outbound(normalized, frame.index, duid, id)) {
        ++rejected;
        continue;
      }
      const unsigned count = duid == 0 ? 4u : 2u;
      for (unsigned i = 0; i < count; ++i) {
        vch::Dibits word{};
        std::copy_n(normalized.begin() + offsets[i], word.size(), word.begin());
        vch::Frame decoded;
        if (vch::decode(word, decoded) != vch::Status::ok) {
          ++rejected;
          continue;
        }
        std::printf("V %u %u %u ", frame.index, frame.lch, i);
        hex(decoded.ambe);
        std::printf(" %u %u\n", decoded.corrected_c0, decoded.corrected_c1);
      }
    }
  }
  const int errored = std::ferror(fp);
  std::fclose(fp);
  std::printf("S %lu %lu %lu\n", static_cast<unsigned long>(aligned),
              static_cast<unsigned long>(losses), static_cast<unsigned long>(rejected));
  return errored || !aligned ? 4 : 0;
}
