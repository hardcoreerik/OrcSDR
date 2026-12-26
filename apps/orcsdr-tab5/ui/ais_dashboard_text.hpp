#pragma once
// Wording, colours and identity rules shared by the 1280x720 and the 480x480 AIS dashboards. Pure C++ (no display headers).
#include "ais_dashboard.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace orcsdr::ais_ui {
inline constexpr const char* kTypes[]={
  "Class A position (scheduled)","Class A position (assigned)","Class A position (response)",
  "Base station report","Static and voyage","Addressed binary","Binary acknowledge",
  "Broadcast binary","SAR aircraft position","UTC/date inquiry","UTC/date response",
  "Addressed safety text","Safety acknowledgement","Broadcast safety text",
  "Interrogation","Assignment mode command","GNSS correction","Class B position",
  "Extended Class B position","Data link management","Aid to Navigation",
  "Channel management","Group assignment","Class B static parts A/B",
  "Single-slot binary","Multi-slot binary","Long-range AIS","Single-slot AtoN (2026)"
};
static_assert(sizeof(kTypes)/sizeof(kTypes[0])==28);

inline const char* station_name(Station s) {
  switch(s){
    case Station::vessel_a: return "CLASS A";
    case Station::vessel_b: return "CLASS B";
    case Station::base_station: return "BASE STATION";
    case Station::aid_physical: return "PHYSICAL AtoN";
    case Station::aid_virtual: return "VIRTUAL AtoN";
    case Station::sar_aircraft: return "SAR AIRCRAFT";
    case Station::aid_2026: return "2026 AtoN";
    default: return "OTHER STATION";
  }
}
inline uint16_t station_color(Station s) {   // RGB565: amber, cyan, red, blue, green
  return s==Station::aid_virtual||s==Station::aid_2026?0xfd20:s==Station::aid_physical?0x2e7f:
         s==Station::sar_aircraft?0xf800:s==Station::base_station?0x04ff:0x6fe8;
}
inline const char* receiver_label(const Snapshot* data) {
  if(!data) return "NO RECEIVER";
  if(data->receiver==ReceiveState::disconnected)return "RECEIVER DISCONNECTED";
  if(data->receiver==ReceiveState::unavailable)return "RECEIVER UNAVAILABLE";
  return data->receiver_settled?"RECEIVING":"TUNING / SETTLING";
}
inline uint32_t message_id(const Message& m) {
  return m.identity_kind==IdentityKind::source_id28?m.source_id28:m.mmsi;
}
inline const char* id_label(IdentityKind kind) {
  return kind==IdentityKind::source_id28?"SOURCE ID":"MMSI";
}
inline void format_identity(char* dst,size_t cap,IdentityKind kind,uint32_t id) {
  if(kind==IdentityKind::source_id28)
    std::snprintf(dst,cap,"SOURCE ID %lu",static_cast<unsigned long>(id));
  else
    std::snprintf(dst,cap,"MMSI %09lu",static_cast<unsigned long>(id));
}
inline const char* type_class(uint8_t type) {
  return type==21||type==28?"AIDS TO NAVIGATION":
         type==9?"SEARCH AND RESCUE":type==27?"LONG RANGE":
         (type==6||type==8||type==25||type==26)?"APPLICATION / BINARY":
         (type==12||type==14)?"SAFETY MESSAGE":"MARITIME RADIO";
}
} // namespace orcsdr::ais_ui
