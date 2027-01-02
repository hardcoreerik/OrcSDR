// Feeds a float32 discriminator file (see wav_to_discriminator.py) to the ERMES decoder and prints what it finds.
// Build: g++ -O2 -std=c++17 -Iapps/orcsdr-tab5/ui -Iapps/orcsdr-tab5/core tools/ermes-replay/replay_main.cpp apps/orcsdr-tab5/ui/ermes_decoder_core.cpp apps/orcsdr-tab5/ui/flex_decoder_core.cpp apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp apps/orcsdr-tab5/core/pager_app_layer.cpp -lm -o ermes_replay
// Prints message text: only replay recordings you may read.
#include <cstdio>
#include <vector>
#include "pocsag_decoder_core.hpp"
using namespace orcsdr;
static void on(const pocsag::Message& m, void*){ std::printf("MSG addr=%u cat=%u type=%d inv=%d unc=%u cor=%u inc=%d len=%u\n", m.capcode, m.function,(int)m.type,m.inverted,m.uncorrectable_words,m.corrected_bits,m.incomplete,m.text_length); std::printf("TEXT: %s\n", m.text); }
int main(int c,char**v){ if(c<2){std::fprintf(stderr,"usage: ermes_replay <discriminator.f32>\n");return 2;} FILE*f=fopen(v[1],"rb"); if(!f){std::fprintf(stderr,"cannot open %s\n",v[1]);return 1;} std::vector<float> s(1<<20); ermes::Decoder d; pocsag::Stats st{}; size_t n; size_t tot=0;
 while((n=fread(s.data(),4,s.size(),f))>0) for(size_t i=0;i<n;++i) d.process_sample(s[i],&st,on,nullptr), ++tot;
 std::printf("samples=%zu batches=%u syncmiss=%u cw total=%u valid=%u corr=%u unc=%u msgs=%u dropped=%u\n",tot,st.batches_synced,st.sync_misses,st.codewords_total,st.codewords_valid,st.codewords_corrected,st.codewords_uncorrectable,st.messages_decoded,st.addresses_dropped);
 auto&si=d.system_info(); if(si.valid) std::printf("SI country=%u op=%u area=%u cycle=%u sub=%u batch=%u\n",si.country,si.operator_code,si.paging_area,si.cycle,si.subsequence,si.batch); }
