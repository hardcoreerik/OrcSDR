#pragma once
// Recent positions of the aircraft on screen, for the map trails. Pure and fixed size (host-tested).
#include <cstddef>
#include <cstdint>

namespace orcsdr::adsb {

class Trails {
 public:
  static constexpr size_t kAircraft = 6, kPoints = 48;
  static constexpr int32_t kMinStepE7 = 20000;   // about 200 m: closer points add nothing at the 10 NM scale
  struct Point { int32_t latitude_e7, longitude_e7; };
  struct Track {
    uint32_t icao;
    uint8_t first, count;
    Point points[kPoints];
    const Point& at(size_t i) const { return points[(first + i) % kPoints]; }   // 0 = oldest
  };

  void clear() { for (auto& t : tracks_) t.count = 0; }

  // Frees every track whose aircraft is not in `icaos`. Call before record().
  void keep_only(const uint32_t* icaos, size_t count) {
    for (auto& t : tracks_) {
      bool listed = false;
      for (size_t i = 0; i < count; ++i) listed = listed || icaos[i] == t.icao;
      if (!listed) t.count = 0;
    }
  }

  void record(uint32_t icao, int32_t latitude_e7, int32_t longitude_e7) {
    Track* track = const_cast<Track*>(find(icao));
    for (size_t i = 0; track == nullptr && i < kAircraft; ++i)
      if (tracks_[i].count == 0) track = &tracks_[i];
    if (track == nullptr) return;
    if (track->count == 0) {
      track->icao = icao;
      track->first = 0;
    } else {
      const Point& last = track->at(track->count - 1);
      if (near(last.latitude_e7, latitude_e7) && near(last.longitude_e7, longitude_e7)) return;
    }
    if (track->count == kPoints) track->first = static_cast<uint8_t>((track->first + 1) % kPoints);
    else ++track->count;
    track->points[(track->first + track->count - 1) % kPoints] = {latitude_e7, longitude_e7};
  }

  const Track* find(uint32_t icao) const {
    for (const auto& t : tracks_)
      if (t.count && t.icao == icao) return &t;
    return nullptr;
  }

 private:
  static bool near(int32_t a, int32_t b) {
    const int64_t d = static_cast<int64_t>(a) - b;
    return d < kMinStepE7 && d > -kMinStepE7;
  }
  Track tracks_[kAircraft];   // zero-initialised as a static
};

}  // namespace orcsdr::adsb
