#pragma once
#include <cstdint>
#include "esp_rtl_sdr.h"
namespace hd_clip {
bool request(unsigned action, uint32_t hz);
bool pending();
// Main loop: true when the FM screen should repaint for HD (four times a second
// while a session runs, and once when it ends). The analog receive loop that
// normally asks for repaints does not run then.
bool repaint_due(uint32_t now_ms);
unsigned missing_units();
unsigned invalid_frames();
void service(esp_rtl_sdr_handle_t device,bool automatic_gain);
bool feed(const esp_rtl_sdr_iq_block_t* block);
const char* status();
uint32_t frequency();
unsigned program();
unsigned requested_program();
struct Info {
    unsigned art_bytes=0,art_revision=0,art_service=0;
    bool station_logo=false;
    unsigned decode_ms=0,decode_seq=0;
    int art_id=-1;
    uint16_t art_port=0;
    char name[8]{},title[65]{},artist[65]{},album[65]{},genre[65]{};
    char labels[8][25]{};
    unsigned packet_services=0;
    unsigned guide_services=0,images=0,logos=0,text_service=0;
    uint8_t types[8]{};
    unsigned services=0,facility=0;
};
Info info();
struct Artwork {
    const uint8_t* bytes=nullptr;
    unsigned size=0,width=0,height=0;
    bool png=false;
};
Artwork acquire_art(unsigned revision);
void release_art(Artwork& art);
bool playing();
unsigned frames();
unsigned buffered_blocks();
unsigned underruns();
void cancel(bool muted=false);
}
