// Independent transmit-side YSF coding oracle shared by the host tests.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define REQUIRE(p) do {if(!(p)) {std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#p); std::exit(2);}} while(0)
namespace ysf_oracle {
using namespace orcsdr::digital_voice_rx;
// These are *transmit-side test functions* and are not linked into
// production. They independently compose the published coding stages.
constexpr std::uint16_t parity_rows[12]={0xC75,0x63B,0xF68,0x7B4,0x3DA,0xD99,
  0x6CD,0x367,0xDC6,0xA97,0x93E,0x8EB};
std::uint16_t ccitt_msb(const std::uint8_t* bytes,std::size_t count){
 std::uint16_t c=0;
 for(std::size_t i=0;i<count;++i){ c^=static_cast<std::uint16_t>(bytes[i])<<8;
  for(int k=0;k<8;++k)c=static_cast<std::uint16_t>((c<<1)^((c&0x8000)?0x1021:0)); }
 return static_cast<std::uint16_t>(~c);
}
std::uint32_t golay(std::uint16_t data){
 std::uint16_t parity=0;
 for(unsigned row=0;row<12;++row)if(data&(1U<<(11-row)))parity^=parity_rows[row];
 return (static_cast<std::uint32_t>(data)<<12)|parity;
}
std::vector<std::uint8_t> fich_encoded(std::uint32_t info,bool poison_crc=false,unsigned golay_flips=0){
 std::array<std::uint8_t,6> plain{
  static_cast<std::uint8_t>(info>>24),static_cast<std::uint8_t>(info>>16),
  static_cast<std::uint8_t>(info>>8),static_cast<std::uint8_t>(info)};
 std::uint16_t crc=ccitt_msb(plain.data(),4);
 if(poison_crc)crc^=0x8000;
 plain[4]=static_cast<std::uint8_t>(crc>>8);plain[5]=static_cast<std::uint8_t>(crc);
 std::vector<std::uint8_t> raw;
 for(auto b:plain)for(int j=7;j>=0;--j)raw.push_back((b>>j)&1);
 std::vector<std::uint8_t> encoded;
 for(int block=0;block<4;++block){
  std::uint16_t word=0;
  for(int k=0;k<12;++k)word=static_cast<std::uint16_t>((word<<1)|raw[block*12+k]);
  const auto code=golay(word);
  for(int k=23;k>=0;--k)encoded.push_back((code>>k)&1);
 }
 for(unsigned i=0;i<golay_flips;++i)encoded[(i*5U)%24U]^=1U;
 for(int i=0;i<4;++i)encoded.push_back(0);
 std::vector<std::uint8_t> convolution;
 std::uint8_t memory=0;
 for(auto bit:encoded){
  convolution.push_back(static_cast<std::uint8_t>(bit^((memory>>2)&1)^((memory>>3)&1)));
  convolution.push_back(static_cast<std::uint8_t>(bit^(memory&1)^((memory>>1)&1)^((memory>>3)&1)));
  memory=static_cast<std::uint8_t>(((memory<<1)|bit)&15);
 }
 REQUIRE(convolution.size()==200);
 std::vector<std::uint8_t> onair(200);
 for(unsigned slot=0;slot<100;++slot){
  const unsigned source = ((slot % 20U) * 5U + slot/20U) * 2U;
  onair[2*slot]=convolution[source];onair[2*slot+1]=convolution[source+1];
 }
 return onair;
}
std::vector<std::uint8_t> ysf_frame(std::uint32_t info, bool bad_crc=false){
 std::vector<std::uint8_t> bits;
 for(int i=39;i>=0;--i)bits.push_back((ysf::kFrameSync40>>i)&1);
 auto fich=fich_encoded(info,bad_crc);bits.insert(bits.end(),fich.begin(),fich.end());
 for(unsigned i=0;i<720;++i)bits.push_back((i*13U+i/17U)&1U);
 REQUIRE(bits.size()==960);
 return bits;
}
} // namespace ysf_oracle
