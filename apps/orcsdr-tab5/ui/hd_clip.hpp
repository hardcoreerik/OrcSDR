#pragma once
#include <cstdint>
#include "esp_rtl_sdr.h"
namespace hd_clip {
bool request(unsigned action, uint32_t hz);
bool pending();
bool automatic();
void set_auto(bool enabled);
void service(esp_rtl_sdr_handle_t device);
bool feed(const esp_rtl_sdr_iq_block_t* block);
const char* status();
uint32_t frequency();
unsigned program();
struct Info {
    char name[8]{},title[65]{},artist[65]{},album[65]{};
    unsigned services=0,facility=0;
};
Info info();
bool playing();
unsigned frames();
unsigned underruns();
void cancel();
}
